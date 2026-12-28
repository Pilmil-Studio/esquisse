#pragma once

#include "core/RenderBackend.hpp"
#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace esquisse::test {

class FakeBackend : public RenderBackend {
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
        clipBase_.assign(pxCount * 4u, 0u);
        display_.assign(pxCount * 4u, 0u);
        wet_.assign(pxCount, 0u);
        gpuSlots_.assign(static_cast<std::size_t>(gpuSlotsRequested_), std::vector<std::uint8_t>(kTileBytes, 0u));
        pending_.clear();
        activeClipped_ = false;
        finalMode_ = false;
        hasPrevDirectDab_ = false;
        ready_ = true;
        ++initCalls_;
        return true;
    }

    void release() override {
        ready_ = false;
        below_.clear();
        active_.clear();
        above_.clear();
        clipBase_.clear();
        display_.clear();
        wet_.clear();
        gpuSlots_.clear();
        pending_.clear();
        activeClipped_ = false;
        finalMode_ = false;
        hasPrevDirectDab_ = false;
        ++releaseCalls_;
    }

    bool ready() const override { return ready_; }

    // Historique GPU (évolution 17, phase 4) : emplacements gardés en RAM, comme un atlas.
    void setGpuSnapshotCapacity(int slots) override { gpuSlotsRequested_ = std::max(0, slots); }
    int gpuSnapshotCapacity() const override { return ready_ ? static_cast<int>(gpuSlots_.size()) : 0; }
    void gpuSnapshotTile(int slot, int tx, int ty) override {
        ++gpuSnapshotCalls_;
        gpuSlots_.at(static_cast<std::size_t>(slot)) = readTileFromBuffer(active_, tx, ty);
    }
    void gpuSwapTile(int slot, int tx, int ty) override {
        ++gpuSwapCalls_;
        auto& s = gpuSlots_.at(static_cast<std::size_t>(slot));
        std::vector<std::uint8_t> current = readTileFromBuffer(active_, tx, ty);
        writeTileToBuffer(active_, tx, ty, s.data());
        s = std::move(current);
    }
    ReadbackTicket requestGpuSnapshotReadback(int slot, int tx, int ty) override {
        (void)tx;
        (void)ty;
        const ReadbackTicket ticket = nextTicket_++;
        PendingReadback pr;
        pr.pixels = gpuSlots_.at(static_cast<std::size_t>(slot));
        pr.pollsRemaining = std::max(0, readbackLatency_);
        pending_[ticket] = std::move(pr);
        ++gpuReadbackCalls_;
        return ticket;
    }
    bool readGpuSnapshotNow(int slot, int tx, int ty, std::uint8_t* out) override {
        (void)tx;
        (void)ty;
        const auto& s = gpuSlots_.at(static_cast<std::size_t>(slot));
        std::memcpy(out, s.data(), kTileBytes);
        return true;
    }
    int gpuSnapshotCalls() const noexcept { return gpuSnapshotCalls_; }
    int gpuSwapCalls() const noexcept { return gpuSwapCalls_; }
    int gpuReadbackCalls() const noexcept { return gpuReadbackCalls_; }

    void uploadActiveTile(int tx, int ty, const std::uint8_t* pixels) override {
        ++uploadActiveCalls_;
        writeTileToBuffer(active_, tx, ty, pixels);
    }

    void beginStroke(const StrokeStyle& style) override {
        style_ = style;
        hasPrevDirectDab_ = false;
        if (ready_) {
            std::fill(wet_.begin(), wet_.end(), static_cast<std::uint16_t>(0u));
        }
    }

    void stampWet(const Dab* dabs, int n) override {
        if (!ready_ || dabs == nullptr || n <= 0) {
            return;
        }
        for (int i = 0; i < n; ++i) {
            const Dab& d = dabs[i];
            if (d.radius <= 0.0f || d.flow <= 0.0f) {
                continue;
            }
            const float r = std::max(0.5f, d.radius);
            const float flow = std::clamp(d.flow, 0.0f, 1.0f);
            const int x0 = std::max(0, static_cast<int>(std::floor(d.x - r)));
            const int y0 = std::max(0, static_cast<int>(std::floor(d.y - r)));
            const int x1 = std::min(width_, static_cast<int>(std::ceil(d.x + r)));
            const int y1 = std::min(height_, static_cast<int>(std::ceil(d.y + r)));
            const pixel_math::DabFrame frame = pixel_math::makeDabFrame(d);
            for (int y = y0; y < y1; ++y) {
                const float dy = (static_cast<float>(y) + 0.5f) - d.y;
                for (int x = x0; x < x1; ++x) {
                    const float dx = (static_cast<float>(x) + 0.5f) - d.x;
                    const float dist = pixel_math::dabDistance(frame, dx, dy);
                    const float cov = dabCoverage(dist, r, style_.hardness);
                    if (cov <= 0.0f) {
                        continue;
                    }
                    const std::size_t idx =
                        static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                        static_cast<std::size_t>(x);
                    const float cur = static_cast<float>(wet_[idx]) / 65535.0f;
                    const float next = std::min(1.0f, cur + (1.0f - cur) * cov * flow);
                    wet_[idx] = static_cast<std::uint16_t>(std::lround(next * 65535.0f));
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

        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
                const std::size_t idx =
                    static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                    static_cast<std::size_t>(x);
                const float wetVal = static_cast<float>(wet_[idx]) / 65535.0f;
                wet_[idx] = 0u;
                if (wetVal <= 0.0f) {
                    continue;
                }
                applyWetToPixel(active_.data() + idx * 4u, wetVal);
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
                       float opacity, BlendMode mode, const std::uint8_t* clipBase) override {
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
                float scale = op;
                if (clipBase != nullptr) {
                    scale *= static_cast<float>(clipBase[sIdx + 3u]) / 255.0f;
                }
                if (scale <= 0.0f) {
                    continue;
                }
                const float sr = (static_cast<float>(pixels[sIdx + 0u]) / 255.0f) * scale;
                const float sg = (static_cast<float>(pixels[sIdx + 1u]) / 255.0f) * scale;
                const float sb = (static_cast<float>(pixels[sIdx + 2u]) / 255.0f) * scale;
                const float sa = (static_cast<float>(pixels[sIdx + 3u]) / 255.0f) * scale;
                if (sa <= 0.0f && sr <= 0.0f && sg <= 0.0f && sb <= 0.0f) {
                    continue;
                }

                const std::size_t dIdx =
                    (static_cast<std::size_t>(gy) * static_cast<std::size_t>(width_) +
                     static_cast<std::size_t>(gx)) * 4u;
                blendPremulFloat(dst.data() + dIdx, sr, sg, sb, sa, mode);
            }
        }
    }

    void endComposite(Composite) override {}

    void setActiveOpacity(float) override {}

    void setActiveClipped(bool clipped) override {
        activeClipped_ = clipped;
    }

    void uploadClipBaseTile(int tx, int ty, const std::uint8_t* pixels) override {
        writeTileToBuffer(clipBase_, tx, ty, pixels);
    }

    void setFinalMode(bool enabled) override {
        finalMode_ = enabled;
    }

    void finalTileBegin(int tx, int ty) override {
        ++finalTileBeginCalls_;
        finalTx_ = tx;
        finalTy_ = ty;
        finalTileWork_.assign(kTileBytes, 0u);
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
                const std::size_t gIdx =
                    static_cast<std::size_t>(gy) * static_cast<std::size_t>(width_) +
                    static_cast<std::size_t>(gx);
                const std::size_t tIdx =
                    (static_cast<std::size_t>(py) * kTileWidth + static_cast<std::size_t>(px)) * 4u;

                std::array<std::uint8_t, 4> pxOut{};
                std::memcpy(pxOut.data(), below_.data() + gIdx * 4u, 4u);
                composeActiveWithWetPixel(gIdx, pxOut.data());
                std::memcpy(finalTileWork_.data() + tIdx, pxOut.data(), 4u);
            }
        }
    }

    void finalTileApply(const std::uint8_t* pixels, float opacity, BlendMode mode,
                        const std::uint8_t* clipBase) override {
        ++finalTileApplyCalls_;
        if (!ready_ || pixels == nullptr || opacity <= 0.0f) {
            return;
        }
        const int baseX = finalTx_ * static_cast<int>(kTileWidth);
        const int baseY = finalTy_ * static_cast<int>(kTileHeight);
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
                const std::size_t tIdx =
                    (static_cast<std::size_t>(py) * kTileWidth + static_cast<std::size_t>(px)) * 4u;
                float scale = op;
                if (clipBase != nullptr) {
                    scale *= static_cast<float>(clipBase[tIdx + 3u]) / 255.0f;
                }
                if (scale <= 0.0f) {
                    continue;
                }
                const float sr = (static_cast<float>(pixels[tIdx + 0u]) / 255.0f) * scale;
                const float sg = (static_cast<float>(pixels[tIdx + 1u]) / 255.0f) * scale;
                const float sb = (static_cast<float>(pixels[tIdx + 2u]) / 255.0f) * scale;
                const float sa = (static_cast<float>(pixels[tIdx + 3u]) / 255.0f) * scale;
                if (sa <= 0.0f && sr <= 0.0f && sg <= 0.0f && sb <= 0.0f) {
                    continue;
                }
                blendPremulFloat(finalTileWork_.data() + tIdx, sr, sg, sb, sa, mode);
            }
        }
    }

    void finalTileEnd() override {
        ++finalTileEndCalls_;
        if (!ready_) {
            return;
        }
        writeTileToBuffer(above_, finalTx_, finalTy_, finalTileWork_.data());
    }

    void stampDirect(const Dab* dabs, int n, const DirectParams& params) override {
        ++stampDirectCalls_;
        if (!ready_ || dabs == nullptr || n <= 0) {
            return;
        }
        const float strength = std::clamp(params.strength, 0.0f, 1.0f);
        std::vector<std::uint8_t> snapshot;

        for (int i = 0; i < n; ++i) {
            const Dab& d = dabs[i];
            if (!hasPrevDirectDab_) {
                prevDirectX_ = d.x;
                prevDirectY_ = d.y;
                hasPrevDirectDab_ = true;
                continue;
            }
            const float dxMove = d.x - prevDirectX_;
            const float dyMove = d.y - prevDirectY_;
            prevDirectX_ = d.x;
            prevDirectY_ = d.y;

            if (d.radius <= 0.0f || d.flow <= 0.0f || strength <= 0.0f) {
                continue;
            }
            const float r = std::max(0.5f, d.radius);
            const float flow = std::clamp(d.flow, 0.0f, 1.0f);
            const int x0 = std::max(0, static_cast<int>(std::floor(d.x - r)));
            const int y0 = std::max(0, static_cast<int>(std::floor(d.y - r)));
            const int x1 = std::min(width_, static_cast<int>(std::ceil(d.x + r)));
            const int y1 = std::min(height_, static_cast<int>(std::ceil(d.y + r)));
            if (x0 >= x1 || y0 >= y1) {
                continue;
            }

            snapshot = active_;
            for (int y = y0; y < y1; ++y) {
                const float dy = (static_cast<float>(y) + 0.5f) - d.y;
                for (int x = x0; x < x1; ++x) {
                    const float dx = (static_cast<float>(x) + 0.5f) - d.x;
                    const float dist = std::sqrt(dx * dx + dy * dy);
                    const float cov = dabCoverage(dist, r, style_.hardness);
                    if (cov <= 0.0f) {
                        continue;
                    }
                    const float k = std::clamp(cov * flow * strength, 0.0f, 1.0f);
                    if (k <= 0.0f) {
                        continue;
                    }
                    const std::size_t dstIdx =
                        (static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                         static_cast<std::size_t>(x)) * 4u;
                    const std::uint8_t* cur = snapshot.data() + dstIdx;
                    const std::array<float, 4> pulled = sampleBilinear(
                        snapshot, static_cast<float>(x) - dxMove, static_cast<float>(y) - dyMove);
                    const float invK = 1.0f - k;
                    const float outR = (static_cast<float>(cur[0]) / 255.0f) * invK + pulled[0] * k;
                    const float outG = (static_cast<float>(cur[1]) / 255.0f) * invK + pulled[1] * k;
                    const float outB = (static_cast<float>(cur[2]) / 255.0f) * invK + pulled[2] * k;
                    const float outA = (static_cast<float>(cur[3]) / 255.0f) * invK + pulled[3] * k;

                    if (style_.alphaLock) {
                        const float origA = static_cast<float>(cur[3]) / 255.0f;
                        if (origA <= 0.0f) {
                            std::memset(active_.data() + dstIdx, 0, 4u);
                        } else {
                            const float rgbScale = (outA > 1e-6f) ? (origA / outA) : 0.0f;
                            active_[dstIdx + 0u] = toByte(std::min(origA, outR * rgbScale));
                            active_[dstIdx + 1u] = toByte(std::min(origA, outG * rgbScale));
                            active_[dstIdx + 2u] = toByte(std::min(origA, outB * rgbScale));
                            active_[dstIdx + 3u] = cur[3];
                        }
                    } else {
                        active_[dstIdx + 0u] = toByte(outR);
                        active_[dstIdx + 1u] = toByte(outG);
                        active_[dstIdx + 2u] = toByte(outB);
                        active_[dstIdx + 3u] = toByte(outA);
                    }
                }
            }
        }
    }

    void setPresentOptions(const PresentOptions& options) override {
        presentOptions_ = options;
        ++setPresentOptionsCalls_;
    }

    void present(const float view[9], const CanvasRect& dirty,
                 const Dab* screenOnlyDabs, int nScreenOnly) override {
        (void)view;
        lastScreenOnlyCount_ = nScreenOnly;
        lastScreenOnlyDabs_.assign(screenOnlyDabs, screenOnlyDabs + (screenOnlyDabs ? nScreenOnly : 0));
        ++presentCalls_;
        if (!ready_) {
            return;
        }
        const int x0 = dirty.empty() ? 0 : std::max(0, dirty.x0);
        const int y0 = dirty.empty() ? 0 : std::max(0, dirty.y0);
        const int x1 = dirty.empty() ? width_ : std::min(width_, dirty.x1);
        const int y1 = dirty.empty() ? height_ : std::min(height_, dirty.y1);

        const std::uint8_t paperR = static_cast<std::uint8_t>((presentOptions_.paperColor >> 16) & 0xFFu);
        const std::uint8_t paperG = static_cast<std::uint8_t>((presentOptions_.paperColor >> 8) & 0xFFu);
        const std::uint8_t paperB = static_cast<std::uint8_t>(presentOptions_.paperColor & 0xFFu);

        for (int y = y0; y < y1; ++y) {
            for (int x = x0; x < x1; ++x) {
                const std::size_t gIdx =
                    static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                    static_cast<std::size_t>(x);
                std::array<std::uint8_t, 4> px = {paperR, paperG, paperB, 255u};
                if (finalMode_) {
                    const std::uint8_t* f = above_.data() + gIdx * 4u;
                    blendPremulFloat(px.data(),
                                     static_cast<float>(f[0]) / 255.0f,
                                     static_cast<float>(f[1]) / 255.0f,
                                     static_cast<float>(f[2]) / 255.0f,
                                     static_cast<float>(f[3]) / 255.0f,
                                     BlendMode::Normal);
                } else {
                    const std::uint8_t* b = below_.data() + gIdx * 4u;
                    blendPremulFloat(px.data(),
                                     static_cast<float>(b[0]) / 255.0f,
                                     static_cast<float>(b[1]) / 255.0f,
                                     static_cast<float>(b[2]) / 255.0f,
                                     static_cast<float>(b[3]) / 255.0f,
                                     BlendMode::Normal);
                    composeActiveWithWetPixel(gIdx, px.data());
                    const std::uint8_t* a = above_.data() + gIdx * 4u;
                    blendPremulFloat(px.data(),
                                     static_cast<float>(a[0]) / 255.0f,
                                     static_cast<float>(a[1]) / 255.0f,
                                     static_cast<float>(a[2]) / 255.0f,
                                     static_cast<float>(a[3]) / 255.0f,
                                     BlendMode::Normal);
                }
                if (presentOptions_.grayscale) {
                    const float l = 0.2126f * static_cast<float>(px[0]) +
                                    0.7152f * static_cast<float>(px[1]) +
                                    0.0722f * static_cast<float>(px[2]);
                    const std::uint8_t g = static_cast<std::uint8_t>(std::lround(std::clamp(l, 0.0f, 255.0f)));
                    px[0] = g;
                    px[1] = g;
                    px[2] = g;
                }
                std::memcpy(display_.data() + gIdx * 4u, px.data(), 4u);
            }
        }
        (void)screenOnlyDabs;
    }

    // --- Méthodes d'inspection pour les tests ---
    const std::vector<Dab>& lastScreenOnlyDabs() const noexcept { return lastScreenOnlyDabs_; }
    std::vector<std::uint8_t> readActiveTile(int tx, int ty) const {
        return readTileFromBuffer(active_, tx, ty);
    }
    std::vector<std::uint8_t> readBelowTile(int tx, int ty) const {
        return readTileFromBuffer(below_, tx, ty);
    }
    std::vector<std::uint8_t> readAboveTile(int tx, int ty) const {
        return readTileFromBuffer(above_, tx, ty);
    }
    std::vector<std::uint8_t> readDisplayTile(int tx, int ty) const {
        return readTileFromBuffer(display_, tx, ty);
    }
    std::array<std::uint8_t, 4> readPixel(const std::vector<std::uint8_t>& buf, int x, int y) const {
        if (!ready_ || x < 0 || y < 0 || x >= width_ || y >= height_) {
            return {0, 0, 0, 0};
        }
        const std::size_t idx =
            (static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
             static_cast<std::size_t>(x)) * 4u;
        return {buf[idx], buf[idx + 1], buf[idx + 2], buf[idx + 3]};
    }
    std::array<std::uint8_t, 4> readClipBasePixel(int x, int y) const { return readPixel(clipBase_, x, y); }
    std::array<std::uint8_t, 4> readActivePixel(int x, int y) const { return readPixel(active_, x, y); }
    std::array<std::uint8_t, 4> readBelowPixel(int x, int y) const { return readPixel(below_, x, y); }
    std::array<std::uint8_t, 4> readAbovePixel(int x, int y) const { return readPixel(above_, x, y); }
    std::array<std::uint8_t, 4> readDisplayPixel(int x, int y) const { return readPixel(display_, x, y); }

    bool wetIsAllZero() const noexcept {
        for (std::uint16_t v : wet_) {
            if (v != 0u) {
                return false;
            }
        }
        return true;
    }

    bool finalModeEnabled() const noexcept { return finalMode_; }
    bool activeClipped() const noexcept { return activeClipped_; }
    const PresentOptions& presentOptions() const noexcept { return presentOptions_; }

    int initCalls() const noexcept { return initCalls_; }
    int releaseCalls() const noexcept { return releaseCalls_; }
    int uploadActiveCalls() const noexcept { return uploadActiveCalls_; }
    int clearWetCalls() const noexcept { return clearWetCalls_; }
    int commitWetCalls() const noexcept { return commitWetCalls_; }
    int requestReadbackCalls() const noexcept { return requestReadbackCalls_; }
    int flushCalls() const noexcept { return flushCalls_; }
    int presentCalls() const noexcept { return presentCalls_; }
    int finalTileBeginCalls() const noexcept { return finalTileBeginCalls_; }
    int finalTileApplyCalls() const noexcept { return finalTileApplyCalls_; }
    int finalTileEndCalls() const noexcept { return finalTileEndCalls_; }
    int stampDirectCalls() const noexcept { return stampDirectCalls_; }
    int setPresentOptionsCalls() const noexcept { return setPresentOptionsCalls_; }
    int lastScreenOnlyCount() const noexcept { return lastScreenOnlyCount_; }
    std::size_t pendingReadbacksCount() const noexcept { return pending_.size(); }

private:
    int gpuSlotsRequested_ = 0;
    std::vector<std::vector<std::uint8_t>> gpuSlots_;
    int gpuSnapshotCalls_ = 0;
    int gpuSwapCalls_ = 0;
    int gpuReadbackCalls_ = 0;
    struct PendingReadback {
        std::vector<std::uint8_t> pixels;
        int pollsRemaining = 0;
    };

    static std::uint8_t toByte(float v) noexcept {
        return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
    }

    static float dabCoverage(float dist, float radius, float hardness) noexcept {
        if (radius <= 0.0f || dist >= radius) {
            return 0.0f;
        }
        const float h = std::clamp(hardness, 0.0f, 1.0f);
        const float inner = radius * h;
        if (dist <= inner) {
            return 1.0f;
        }
        const float span = radius - inner;
        if (span <= 0.0f) {
            return 1.0f;
        }
        const float t = std::clamp((dist - inner) / span, 0.0f, 1.0f);
        return 1.0f - (t * t * (3.0f - 2.0f * t));
    }

    static float blendSeparable(float cb, float cs, BlendMode mode) noexcept {
        switch (mode) {
        case BlendMode::Normal: return cs;
        case BlendMode::Multiply: return cb * cs;
        case BlendMode::Screen: return cb + cs - cb * cs;
        case BlendMode::Overlay:
            return (cb <= 0.5f) ? (2.0f * cb * cs) : (1.0f - 2.0f * (1.0f - cb) * (1.0f - cs));
        case BlendMode::Darken: return std::min(cb, cs);
        case BlendMode::Lighten: return std::max(cb, cs);
        }
        return cs;
    }

    static void blendPremulFloat(std::uint8_t* dst, float sr, float sg, float sb, float sa,
                                 BlendMode mode) noexcept {
        if (sa <= 0.0f && sr <= 0.0f && sg <= 0.0f && sb <= 0.0f) {
            return;
        }
        const float dr = static_cast<float>(dst[0]) / 255.0f;
        const float dg = static_cast<float>(dst[1]) / 255.0f;
        const float db = static_cast<float>(dst[2]) / 255.0f;
        const float da = static_cast<float>(dst[3]) / 255.0f;

        if (mode == BlendMode::Normal || da <= 0.0f) {
            const float inv = 1.0f - sa;
            dst[0] = toByte(sr + dr * inv);
            dst[1] = toByte(sg + dg * inv);
            dst[2] = toByte(sb + db * inv);
            dst[3] = toByte(sa + da * inv);
            return;
        }

        const float cbS[3] = {
            std::clamp(dr / da, 0.0f, 1.0f),
            std::clamp(dg / da, 0.0f, 1.0f),
            std::clamp(db / da, 0.0f, 1.0f),
        };
        const float csS[3] = {
            (sa > 0.0f) ? std::clamp(sr / sa, 0.0f, 1.0f) : 0.0f,
            (sa > 0.0f) ? std::clamp(sg / sa, 0.0f, 1.0f) : 0.0f,
            (sa > 0.0f) ? std::clamp(sb / sa, 0.0f, 1.0f) : 0.0f,
        };
        const float invSa = 1.0f - sa;
        const float invDa = 1.0f - da;
        const float dbPremul[3] = {dr, dg, db};
        const float dsPremul[3] = {sr, sg, sb};
        const float ar = std::clamp(sa + da - sa * da, 0.0f, 1.0f);
        for (int c = 0; c < 3; ++c) {
            const float b = blendSeparable(cbS[c], csS[c], mode);
            const float cr = invSa * dbPremul[c] + invDa * dsPremul[c] + sa * da * b;
            dst[c] = toByte(std::clamp(cr, 0.0f, ar));
        }
        dst[3] = toByte(ar);
    }

    void applyWetToPixel(std::uint8_t* p, float wetVal) const noexcept {
        const float op = std::clamp(style_.opacity, 0.0f, 1.0f);
        const float w = std::clamp(wetVal * op, 0.0f, 1.0f);
        if (w <= 0.0f) {
            return;
        }
        if (style_.erase) {
            if (style_.alphaLock) {
                return;
            }
            const float keep = 1.0f - w;
            p[0] = toByte(static_cast<float>(p[0]) / 255.0f * keep);
            p[1] = toByte(static_cast<float>(p[1]) / 255.0f * keep);
            p[2] = toByte(static_cast<float>(p[2]) / 255.0f * keep);
            p[3] = toByte(static_cast<float>(p[3]) / 255.0f * keep);
            return;
        }

        const float sr = static_cast<float>((style_.rgba >> 16) & 0xFFu) / 255.0f;
        const float sg = static_cast<float>((style_.rgba >> 8) & 0xFFu) / 255.0f;
        const float sb = static_cast<float>(style_.rgba & 0xFFu) / 255.0f;
        const float dr = static_cast<float>(p[0]) / 255.0f;
        const float dg = static_cast<float>(p[1]) / 255.0f;
        const float db = static_cast<float>(p[2]) / 255.0f;
        const float da = static_cast<float>(p[3]) / 255.0f;

        if (style_.alphaLock) {
            if (da <= 0.0f) {
                return;
            }
            const float inv = 1.0f - w;
            p[0] = toByte(sr * w * da + dr * inv);
            p[1] = toByte(sg * w * da + dg * inv);
            p[2] = toByte(sb * w * da + db * inv);
            return;
        }

        if (style_.pigment && da > 0.0f) {
            auto toLin = [](float c) noexcept {
                return std::pow(std::clamp(c, 0.001f, 1.0f), 2.2f);
            };
            auto toKs = [](float r) noexcept {
                const float rc = std::clamp(r, 0.001f, 1.0f);
                return ((1.0f - rc) * (1.0f - rc)) / (2.0f * rc);
            };
            auto fromKs = [](float ks) noexcept {
                const float r = 1.0f + ks - std::sqrt(ks * ks + 2.0f * ks);
                return std::pow(std::clamp(r, 0.0f, 1.0f), 1.0f / 2.2f);
            };
            const float dbS[3] = {
                std::clamp(dr / da, 0.0f, 1.0f),
                std::clamp(dg / da, 0.0f, 1.0f),
                std::clamp(db / da, 0.0f, 1.0f),
            };
            const float srcS[3] = {sr, sg, sb};
            const float outA = std::clamp(da + w * (1.0f - da), 0.0f, 1.0f);
            for (int c = 0; c < 3; ++c) {
                const float ksMix = (1.0f - w) * toKs(toLin(dbS[c])) + w * toKs(toLin(srcS[c]));
                const float mixedStraight = fromKs(ksMix);
                p[c] = toByte(mixedStraight * outA);
            }
            p[3] = toByte(outA);
            return;
        }

        const float inv = 1.0f - w;
        p[0] = toByte(sr * w + dr * inv);
        p[1] = toByte(sg * w + dg * inv);
        p[2] = toByte(sb * w + db * inv);
        p[3] = toByte(w + da * inv);
    }

    void composeActiveWithWetPixel(std::size_t gIdx, std::uint8_t* dst) const noexcept {
        std::array<std::uint8_t, 4> act{};
        std::memcpy(act.data(), active_.data() + gIdx * 4u, 4u);
        const float wetVal = static_cast<float>(wet_[gIdx]) / 65535.0f;
        if (wetVal > 0.0f) {
            applyWetToPixel(act.data(), wetVal);
        }
        float scale = 1.0f;
        if (activeClipped_) {
            scale = static_cast<float>(clipBase_[gIdx * 4u + 3u]) / 255.0f;
        }
        if (scale <= 0.0f || act[3] == 0u) {
            return;
        }
        blendPremulFloat(dst,
                         (static_cast<float>(act[0]) / 255.0f) * scale,
                         (static_cast<float>(act[1]) / 255.0f) * scale,
                         (static_cast<float>(act[2]) / 255.0f) * scale,
                         (static_cast<float>(act[3]) / 255.0f) * scale,
                         BlendMode::Normal);
    }

    std::array<float, 4> sampleBilinear(const std::vector<std::uint8_t>& buf, float x, float y) const noexcept {
        const float cx = std::clamp(x, 0.0f, static_cast<float>(width_ - 1));
        const float cy = std::clamp(y, 0.0f, static_cast<float>(height_ - 1));
        const int x0 = static_cast<int>(std::floor(cx));
        const int y0 = static_cast<int>(std::floor(cy));
        const int x1 = std::min(width_ - 1, x0 + 1);
        const int y1 = std::min(height_ - 1, y0 + 1);
        const float fx = cx - static_cast<float>(x0);
        const float fy = cy - static_cast<float>(y0);

        auto pxAt = [&](int px, int py) noexcept -> std::array<float, 4> {
            const std::size_t i =
                (static_cast<std::size_t>(py) * static_cast<std::size_t>(width_) +
                 static_cast<std::size_t>(px)) * 4u;
            return {
                static_cast<float>(buf[i + 0u]) / 255.0f,
                static_cast<float>(buf[i + 1u]) / 255.0f,
                static_cast<float>(buf[i + 2u]) / 255.0f,
                static_cast<float>(buf[i + 3u]) / 255.0f
            };
        };

        const auto p00 = pxAt(x0, y0);
        const auto p10 = pxAt(x1, y0);
        const auto p01 = pxAt(x0, y1);
        const auto p11 = pxAt(x1, y1);
        std::array<float, 4> out{};
        for (int c = 0; c < 4; ++c) {
            const float top = p00[c] + (p10[c] - p00[c]) * fx;
            const float bot = p01[c] + (p11[c] - p01[c]) * fx;
            out[c] = top + (bot - top) * fy;
        }
        return out;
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
    PresentOptions presentOptions_{};
    bool activeClipped_ = false;
    bool finalMode_ = false;
    int finalTx_ = 0;
    int finalTy_ = 0;
    std::vector<std::uint8_t> finalTileWork_;
    bool hasPrevDirectDab_ = false;
    float prevDirectX_ = 0.0f;
    float prevDirectY_ = 0.0f;

    std::vector<std::uint8_t> below_;
    std::vector<std::uint8_t> active_;
    std::vector<std::uint8_t> above_;
    std::vector<std::uint8_t> clipBase_;
    std::vector<std::uint8_t> display_;
    std::vector<std::uint16_t> wet_;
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
    int finalTileBeginCalls_ = 0;
    int finalTileApplyCalls_ = 0;
    int finalTileEndCalls_ = 0;
    int stampDirectCalls_ = 0;
    int setPresentOptionsCalls_ = 0;
    int lastScreenOnlyCount_ = 0;
    std::vector<Dab> lastScreenOnlyDabs_;
};

} // namespace esquisse::test
