#pragma once

#include "core/RenderBackend.hpp"
#include "tiles/TileConstants.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace esquisse::test {

class FakeBackend final : public RenderBackend {
public:
    explicit FakeBackend(int readbackLatency = 0)
        : readbackLatency_(readbackLatency) {}

    void setReadbackLatency(int latency) noexcept { readbackLatency_ = latency; }

    bool init(int canvasW, int canvasH) override {
        if (canvasW <= 0 || canvasH <= 0) {
            return false;
        }
        width_ = canvasW;
        height_ = canvasH;
        const std::size_t pxCount = static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_);
        below_.assign(pxCount * 4u, 0u);
        active_.assign(pxCount * 4u, 0u);
        above_.assign(pxCount * 4u, 0u);
        display_.assign(pxCount * 4u, 0u);
        wet_.assign(pxCount, 0u);
        pending_.clear();
        ready_ = true;
        ++initCalls_;
        return true;
    }

    void release() override {
        ready_ = false;
        below_.clear();
        active_.clear();
        above_.clear();
        display_.clear();
        wet_.clear();
        pending_.clear();
        ++releaseCalls_;
    }

    bool ready() const override { return ready_; }

    void uploadActiveTile(int tx, int ty, const std::uint8_t* pixels) override {
        ++uploadActiveCalls_;
        writeTileToBuffer(active_, tx, ty, pixels);
    }

    void beginStroke(const StrokeStyle& style) override {
        style_ = style;
    }

    void stampWet(const Dab* dabs, int n) override {
        if (!ready_ || dabs == nullptr || n <= 0) {
            return;
        }
        for (int i = 0; i < n; ++i) {
            const Dab& d = dabs[i];
            const float r = std::max(0.5f, d.radius);
            const float flow = std::clamp(d.flow, 0.0f, 1.0f);
            const int x0 = std::max(0, static_cast<int>(std::floor(d.x - r)));
            const int y0 = std::max(0, static_cast<int>(std::floor(d.y - r)));
            const int x1 = std::min(width_, static_cast<int>(std::ceil(d.x + r)));
            const int y1 = std::min(height_, static_cast<int>(std::ceil(d.y + r)));
            const float rSq = r * r;
            for (int y = y0; y < y1; ++y) {
                const float dy = (static_cast<float>(y) + 0.5f) - d.y;
                for (int x = x0; x < x1; ++x) {
                    const float dx = (static_cast<float>(x) + 0.5f) - d.x;
                    if (dx * dx + dy * dy <= rSq) {
                        const std::size_t idx =
                            static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                            static_cast<std::size_t>(x);
                        const float cur = static_cast<float>(wet_[idx]) / 255.0f;
                        const float next = std::min(1.0f, cur + (1.0f - cur) * flow);
                        wet_[idx] = static_cast<std::uint8_t>(std::lround(next * 255.0f));
                    }
                }
            }
        }
    }

    void clearWet(const CanvasRect& r) override {
        ++clearWetCalls_;
        if (!ready_ || r.empty()) {
            return;
        }
        const int x0 = std::max(0, r.x0);
        const int y0 = std::max(0, r.y0);
        const int x1 = std::min(width_, r.x1);
        const int y1 = std::min(height_, r.y1);
        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
                const std::size_t idx =
                    static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                    static_cast<std::size_t>(x);
                wet_[idx] = 0u;
            }
        }
    }

    void commitWet(const CanvasRect& r) override {
        ++commitWetCalls_;
        if (!ready_ || r.empty()) {
            return;
        }
        const int x0 = std::max(0, r.x0);
        const int y0 = std::max(0, r.y0);
        const int x1 = std::min(width_, r.x1);
        const int y1 = std::min(height_, r.y1);
        const float sr = static_cast<float>((style_.rgba >> 16) & 0xFFu) / 255.0f;
        const float sg = static_cast<float>((style_.rgba >> 8) & 0xFFu) / 255.0f;
        const float sb = static_cast<float>(style_.rgba & 0xFFu) / 255.0f;
        const float op = std::clamp(style_.opacity, 0.0f, 1.0f);

        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
                const std::size_t idx =
                    static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                    static_cast<std::size_t>(x);
                const float w = (static_cast<float>(wet_[idx]) / 255.0f) * op;
                wet_[idx] = 0u;
                if (w <= 0.0f) {
                    continue;
                }
                std::uint8_t* p = active_.data() + idx * 4u;
                if (style_.erase) {
                    const float keep = 1.0f - w;
                    p[0] = toByte(static_cast<float>(p[0]) / 255.0f * keep);
                    p[1] = toByte(static_cast<float>(p[1]) / 255.0f * keep);
                    p[2] = toByte(static_cast<float>(p[2]) / 255.0f * keep);
                    p[3] = toByte(static_cast<float>(p[3]) / 255.0f * keep);
                } else {
                    const float inv = 1.0f - w;
                    const float dr = static_cast<float>(p[0]) / 255.0f;
                    const float dg = static_cast<float>(p[1]) / 255.0f;
                    const float db = static_cast<float>(p[2]) / 255.0f;
                    const float da = static_cast<float>(p[3]) / 255.0f;
                    p[0] = toByte(sr * w + dr * inv);
                    p[1] = toByte(sg * w + dg * inv);
                    p[2] = toByte(sb * w + db * inv);
                    p[3] = toByte(w + da * inv);
                }
            }
        }
    }

    ReadbackTicket requestReadback(int tx, int ty) override {
        const ReadbackTicket ticket = nextTicket_++;
        PendingReadback pr;
        pr.pixels = readTileFromBuffer(active_, tx, ty);
        pr.pollsRemaining = std::max(0, readbackLatency_);
        pending_[ticket] = std::move(pr);
        ++requestReadbackCalls_;
        return ticket;
    }

    bool pollReadback(ReadbackTicket t, std::uint8_t* out) override {
        auto it = pending_.find(t);
        if (it == pending_.end()) {
            return false;
        }
        if (it->second.pollsRemaining > 0) {
            --it->second.pollsRemaining;
            return false;
        }
        if (out != nullptr) {
            std::memcpy(out, it->second.pixels.data(), kTileBytes);
        }
        pending_.erase(it);
        return true;
    }

    void flushReadbacks() override {
        ++flushCalls_;
        for (auto& [ticket, pr] : pending_) {
            (void)ticket;
            pr.pollsRemaining = 0;
        }
    }

    void beginComposite(Composite which) override {
        auto& buf = (which == Composite::Below) ? below_ : above_;
        std::fill(buf.begin(), buf.end(), 0u);
    }

    void compositeTile(Composite which, int tx, int ty, const std::uint8_t* pixels,
                       float opacity, BlendMode mode) override {
        if (!ready_ || pixels == nullptr || opacity <= 0.0f) {
            return;
        }
        auto& dst = (which == Composite::Below) ? below_ : above_;
        const int baseX = tx * static_cast<int>(kTileWidth);
        const int baseY = ty * static_cast<int>(kTileHeight);
        const float op = std::clamp(opacity, 0.0f, 1.0f);

        for (int py = 0; py < static_cast<int>(kTileHeight); ++py) {
            const int gy = baseY + py;
            if (gy < 0 || gy >= height_) {
                continue;
            }
            for (int px = 0; px < static_cast<int>(kTileWidth); ++px) {
                const int gx = baseX + px;
                if (gx < 0 || gx >= width_) {
                    continue;
                }
                const std::size_t sIdx =
                    (static_cast<std::size_t>(py) * kTileWidth + static_cast<std::size_t>(px)) * 4u;
                const float sr = (static_cast<float>(pixels[sIdx + 0u]) / 255.0f) * op;
                const float sg = (static_cast<float>(pixels[sIdx + 1u]) / 255.0f) * op;
                const float sb = (static_cast<float>(pixels[sIdx + 2u]) / 255.0f) * op;
                const float sa = (static_cast<float>(pixels[sIdx + 3u]) / 255.0f) * op;
                if (sa <= 0.0f && sr <= 0.0f && sg <= 0.0f && sb <= 0.0f) {
                    continue;
                }

                const std::size_t dIdx =
                    (static_cast<std::size_t>(gy) * static_cast<std::size_t>(width_) +
                     static_cast<std::size_t>(gx)) * 4u;
                const float dr = static_cast<float>(dst[dIdx + 0u]) / 255.0f;
                const float dg = static_cast<float>(dst[dIdx + 1u]) / 255.0f;
                const float db = static_cast<float>(dst[dIdx + 2u]) / 255.0f;
                const float da = static_cast<float>(dst[dIdx + 3u]) / 255.0f;

                if (mode == BlendMode::Normal) {
                    const float inv = 1.0f - sa;
                    dst[dIdx + 0u] = toByte(sr + dr * inv);
                    dst[dIdx + 1u] = toByte(sg + dg * inv);
                    dst[dIdx + 2u] = toByte(sb + db * inv);
                    dst[dIdx + 3u] = toByte(sa + da * inv);
                } else {
                    const float invSa = 1.0f - sa;
                    const float invDa = 1.0f - da;
                    dst[dIdx + 0u] = toByte(sr * dr + sr * invDa + dr * invSa);
                    dst[dIdx + 1u] = toByte(sg * dg + sg * invDa + dg * invSa);
                    dst[dIdx + 2u] = toByte(sb * db + sb * invDa + db * invSa);
                    dst[dIdx + 3u] = toByte(sa + da * invSa);
                }
            }
        }
    }

    void endComposite(Composite) override {}

    void present(const float view[9], const CanvasRect& dirty,
                 const Dab* screenOnlyDabs, int nScreenOnly) override {
        (void)view;
        (void)dirty;
        (void)screenOnlyDabs;
        lastScreenOnlyCount_ = nScreenOnly;
        ++presentCalls_;
    }

    // --- Méthodes d'inspection pour les tests ---
    std::vector<std::uint8_t> readActiveTile(int tx, int ty) const {
        return readTileFromBuffer(active_, tx, ty);
    }
    std::vector<std::uint8_t> readBelowTile(int tx, int ty) const {
        return readTileFromBuffer(below_, tx, ty);
    }
    std::vector<std::uint8_t> readAboveTile(int tx, int ty) const {
        return readTileFromBuffer(above_, tx, ty);
    }
    bool wetIsAllZero() const noexcept {
        for (std::uint8_t v : wet_) {
            if (v != 0u) {
                return false;
            }
        }
        return true;
    }

    int initCalls() const noexcept { return initCalls_; }
    int releaseCalls() const noexcept { return releaseCalls_; }
    int uploadActiveCalls() const noexcept { return uploadActiveCalls_; }
    int clearWetCalls() const noexcept { return clearWetCalls_; }
    int commitWetCalls() const noexcept { return commitWetCalls_; }
    int requestReadbackCalls() const noexcept { return requestReadbackCalls_; }
    int flushCalls() const noexcept { return flushCalls_; }
    int presentCalls() const noexcept { return presentCalls_; }
    int lastScreenOnlyCount() const noexcept { return lastScreenOnlyCount_; }
    std::size_t pendingReadbacksCount() const noexcept { return pending_.size(); }

private:
    struct PendingReadback {
        std::vector<std::uint8_t> pixels;
        int pollsRemaining = 0;
    };

    static std::uint8_t toByte(float v) noexcept {
        return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
    }

    std::vector<std::uint8_t> readTileFromBuffer(const std::vector<std::uint8_t>& buf, int tx, int ty) const {
        std::vector<std::uint8_t> out(kTileBytes, 0u);
        if (!ready_) {
            return out;
        }
        const int baseX = tx * static_cast<int>(kTileWidth);
        const int baseY = ty * static_cast<int>(kTileHeight);
        for (int py = 0; py < static_cast<int>(kTileHeight); ++py) {
            const int gy = baseY + py;
            if (gy < 0 || gy >= height_) {
                continue;
            }
            for (int px = 0; px < static_cast<int>(kTileWidth); ++px) {
                const int gx = baseX + px;
                if (gx < 0 || gx >= width_) {
                    continue;
                }
                const std::size_t srcIdx =
                    (static_cast<std::size_t>(gy) * static_cast<std::size_t>(width_) +
                     static_cast<std::size_t>(gx)) * 4u;
                const std::size_t dstIdx =
                    (static_cast<std::size_t>(py) * kTileWidth + static_cast<std::size_t>(px)) * 4u;
                std::memcpy(out.data() + dstIdx, buf.data() + srcIdx, 4u);
            }
        }
        return out;
    }

    void writeTileToBuffer(std::vector<std::uint8_t>& buf, int tx, int ty, const std::uint8_t* pixels) {
        if (!ready_) {
            return;
        }
        const int baseX = tx * static_cast<int>(kTileWidth);
        const int baseY = ty * static_cast<int>(kTileHeight);
        for (int py = 0; py < static_cast<int>(kTileHeight); ++py) {
            const int gy = baseY + py;
            if (gy < 0 || gy >= height_) {
                continue;
            }
            for (int px = 0; px < static_cast<int>(kTileWidth); ++px) {
                const int gx = baseX + px;
                if (gx < 0 || gx >= width_) {
                    continue;
                }
                const std::size_t dstIdx =
                    (static_cast<std::size_t>(gy) * static_cast<std::size_t>(width_) +
                     static_cast<std::size_t>(gx)) * 4u;
                if (pixels == nullptr) {
                    std::memset(buf.data() + dstIdx, 0, 4u);
                } else {
                    const std::size_t srcIdx =
                        (static_cast<std::size_t>(py) * kTileWidth + static_cast<std::size_t>(px)) * 4u;
                    std::memcpy(buf.data() + dstIdx, pixels + srcIdx, 4u);
                }
            }
        }
    }

    int readbackLatency_ = 0;
    bool ready_ = false;
    int width_ = 0;
    int height_ = 0;
    StrokeStyle style_{};
    std::vector<std::uint8_t> below_;
    std::vector<std::uint8_t> active_;
    std::vector<std::uint8_t> above_;
    std::vector<std::uint8_t> display_;
    std::vector<std::uint8_t> wet_;
    ReadbackTicket nextTicket_ = 1;
    std::unordered_map<ReadbackTicket, PendingReadback> pending_;

    int initCalls_ = 0;
    int releaseCalls_ = 0;
    int uploadActiveCalls_ = 0;
    int clearWetCalls_ = 0;
    int commitWetCalls_ = 0;
    int requestReadbackCalls_ = 0;
    int flushCalls_ = 0;
    int presentCalls_ = 0;
    int lastScreenOnlyCount_ = 0;
};

} // namespace esquisse::test
