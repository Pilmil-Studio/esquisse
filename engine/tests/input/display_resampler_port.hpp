// Port C++ fidèle de app/src/main/kotlin/fr/pilmil/esquisse/input/DisplayResampler.kt
// Version portée : dernier commit touchant ce fichier = f0df8c2b640d671ef7d84f6e2f1b5bcbb8efbb0b
// (git log -1 --format=%H -- app/src/main/kotlin/fr/pilmil/esquisse/input/DisplayResampler.kt).
// À resynchroniser à la main si le Kotlin change : mêmes constantes, mêmes gardes, même ordre des opérations.
// Différence de forme seulement : RawSampleBuffer (Kotlin) devient std::vector<ResamplerSample>.
#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <limits>
#include <vector>

namespace esquisse::test {

struct ResamplerSample {
    float sx = 0, sy = 0;
    double t = 0;
    float pressure = -1, touchMajor = -1, tilt = 0, orientation = 0;
};

class DisplayResamplerPort {
public:
    static constexpr int kDefaultCapacity = 256;
    static constexpr double kDefaultDelayMs = 10.0;
    static constexpr double kMinDelayMs = 6.0;
    static constexpr double kMaxDelayMs = 30.0;
    static constexpr double kDelayFactor = 1.25;
    static constexpr int kMinIntervals = 3;
    static constexpr double kHoldMinGapMs = 12.0;
    static constexpr int kWindow = 15;

    explicit DisplayResamplerPort(int capacity = kDefaultCapacity)
        : capacity_(capacity), buf_(static_cast<std::size_t>(capacity)) {}

    int pendingCount() const { return size_ + static_cast<int>(spill_.size()); }

    double delayMs() const {
        if (intervalCount_ < kMinIntervals) return kDefaultDelayMs;
        std::array<float, kWindow> sorted{};
        for (int i = 0; i < intervalCount_; ++i) sorted[i] = intervals_[i];
        std::sort(sorted.begin(), sorted.begin() + intervalCount_);
        const double median = static_cast<double>(sorted[intervalCount_ / 2]);
        return std::clamp(kDelayFactor * median, kMinDelayMs, kMaxDelayMs);
    }

    void begin(const ResamplerSample& s) {
        head_ = 0;
        size_ = 0;
        spill_.clear();
        intervalCount_ = 0;
        intervalPos_ = 0;
        prev_ = s;
        lastSentT_ = s.t;
        maxT_ = s.t;
        lastRealT_ = s.t;
        started_ = true;
    }

    void reset() {
        head_ = 0;
        size_ = 0;
        spill_.clear();
        intervalCount_ = 0;
        intervalPos_ = 0;
        lastSentT_ = -std::numeric_limits<double>::infinity();
        maxT_ = -std::numeric_limits<double>::infinity();
        started_ = false;
    }

    void pushOne(const ResamplerSample& s) {
        if (!started_ || !(s.t > maxT_)) return;
        const double interval = s.t - lastRealT_;
        if (interval > 0.0) {
            intervals_[intervalPos_] = static_cast<float>(interval);
            intervalPos_ = (intervalPos_ + 1) % kWindow;
            if (intervalCount_ < kWindow) ++intervalCount_;
        }
        lastRealT_ = s.t;
        maxT_ = s.t;
        if (size_ == capacity_) {
            spill_.push_back(buf_[static_cast<std::size_t>(head_)]);
            head_ = (head_ + 1) % capacity_;
            --size_;
        }
        const int slot = (head_ + size_) % capacity_;
        buf_[static_cast<std::size_t>(slot)] = s;
        ++size_;
    }

    void drain(double frameMs, std::vector<ResamplerSample>& out) {
        if (!started_) return;
        const double tAff = frameMs - delayMs();
        emitSpill(out);
        while (size_ > 0 && buf_[static_cast<std::size_t>(head_)].t <= tAff) {
            emitFrom(buf_[static_cast<std::size_t>(head_)], out);
            head_ = (head_ + 1) % capacity_;
            --size_;
        }
        if (size_ > 0 && tAff > lastSentT_ && tAff > prev_.t) {
            const ResamplerSample& nx = buf_[static_cast<std::size_t>(head_)];
            const float u = static_cast<float>((tAff - prev_.t) / (nx.t - prev_.t));
            ResamplerSample o;
            o.sx = lerp(prev_.sx, nx.sx, u);
            o.sy = lerp(prev_.sy, nx.sy, u);
            o.t = tAff;
            o.pressure = lerpSentinel(prev_.pressure, nx.pressure, u);
            o.touchMajor = lerpSentinel(prev_.touchMajor, nx.touchMajor, u);
            o.tilt = lerp(prev_.tilt, nx.tilt, u);
            o.orientation = lerp(prev_.orientation, nx.orientation, u);
            out.push_back(o);
            // prev_ reste le voisin réel de gauche.
            lastSentT_ = tAff;
        }
    }

    void flush(std::vector<ResamplerSample>& out) {
        if (!started_) return;
        emitSpill(out);
        while (size_ > 0) {
            emitFrom(buf_[static_cast<std::size_t>(head_)], out);
            head_ = (head_ + 1) % capacity_;
            --size_;
        }
    }

    bool holdSample(double frameMs, std::vector<ResamplerSample>& out) {
        if (!started_ || size_ > 0 || !spill_.empty()) return false;
        const double tickT = frameMs - delayMs();
        if (tickT - lastSentT_ < kHoldMinGapMs) return false;
        ResamplerSample o = prev_;
        o.t = tickT;
        out.push_back(o);
        prev_.t = tickT;
        lastSentT_ = tickT;
        if (tickT > maxT_) maxT_ = tickT;
        return true;
    }

private:
    void emitSpill(std::vector<ResamplerSample>& out) {
        for (const ResamplerSample& s : spill_) emitFrom(s, out);
        spill_.clear();
    }

    void emitFrom(const ResamplerSample& s, std::vector<ResamplerSample>& out) {
        if (s.t <= lastSentT_) return;
        out.push_back(s);
        prev_ = s;
        lastSentT_ = s.t;
    }

    static float lerp(float a, float b, float u) { return a + (b - a) * u; }
    static float lerpSentinel(float a, float b, float u) {
        return (a < 0.0f || b < 0.0f) ? (u < 0.5f ? a : b) : lerp(a, b, u);
    }

    int capacity_;
    std::vector<ResamplerSample> buf_;
    int head_ = 0;
    int size_ = 0;
    std::vector<ResamplerSample> spill_;
    ResamplerSample prev_;
    double lastSentT_ = -std::numeric_limits<double>::infinity();
    double maxT_ = -std::numeric_limits<double>::infinity();
    double lastRealT_ = 0.0;
    bool started_ = false;
    std::array<float, kWindow> intervals_{};
    int intervalCount_ = 0;
    int intervalPos_ = 0;
};

} // namespace esquisse::test
