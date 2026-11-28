#pragma once

#include <cstdint>
#include <vector>

namespace esquisse {

struct StrokePointCmd {
    float x = 0.0f;
    float y = 0.0f;
    float pressure = 1.0f;
};

struct StrokeCmd {
    uint32_t rgba = 0xFF1E1E1Eu;
    float radius = 8.0f;
    float opacity = 1.0f;
    bool erase = false;
    std::vector<StrokePointCmd> points;
};

/**
 * Journal des commandes de tracé (base pour historique non linéaire et timelapse léger).
 */
class CommandLog {
public:
    void beginStroke(uint32_t rgba, float radius, float opacity, bool erase) {
        active_ = StrokeCmd{rgba, radius, opacity, erase, {}};
        hasActive_ = true;
    }

    void appendPoint(float x, float y, float pressure) {
        if (hasActive_) {
            active_.points.push_back({x, y, pressure});
        }
    }

    void commitStroke() {
        if (!hasActive_) {
            return;
        }
        hasActive_ = false;
        if (!active_.points.empty()) {
            if (cursor_ < commands_.size()) {
                commands_.resize(cursor_);
            }
            commands_.push_back(std::move(active_));
            cursor_ = commands_.size();
        }
    }

    void cancelStroke() {
        hasActive_ = false;
        active_.points.clear();
    }

    void stepBack() noexcept {
        if (cursor_ > 0) {
            --cursor_;
        }
    }

    void stepForward() noexcept {
        if (cursor_ < commands_.size()) {
            ++cursor_;
        }
    }

    std::size_t activeCount() const noexcept { return cursor_; }
    const std::vector<StrokeCmd>& commands() const noexcept { return commands_; }

private:
    std::vector<StrokeCmd> commands_;
    std::size_t cursor_ = 0;
    StrokeCmd active_;
    bool hasActive_ = false;
};

} // namespace esquisse
