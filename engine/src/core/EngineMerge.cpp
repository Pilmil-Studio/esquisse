#include "core/Engine.hpp"

#include "core/RecordCodec.hpp"
#include "doc/posix_io.hpp"
#include "render_cpu/CpuRenderBackend.hpp"

#include "lz4/lz4.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>

// Atelier à deux hors ligne (specs/evolutions/23) : fusion à trois, calque par calque.

namespace esquisse {

namespace {

// L'archive refuse au-delà (JournalArchiveFormat.MAX_RECORD_BODY_BYTES) : un calque plus lourd n'est pas repris.
constexpr std::size_t kMaxPeerLayerBytes = 60u * 1024u * 1024u;
constexpr const char* kJournalFileName = "journal.bin";
constexpr std::uint32_t kMaxTempBudgetBytes = 8u * 1024u * 1024u;   // comme le rejeu temporaire de la frise
constexpr std::uint32_t kMinTempBudgetBytes = 2u * 1024u * 1024u;

struct ScopedDir {
    std::string path;
    ~ScopedDir() {
        if (!path.empty()) {
            std::error_code ignored;
            std::filesystem::remove_all(path, ignored);
        }
    }
};

std::vector<JournalRecord> drawingRecords(std::vector<JournalRecord> records) {
    records.erase(std::remove_if(records.begin(), records.end(), [](const JournalRecord& r) {
        return r.type == RecordType::PROVENANCE_GENESIS || r.type == RecordType::PROVENANCE_SESSION ||
               r.type == RecordType::HISTORY_REWRITE;
    }), records.end());
    return records;
}

const JournalRecord* genesisOf(const std::vector<JournalRecord>& records) {
    return !records.empty() && records.front().type == RecordType::PROVENANCE_GENESIS ? &records.front() : nullptr;
}

bool samePixels(TileStore& a, std::uint32_t idA, TileStore& b, std::uint32_t idB, int tilesX, int tilesY,
                TileKey plane) {
    std::vector<std::uint8_t> pa(kTileBytes), pb(kTileBytes);
    for (int ty = 0; ty < tilesY; ++ty) {
        for (int tx = 0; tx < tilesX; ++tx) {
            const auto x = static_cast<std::uint16_t>(tx);
            const auto y = static_cast<std::uint16_t>(ty);
            const TileKey ka = makeTileKey(static_cast<std::uint16_t>(idA), x, y) | plane;
            const TileKey kb = makeTileKey(static_cast<std::uint16_t>(idB), x, y) | plane;
            if (a.state(ka) == TileState::Empty && b.state(kb) == TileState::Empty) continue;
            std::fill(pa.begin(), pa.end(), std::uint8_t{0});
            std::fill(pb.begin(), pb.end(), std::uint8_t{0});
            if (!a.read(ka, pa.data()) || !b.read(kb, pb.data()) || pa != pb) return false;
        }
    }
    return true;
}

/// Tuiles non vides d'un calque ; faux si une tuile est illisible ou si le tout dépasse `kMaxPeerLayerBytes`.
bool packLayer(TileStore& store, std::uint32_t id, int tilesX, int tilesY, std::vector<TilePatchEntry>& out) {
    std::vector<std::uint8_t> px(kTileBytes);
    std::vector<std::uint8_t> packed(kTileBytes);
    std::size_t total = 0;
    for (int ty = 0; ty < tilesY; ++ty) {
        for (int tx = 0; tx < tilesX; ++tx) {
            const TileKey key = makeTileKey(static_cast<std::uint16_t>(id), static_cast<std::uint16_t>(tx),
                                            static_cast<std::uint16_t>(ty));
            if (store.state(key) == TileState::Empty) continue;
            if (!store.read(key, px.data())) return false;
            bool uniform = true;
            for (std::size_t i = 4; i < kTileBytes && uniform; i += 4) {
                uniform = std::memcmp(px.data() + i, px.data(), 4) == 0;
            }
            std::uint32_t first = 0;
            std::memcpy(&first, px.data(), 4);
            if (uniform && first == 0u) continue;
            TilePatchEntry te;
            te.tx = static_cast<std::uint16_t>(tx);
            te.ty = static_cast<std::uint16_t>(ty);
            if (uniform) {
                te.kind = 1u;
                te.uniform = first;
            } else {
                const int n = LZ4_compress_default(reinterpret_cast<const char*>(px.data()),
                                                   reinterpret_cast<char*>(packed.data()),
                                                   static_cast<int>(kTileBytes), static_cast<int>(kTileBytes) - 1);
                if (n > 0) {
                    te.kind = 2u;
                    te.data.assign(packed.begin(), packed.begin() + n);
                } else {
                    te.kind = 3u;
                    te.data = px;
                }
            }
            total += te.data.size() + 16u;
            if (total > kMaxPeerLayerBytes) return false;
            out.push_back(std::move(te));
        }
    }
    return true;
}

bool sameProps(const LayerState& a, const LayerState& b) {
    return a.opacity == b.opacity && a.blend_mode == b.blend_mode && a.clip == b.clip;
}

bool sameMaskFlags(const LayerState& a, const LayerState& b) {
    constexpr std::uint8_t bits = kNodeFlagHasMask | kNodeFlagMaskEnabled;
    return (a.group_flags & bits) == (b.group_flags & bits) && a.mask_default == b.mask_default;
}

/// Calques dont les tuiles ne disent pas seules à quoi ils ressemblent.
bool isNotPortable(const LayerState& l) {
    return l.has_adjust || l.linked_raster_id != 0 || l.linked_sheet_layer != 0 || l.has_raster_affine;
}

} // namespace

int Engine::mergePeerDocument(const char* peerDir, const char* label, es_peer_merge_report* out) {
    if (!docOpen_ || !tileStore_ || strokeActive_ || transform_.active || !deferredReplay_.empty()) {
        return ES_ERR_STATE;
    }
    if (peerDir == nullptr || peerDir[0] == '\0' || out == nullptr) {
        return ES_ERR_ARGUMENT;
    }
    *out = es_peer_merge_report{};
    flushAndCollectReadbacks();

    const JournalReadResult mine = JournalReader::readFrom(detail::joinPath(docDir_, kJournalFileName), 0);
    if (mine.status != DocStatus::Ok) return docStatusToEs(mine.status);
    const JournalReadResult theirs = JournalReader::readFrom(detail::joinPath(peerDir, kJournalFileName), 0);
    if (theirs.status != DocStatus::Ok) return docStatusToEs(theirs.status);
    // Un journal reçu abîmé est refusé : en reprendre le début serait perdre du travail sans le dire.
    if (theirs.stopped_on_corruption) return ES_ERR_CORRUPTED;

    const JournalRecord* myGenesis = genesisOf(mine.records);
    const JournalRecord* theirGenesis = genesisOf(theirs.records);
    bool related = myGenesis != nullptr && theirGenesis != nullptr && myGenesis->payload == theirGenesis->payload;

    const std::vector<JournalRecord> myDrawing = drawingRecords(mine.records);
    const std::vector<JournalRecord> theirDrawing = drawingRecords(theirs.records);
    std::vector<JournalRecord> common;
    for (std::size_t i = 0; i < myDrawing.size() && i < theirDrawing.size(); ++i) {
        if (myDrawing[i].type != theirDrawing[i].type || myDrawing[i].payload != theirDrawing[i].payload) break;
        const RecordType t = myDrawing[i].type;
        related = related || t == RecordType::STROKE_END || t == RecordType::FILL || t == RecordType::IMPORT;
        common.push_back(myDrawing[i]);
    }
    if (!related) return ES_ERR_ARGUMENT;

    es_config tempCfg = cfg_;
    tempCfg.budget_bytes = std::max(std::min(cfg_.budget_bytes, kMaxTempBudgetBytes),
                                    std::min(cfg_.budget_bytes, kMinTempBudgetBytes));
    ProvenanceGenesisPayload genesis;
    if (myGenesis != nullptr &&
        decodeProvenanceGenesis(myGenesis->payload.data(), myGenesis->payload.size(), genesis)) {
        tempCfg.canvas_w = genesis.canvasW;
        tempCfg.canvas_h = genesis.canvasH;
    }

    ScopedDir ancestorDir;
    {
        std::string pattern = detail::joinPath(docDir_, ".tmp_merge_XXXXXX");
        if (::mkdtemp(&pattern[0]) == nullptr) return ES_ERR_IO;
        ancestorDir.path = pattern;
    }

    const auto prepare = [this](Engine& temp, const std::string& dir) {
        temp.brushTips_ = brushTips_;
        temp.copySuffix_ = copySuffix_;
        temp.provenanceEnabled_ = false;
        const int rc = temp.glInit();
        return rc != ES_OK ? rc : temp.openDocument(dir.c_str());
    };

    CpuRenderBackend ancestorBackend;
    Engine ancestor(tempCfg, &ancestorBackend);
    ancestor.assetSourceDir_ = docDir_;
    int rc = prepare(ancestor, ancestorDir.path);
    if (rc != ES_OK) return rc;
    if (!common.empty()) {
        rc = ancestor.replayJournal(common);
        if (rc != ES_OK) return rc;
    }

    CpuRenderBackend peerBackend;
    Engine peer(tempCfg, &peerBackend);
    rc = prepare(peer, peerDir);
    if (rc != ES_OK) return rc;
    peer.flushAndCollectReadbacks();

    if (peer.cfg_.canvas_w != cfg_.canvas_w || peer.cfg_.canvas_h != cfg_.canvas_h ||
        ancestor.cfg_.canvas_w != cfg_.canvas_w || ancestor.cfg_.canvas_h != cfg_.canvas_h) {
        return ES_ERR_UNSUPPORTED;
    }

    const int tx = tilesX_;
    const int ty = tilesY_;
    const auto contentEquals = [tx, ty](Engine& a, const LayerState& la, Engine& b, const LayerState& lb) {
        return sameProps(la, lb) && sameMaskFlags(la, lb) &&
               samePixels(*a.tileStore_, la.id, *b.tileStore_, lb.id, tx, ty, TileKey{0}) &&
               samePixels(*a.tileStore_, la.id, *b.tileStore_, lb.id, tx, ty, kLayerMask8Plane);
    };

    struct Incoming {
        std::uint32_t peerId = 0;
        std::uint32_t above = 0;   // calque local à côté duquel le ranger ; 0 = en haut
        bool visible = true;
        std::int32_t es_peer_merge_report::*counter = nullptr;
    };
    std::vector<Incoming> incoming;

    for (const LayerState& theirsLayer : peer.layers_) {
        const int baseIdx = ancestor.findLayerIndex(theirsLayer.id);
        const LayerState* base = baseIdx >= 0 ? &ancestor.layers_[static_cast<std::size_t>(baseIdx)] : nullptr;
        if (theirsLayer.isGroup()) {
            const bool untouched = base != nullptr ? sameProps(*base, theirsLayer) && sameMaskFlags(*base, theirsLayer)
                : theirsLayer.opacity == 1.0f && (theirsLayer.group_flags & kNodeFlagHasMask) == 0;
            if (!untouched) ++out->skipped;
            continue;
        }
        if (base != nullptr && contentEquals(ancestor, *base, peer, theirsLayer) &&
            base->has_adjust == theirsLayer.has_adjust && base->adjust == theirsLayer.adjust) {
            continue;
        }
        if (isNotPortable(theirsLayer) || (theirsLayer.group_flags & kNodeFlagHasMask) != 0) {
            ++out->skipped;
            continue;
        }
        Incoming in;
        in.peerId = theirsLayer.id;
        std::vector<TilePatchEntry> probe;
        const bool baseBlank = base == nullptr ||
            (packLayer(*ancestor.tileStore_, base->id, tx, ty, probe) && probe.empty());
        probe.clear();
        const bool theirsBlank = packLayer(*peer.tileStore_, theirsLayer.id, tx, ty, probe) && probe.empty();
        // Calque vierge ajouté des deux côtés ou seulement ouvert : rien à apporter.
        if (base == nullptr && theirsBlank) continue;
        if (base != nullptr) {
            const int mineIdx = findLayerIndex(theirsLayer.id);
            // Les deux copies ont fait la même chose : déjà là.
            if (mineIdx >= 0 &&
                contentEquals(*this, layers_[static_cast<std::size_t>(mineIdx)], peer, theirsLayer)) {
                continue;
            }
        }
        if (baseBlank && !theirsBlank) {
            // Rien à doubler à l'ancêtre : son travail s'ajoute tel quel, à côté du calque local s'il existe.
            in.above = base != nullptr && findLayerIndex(theirsLayer.id) >= 0 ? theirsLayer.id : 0u;
            in.counter = &es_peer_merge_report::added;
        } else {
            const int mineIdx = findLayerIndex(theirsLayer.id);
            const LayerState* mineLayer = mineIdx >= 0 ? &layers_[static_cast<std::size_t>(mineIdx)] : nullptr;
            const bool mineUntouched = mineLayer != nullptr && contentEquals(ancestor, *base, *this, *mineLayer);
            in.above = mineLayer != nullptr ? theirsLayer.id : 0u;
            in.visible = false;
            in.counter = mineUntouched ? &es_peer_merge_report::versions : &es_peer_merge_report::conflicts;
        }
        incoming.push_back(in);
    }
    for (const LayerState& base : ancestor.layers_) {
        if (!base.isGroup() && peer.findLayerIndex(base.id) < 0 && findLayerIndex(base.id) >= 0) {
            ++out->removed_by_peer;
        }
    }

    if (incoming.empty()) return ES_OK;
    if (pixelLayerCount() + static_cast<int>(incoming.size()) > static_cast<int>(limits_.max_layers) ||
        nextLayerId_ + incoming.size() > 0xFFFFu) {
        *out = es_peer_merge_report{};
        return ES_ERR_LIMIT;
    }

    const std::string suffix = label != nullptr && label[0] != '\0' ? std::string(label) : copySuffix_;
    for (const Incoming& in : incoming) {
        const LayerState layer = peer.layers_[static_cast<std::size_t>(peer.findLayerIndex(in.peerId))];
        ForkLayerRecord rec;
        rec.external = true;
        rec.newLayerId = nextLayerId_;
        const int aboveIdx = in.above != 0u ? findLayerIndex(in.above) : -1;
        rec.sourceLayerId = aboveIdx >= 0 ? in.above : 0u;
        rec.insertIndex = static_cast<std::int32_t>(aboveIdx >= 0 ? aboveIdx + 1 : static_cast<int>(layers_.size()));
        rec.opacity = layer.opacity;
        rec.blendMode = layer.blend_mode;
        rec.flags = static_cast<std::uint8_t>((in.visible && layer.visible ? 1u : 0u) | (layer.clip ? 4u : 0u));
        rec.name = layer.name.empty() ? suffix : layer.name + " (" + suffix + ")";
        if (!packLayer(*peer.tileStore_, layer.id, tx, ty, rec.tiles)) {
            ++out->skipped;
            continue;
        }
        const int committed = commitForkLayer(rec);
        if (committed < 0) return committed;
        ++(out->*(in.counter));
    }
    return ES_OK;
}

} // namespace esquisse
