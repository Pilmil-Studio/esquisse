#include "core/HistoryPreview.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include "core/Engine.hpp"
#include "doc/posix_io.hpp"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse {

namespace {

constexpr const char* kJournalName = "journal.bin";

// Même règle que le décompte d'étapes de `EngineV2.cpp` (`isCompletedStepRecord`).
bool completesStep(RecordType t, bool& inStroke) noexcept {
    switch (t) {
    case RecordType::STROKE_BEGIN:
        inStroke = true;
        return false;
    case RecordType::STROKE_CANCEL:
        inStroke = false;
        return false;
    case RecordType::STROKE_END:
        if (inStroke) {
            inStroke = false;
            return true;
        }
        return false;
    case RecordType::UNDO:
    case RecordType::REDO:
    case RecordType::LAYER_OP:
    case RecordType::FILL:
    case RecordType::IMPORT:
        inStroke = false;
        return true;
    default:
        return false;
    }
}

void removeTree(const std::string& path) {
    DIR* dir = ::opendir(path.c_str());
    if (dir == nullptr) {
        ::unlink(path.c_str());
        return;
    }
    struct dirent* ent = nullptr;
    while ((ent = ::readdir(dir)) != nullptr) {
        if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        const std::string child = detail::joinPath(path, ent->d_name);
        struct stat st {};
        if (::lstat(child.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
            removeTree(child);
        } else {
            ::unlink(child.c_str());
        }
    }
    ::closedir(dir);
    ::rmdir(path.c_str());
}

bool makeTempDir(const std::string& parent, std::string& out) {
    for (int attempt = 0; attempt < 64; ++attempt) {
        const std::string candidate = detail::joinPath(parent, ".tmp_preview_" + std::to_string(attempt));
        if (::mkdir(candidate.c_str(), 0755) == 0) {
            out = candidate;
            return true;
        }
        if (errno != EEXIST) {
            return false;
        }
    }
    return false;
}

} // namespace

HistoryPreviewCache::HistoryPreviewCache(Engine& owner) : owner_(owner) {}

HistoryPreviewCache::~HistoryPreviewCache() {
    destroyTempEngine();
}

void HistoryPreviewCache::destroyTempEngine() {
    if (engine_) {
        engine_->resetDocumentState();
        engine_.reset();
    }
    backend_.reset();
    if (!tempDir_.empty()) {
        removeTree(tempDir_);
        tempDir_.clear();
    }
    cursorStep_ = 0;
    cursorIdx_ = 0;
}

bool HistoryPreviewCache::presentOptionsChanged() const {
    const PresentOptions& a = presentOptions_;
    const PresentOptions& b = owner_.presentOptions_;
    return a.paperColor != b.paperColor || a.paperGrain != b.paperGrain || a.grayscale != b.grayscale ||
           a.grid != b.grid || a.gridSpacing != b.gridSpacing || a.gridColor != b.gridColor;
}

int HistoryPreviewCache::rebuildTempEngine() {
    destroyTempEngine();
    if (!makeTempDir(owner_.docDir_, tempDir_)) {
        return ES_ERR_IO;
    }
    es_config tempCfg = owner_.cfg_;
    tempCfg.budget_bytes = std::min(owner_.cfg_.budget_bytes, kMaxBudgetBytes);

    backend_ = std::make_unique<CpuRenderBackend>();
    engine_ = std::make_unique<Engine>(tempCfg, backend_.get());
    engine_->assetSourceDir_ = owner_.docDir_;
    int rc = engine_->glInit();
    if (rc == ES_OK) {
        rc = engine_->openDocument(tempDir_.c_str());
    }
    if (rc != ES_OK) {
        destroyTempEngine();
        return rc;
    }
    presentOptions_ = owner_.presentOptions_;
    const PresentOptions& p = presentOptions_;
    engine_->setPresentOptions(p.paperColor, p.paperGrain, p.grayscale, static_cast<int>(p.grid),
                               p.gridSpacing, p.gridColor);
    return ES_OK;
}

int HistoryPreviewCache::reloadJournalIfChanged() {
    const std::string path = detail::joinPath(owner_.docDir_, kJournalName);
    struct stat st {};
    const std::int64_t size = (::stat(path.c_str(), &st) == 0) ? static_cast<std::int64_t>(st.st_size) : 0;
    if (journalLoaded_ && size == journalSize_) {
        return ES_OK;
    }
    const JournalReadResult jr = JournalReader::readFrom(path, 0);
    if (jr.status != DocStatus::Ok && jr.status != DocStatus::NotFound) {
        return owner_.docStatusToEs(jr.status);
    }
    // Le journal ne fait que croître : un préfixe inchangé garde curseur et vignettes. S'il a rétréci
    // (ou si le préfixe diffère), tout est invalidé.
    bool prefixKept = journalLoaded_ && size > journalSize_ && jr.records.size() >= records_.size();
    if (prefixKept && !records_.empty()) {
        prefixKept = jr.records[records_.size() - 1] == records_.back();
    }
    records_ = jr.records;
    stepEnd_.clear();
    bool inStroke = false;
    for (std::size_t i = 0; i < records_.size(); ++i) {
        if (completesStep(records_[i].type, inStroke)) {
            stepEnd_.push_back(i + 1);
        }
    }
    journalSize_ = size;
    journalLoaded_ = true;
    if (!prefixKept) {
        thumbs_.clear();
        thumbBytes_ = 0;
        destroyTempEngine();
    }
    return ES_OK;
}

const HistoryPreviewCache::Thumb* HistoryPreviewCache::findThumb(int step, int maxSide) {
    for (auto it = thumbs_.begin(); it != thumbs_.end(); ++it) {
        if (it->step == step && it->maxSide == maxSide) {
            thumbs_.splice(thumbs_.begin(), thumbs_, it);
            return &thumbs_.front();
        }
    }
    return nullptr;
}

void HistoryPreviewCache::storeThumb(int step, int maxSide, int w, int h, const std::uint8_t* rgba) {
    const std::size_t bytes = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u;
    if (bytes > kMaxThumbBytes) {
        return;
    }
    Thumb t;
    t.step = step;
    t.maxSide = maxSide;
    t.w = w;
    t.h = h;
    t.rgba.assign(rgba, rgba + bytes);
    thumbs_.push_front(std::move(t));
    thumbBytes_ += bytes;
    while (thumbs_.size() > kMaxThumbs || thumbBytes_ > kMaxThumbBytes) {
        thumbBytes_ -= thumbs_.back().rgba.size();
        thumbs_.pop_back();
    }
}

int HistoryPreviewCache::preview(int step, int maxSide, std::uint8_t* out, int* outW, int* outH) {
    int rc = reloadJournalIfChanged();
    if (rc != ES_OK) {
        return rc;
    }
    if (step > static_cast<int>(stepEnd_.size())) {
        return ES_ERR_ARGUMENT;
    }

    if (const Thumb* t = findThumb(step, maxSide)) {
        std::memcpy(out, t->rgba.data(), t->rgba.size());
        *outW = t->w;
        *outH = t->h;
        return ES_OK;
    }

    const std::size_t endIdx = step <= 0 ? 0 : stepEnd_[static_cast<std::size_t>(step) - 1];

    if (engine_ && presentOptionsChanged()) {
        thumbs_.clear();
        thumbBytes_ = 0;
        destroyTempEngine();
    }
    if (!engine_ || step < cursorStep_) {
        rc = rebuildTempEngine();
        if (rc != ES_OK) {
            return rc;
        }
    }
    if (endIdx > cursorIdx_) {
        rc = engine_->replayRecords(records_, cursorIdx_, endIdx);
        if (rc != ES_OK) {
            destroyTempEngine();
            return rc;
        }
    }
    cursorStep_ = step;
    cursorIdx_ = endIdx;

    rc = engine_->renderThumbnail(maxSide, out, outW, outH);
    if (rc == ES_OK) {
        storeThumb(step, maxSide, *outW, *outH, out);
    }
    return rc;
}

} // namespace esquisse
