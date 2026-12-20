#pragma once

#include "esquisse_engine.h"

#include <algorithm>
#include <cmath>

namespace esquisse::pencil {

inline es_raw_sample sample(double x, double y, double scale, double seconds, double force,
                            double maxForce, double altitude, double azimuth, bool hasPencil) noexcept {
    constexpr double vertical = 1.5707963267948966;
    const double pressure = hasPencil && maxForce > 0.0 && std::isfinite(force) && std::isfinite(maxForce)
        ? std::clamp(force / maxForce, 0.0, 1.0) : -1.0;
    const double tilt = hasPencil && std::isfinite(altitude) ? std::clamp(vertical - altitude, 0.0, vertical) : 0.0;
    return {static_cast<float>(x * scale), static_cast<float>(y * scale), seconds * 1000.0,
            static_cast<float>(pressure), -1.0f, static_cast<float>(tilt),
            hasPencil && std::isfinite(azimuth) ? static_cast<float>(azimuth) : 0.0f};
}

} // namespace esquisse::pencil
