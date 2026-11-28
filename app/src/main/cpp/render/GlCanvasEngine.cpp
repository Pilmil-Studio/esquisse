#include "render/GlCanvasEngine.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace esquisse {

namespace {

constexpr const char* kVertexShader = R"(
attribute vec2 aPos;
attribute vec2 aUv;
uniform mat4 uMatrix;
varying vec2 vUv;
void main() {
    vUv = aUv;
    gl_Position = uMatrix * vec4(aPos, 0.0, 1.0);
}
)";

constexpr const char* kFragmentShader = R"(
precision mediump float;
varying vec2 vUv;
uniform sampler2D uTex;
uniform vec4 uSolidColor;
uniform float uUseTexture;
void main() {
    if (uUseTexture > 0.5) {
        gl_FragColor = texture2D(uTex, vUv) * uSolidColor;
    } else {
        gl_FragColor = uSolidColor;
    }
}
)";

void buildMvpMatrix(
    float* out,
    int viewW,
    int viewH,
    int canvasW,
    int canvasH,
    float panX,
    float panY,
    float zoom,
    float rotRad
) {
    const float cx = static_cast<float>(canvasW) * 0.5f;
    const float cy = static_cast<float>(canvasH) * 0.5f;
    const float vx = static_cast<float>(viewW) * 0.5f + panX;
    const float vy = static_cast<float>(viewH) * 0.5f + panY;

    const float c = std::cos(rotRad) * zoom;
    const float s = std::sin(rotRad) * zoom;
    const float sx = 2.0f / static_cast<float>(std::max(1, viewW));
    const float sy = -2.0f / static_cast<float>(std::max(1, viewH));

    const float tx = vx - c * cx + s * cy;
    const float ty = vy - s * cx - c * cy;

    out[0] = c * sx;   out[4] = -s * sx;  out[8]  = 0.0f; out[12] = tx * sx - 1.0f;
    out[1] = s * sy;   out[5] = c * sy;   out[9]  = 0.0f; out[13] = ty * sy + 1.0f;
    out[2] = 0.0f;     out[6] = 0.0f;     out[10] = 1.0f; out[14] = 0.0f;
    out[3] = 0.0f;     out[7] = 0.0f;     out[11] = 0.0f; out[15] = 1.0f;
}

float catmullRom(float p0, float p1, float p2, float p3, float t) noexcept {
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * ((2.0f * p1) +
                   (-p0 + p2) * t +
                   (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                   (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
}

} // namespace

GlCanvasEngine::GlCanvasEngine(int canvasWidth, int canvasHeight)
    : tileStore_(canvasWidth, canvasHeight), filter_(1.2f, 0.015f) {}

GlCanvasEngine::~GlCanvasEngine() {
    releaseGlResources();
}

GLuint GlCanvasEngine::compileShader(GLenum type, const char* src) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    return shader;
}

GLuint GlCanvasEngine::createProgram(const char* vertSrc, const char* fragSrc) {
    GLuint vs = compileShader(GL_VERTEX_SHADER, vertSrc);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, fragSrc);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

void GlCanvasEngine::releaseGlResources() {
    for (auto& [_, tex] : tileTextures_) {
        if (tex != 0) {
            glDeleteTextures(1, &tex);
        }
    }
    tileTextures_.clear();
    if (paperTexture_ != 0) {
        glDeleteTextures(1, &paperTexture_);
        paperTexture_ = 0;
    }
    if (program_ != 0) {
        glDeleteProgram(program_);
        program_ = 0;
    }
}

void GlCanvasEngine::onSurfaceCreated() {
    releaseGlResources();
    program_ = createProgram(kVertexShader, kFragmentShader);
    aPosLoc_ = glGetAttribLocation(program_, "aPos");
    aUvLoc_ = glGetAttribLocation(program_, "aUv");
    uMatrixLoc_ = glGetUniformLocation(program_, "uMatrix");
    uTexLoc_ = glGetUniformLocation(program_, "uTex");
    uSolidColorLoc_ = glGetUniformLocation(program_, "uSolidColor");
    uUseTextureLoc_ = glGetUniformLocation(program_, "uUseTexture");

    // Texture de papier chaude (#F7F4EE) avec grain très doux (~3 %)
    const auto& grain = tileStore_.paperGrain();
    std::vector<uint8_t> paperRgba(static_cast<std::size_t>(kTileSize * kTileSize * 4));
    for (std::size_t i = 0; i < grain.size(); ++i) {
        const float g = (static_cast<float>(grain[i]) / 255.0f - 0.5f) * 8.0f;
        paperRgba[i * 4 + 0] = static_cast<uint8_t>(std::clamp(247.0f + g, 0.0f, 255.0f));
        paperRgba[i * 4 + 1] = static_cast<uint8_t>(std::clamp(244.0f + g, 0.0f, 255.0f));
        paperRgba[i * 4 + 2] = static_cast<uint8_t>(std::clamp(238.0f + g, 0.0f, 255.0f));
        paperRgba[i * 4 + 3] = 255;
    }
    glGenTextures(1, &paperTexture_);
    glBindTexture(GL_TEXTURE_2D, paperTexture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, kTileSize, kTileSize, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, paperRgba.data());

    for (const auto& [coord, _] : tileStore_.tiles()) {
        tileTextures_[coord] = 0;
    }
}

void GlCanvasEngine::onSurfaceChanged(int width, int height) {
    viewWidth_ = std::max(1, width);
    viewHeight_ = std::max(1, height);
    glViewport(0, 0, viewWidth_, viewHeight_);

    if (panX_ == 0.0f && panY_ == 0.0f && zoom_ == 1.0f) {
        const float zx = static_cast<float>(viewWidth_) * 0.92f / static_cast<float>(tileStore_.width());
        const float zy = static_cast<float>(viewHeight_) * 0.92f / static_cast<float>(tileStore_.height());
        zoom_ = std::min(zx, zy);
    }
}

void GlCanvasEngine::syncDirtyTileTextures() {
    const auto dirty = tileStore_.consumeDirtyTiles();
    const auto& allTiles = tileStore_.tiles();

    for (const auto& coord : dirty) {
        auto itData = allTiles.find(coord);
        auto itTex = tileTextures_.find(coord);

        if (itData == allTiles.end()) {
            if (itTex != tileTextures_.end()) {
                if (itTex->second != 0) {
                    glDeleteTextures(1, &itTex->second);
                }
                tileTextures_.erase(itTex);
            }
            continue;
        }

        GLuint tex = (itTex != tileTextures_.end()) ? itTex->second : 0;
        if (tex == 0) {
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, kTileSize, kTileSize, 0,
                         GL_RGBA, GL_UNSIGNED_BYTE, itData->second.data());
            tileTextures_[coord] = tex;
        } else {
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTileSize, kTileSize,
                            GL_RGBA, GL_UNSIGNED_BYTE, itData->second.data());
        }
    }

    for (auto& [coord, tex] : tileTextures_) {
        if (tex == 0) {
            auto itData = allTiles.find(coord);
            if (itData != allTiles.end()) {
                glGenTextures(1, &tex);
                glBindTexture(GL_TEXTURE_2D, tex);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, kTileSize, kTileSize, 0,
                             GL_RGBA, GL_UNSIGNED_BYTE, itData->second.data());
            }
        }
    }
}

void GlCanvasEngine::onDrawFrame() {
    syncDirtyTileTextures();

    glClearColor(0.15f, 0.15f, 0.16f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (program_ == 0) {
        return;
    }

    glUseProgram(program_);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

    float mvp[16];
    buildMvpMatrix(mvp, viewWidth_, viewHeight_,
                   tileStore_.width(), tileStore_.height(),
                   panX_, panY_, zoom_, rotationRad_);
    glUniformMatrix4fv(uMatrixLoc_, 1, GL_FALSE, mvp);

    glEnableVertexAttribArray(static_cast<GLuint>(aPosLoc_));
    glEnableVertexAttribArray(static_cast<GLuint>(aUvLoc_));

    glActiveTexture(GL_TEXTURE0);
    glUniform1i(uTexLoc_, 0);
    glUniform4f(uSolidColorLoc_, 1.0f, 1.0f, 1.0f, 1.0f);

    // 1. Feuille papier texturée
    const float w = static_cast<float>(tileStore_.width());
    const float h = static_cast<float>(tileStore_.height());
    const float uvW = w / static_cast<float>(kTileSize);
    const float uvH = h / static_cast<float>(kTileSize);
    const float paperVerts[] = {
        0.0f, 0.0f, 0.0f, 0.0f,
        w,    0.0f, uvW,  0.0f,
        0.0f, h,    0.0f, uvH,
        w,    h,    uvW,  uvH,
    };
    glUniform1f(uUseTextureLoc_, paperTexture_ != 0 ? 1.0f : 0.0f);
    if (paperTexture_ != 0) {
        glBindTexture(GL_TEXTURE_2D, paperTexture_);
    } else {
        glUniform4f(uSolidColorLoc_, 0.969f, 0.957f, 0.933f, 1.0f);
    }
    glVertexAttribPointer(static_cast<GLuint>(aPosLoc_), 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), paperVerts);
    glVertexAttribPointer(static_cast<GLuint>(aUvLoc_), 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), paperVerts + 2);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    // 2. Tuiles actives
    glUniform1f(uUseTextureLoc_, 1.0f);
    glUniform4f(uSolidColorLoc_, 1.0f, 1.0f, 1.0f, 1.0f);

    for (const auto& [coord, tex] : tileTextures_) {
        if (tex == 0) {
            continue;
        }
        const float x0 = static_cast<float>(coord.tx * kTileSize);
        const float y0 = static_cast<float>(coord.ty * kTileSize);
        const float x1 = x0 + static_cast<float>(kTileSize);
        const float y1 = y0 + static_cast<float>(kTileSize);
        const float quad[] = {
            x0, y0, 0.0f, 0.0f,
            x1, y0, 1.0f, 0.0f,
            x0, y1, 0.0f, 1.0f,
            x1, y1, 1.0f, 1.0f,
        };
        glBindTexture(GL_TEXTURE_2D, tex);
        glVertexAttribPointer(static_cast<GLuint>(aPosLoc_), 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), quad);
        glVertexAttribPointer(static_cast<GLuint>(aUvLoc_), 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), quad + 2);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    glDisableVertexAttribArray(static_cast<GLuint>(aPosLoc_));
    glDisableVertexAttribArray(static_cast<GLuint>(aUvLoc_));
}

void GlCanvasEngine::setCamera(float panX, float panY, float zoom, float rotationRad) {
    panX_ = panX;
    panY_ = panY;
    zoom_ = std::clamp(zoom, 0.15f, 12.0f);
    rotationRad_ = rotationRad;
}

void GlCanvasEngine::screenToCanvas(float sx, float sy, float& cx, float& cy) const noexcept {
    const float dx = sx - (static_cast<float>(viewWidth_) * 0.5f + panX_);
    const float dy = sy - (static_cast<float>(viewHeight_) * 0.5f + panY_);
    const float invZoom = 1.0f / std::max(0.01f, zoom_);
    const float c = std::cos(-rotationRad_);
    const float s = std::sin(-rotationRad_);
    cx = (c * dx - s * dy) * invZoom + static_cast<float>(tileStore_.width()) * 0.5f;
    cy = (s * dx + c * dy) * invZoom + static_cast<float>(tileStore_.height()) * 0.5f;
}

float GlCanvasEngine::computeEffectivePressure(
    float cx, float cy, double timestampMs, float hwPressure
) {
    // Si un vrai stylet matériel fournit une pression, l'utiliser directement
    if (hwPressure >= 0.0f) {
        return std::clamp(hwPressure, 0.08f, 1.0f);
    }

    if (strokePts_.empty()) {
        smoothedSpeed_ = 0.35f;
        dwellAccumulator_ = 0.0f;
        lastTimeMs_ = timestampMs;
        return 0.78f;
    }

    const auto& prev = strokePts_.back();
    const float dx = cx - prev.x;
    const float dy = cy - prev.y;
    const float dist = std::sqrt(dx * dx + dy * dy);
    const double dtMs = std::max(1.5, timestampMs - lastTimeMs_);
    lastTimeMs_ = timestampMs;

    const float instantSpeed = dist / static_cast<float>(dtMs);
    const float speedAlpha = (instantSpeed > smoothedSpeed_) ? 0.35f : 0.18f;
    smoothedSpeed_ += speedAlpha * (instantSpeed - smoothedSpeed_);

    // Temps de pause / insistance : ralentir dépose plus de matière
    if (smoothedSpeed_ < 0.20f) {
        dwellAccumulator_ = std::min(1.0f, dwellAccumulator_ + static_cast<float>(dtMs) * 0.0020f);
    } else {
        dwellAccumulator_ = std::max(0.0f, dwellAccumulator_ - static_cast<float>(dtMs) * 0.0040f);
    }

    // Plage calibrée pour affiner dès les vitesses moyennes/modérées (~0.08 -> ~2.2 px/ms)
    const float speedNorm = std::clamp((smoothedSpeed_ - 0.08f) / (2.2f * profile_.speedSensitivity), 0.0f, 1.0f);
    const float curvedSpeed = std::pow(speedNorm, 0.75f);
    const float base = 1.0f - curvedSpeed * 0.92f + dwellAccumulator_ * profile_.dwellBoost;
    return std::clamp(base, 0.05f, 1.0f);
}

void GlCanvasEngine::enqueueDab(
    float x, float y, float radius, float opacity, float segLen, double timestampMs
) {
    pendingDabs_.push_back({x, y, radius, opacity, segLen, timestampMs});
    pendingLengthPx_ += segLen;
    flushOldDabs();
}

void GlCanvasEngine::flushOldDabs() {
    const float keepLen = std::max(6.0f, profile_.taperLengthPx);
    std::size_t flushCount = 0;
    while (flushCount < pendingDabs_.size() && pendingLengthPx_ > keepLen) {
        const auto& d = pendingDabs_[flushCount];
        tileStore_.stampDab(d.x, d.y, d.radius, strokeRgba_, d.opacity,
                            profile_.hardness, profile_.grainStrength, profile_.erase);
        pendingLengthPx_ -= d.segLen;
        ++flushCount;
    }
    if (flushCount > 0) {
        pendingDabs_.erase(pendingDabs_.begin(), pendingDabs_.begin() + static_cast<std::ptrdiff_t>(flushCount));
    }
}

void GlCanvasEngine::flushTaperedEndDabs() {
    if (pendingDabs_.empty()) {
        return;
    }
    // Ignorer la décélération des ~40 dernières ms : référence prise avant cette fenêtre
    const double cutoffMs = lastTimeMs_ - 40.0;
    float refRadius = pendingDabs_.front().radius;
    float refOpacity = pendingDabs_.front().opacity;
    for (const auto& d : pendingDabs_) {
        if (d.timestampMs <= cutoffMs) {
            refRadius = d.radius;
            refOpacity = d.opacity;
        }
    }

    float totalLen = 0.0f;
    for (const auto& d : pendingDabs_) {
        totalLen += d.segLen;
    }
    totalLen = std::max(1.0f, totalLen);

    float acc = 0.0f;
    for (std::size_t i = 0; i < pendingDabs_.size(); ++i) {
        const auto& d = pendingDabs_[i];
        acc += d.segLen;
        const float t = (pendingDabs_.size() == 1)
            ? 0.5f
            : std::clamp(acc / totalLen, 0.0f, 1.0f);

        // Effilement en arrière sur les derniers L pixels réels (sans dépasser le point de levée)
        const float taper = 1.0f - (t * t);
        const float baseR = std::min(d.radius, refRadius);
        const float baseO = std::min(d.opacity, refOpacity);
        const float minEndR = std::max(0.75f, strokeRadius_ * profile_.minRadiusFactor * 0.45f);
        const float r = minEndR + (baseR - minEndR) * taper;
        const float o = std::clamp(baseO * (0.20f + 0.80f * taper), 0.03f, 1.0f);

        tileStore_.stampDab(d.x, d.y, r, strokeRgba_, o,
                            profile_.hardness, profile_.grainStrength, profile_.erase);
    }
    pendingDabs_.clear();
    pendingLengthPx_ = 0.0f;
}

void GlCanvasEngine::stampWithArcSpacing(
    float x0, float y0, float r0, float o0,
    float x1, float y1, float r1, float o1,
    double timestampMs
) {
    const float dx = x1 - x0;
    const float dy = y1 - y0;
    const float segLen = std::sqrt(dx * dx + dy * dy);
    if (segLen < 0.05f) {
        return;
    }

    const float avgRadius = 0.5f * (r0 + r1);
    const float step = std::max(1.2f, avgRadius * profile_.spacingRatio);
    float traveled = step - distSinceLastDab_;

    while (traveled <= segLen) {
        const float t = traveled / segLen;
        const float x = x0 + dx * t;
        const float y = y0 + dy * t;
        const float r = r0 + (r1 - r0) * t;
        const float o = o0 + (o1 - o0) * t;
        const float dabDist = hasLastPending_ ? std::hypot(x - lastPendingX_, y - lastPendingY_) : 0.0f;
        lastPendingX_ = x;
        lastPendingY_ = y;
        hasLastPending_ = true;
        enqueueDab(x, y, r, o, dabDist, timestampMs);
        traveled += step;
    }
    distSinceLastDab_ = segLen - (traveled - step);
}

void GlCanvasEngine::evaluateCatmullRomSegment(
    const CanvasPoint& p0, const CanvasPoint& p1,
    const CanvasPoint& p2, const CanvasPoint& p3,
    double timestampMs
) {
    const float chord = std::hypot(p2.x - p1.x, p2.y - p1.y);
    const int subSteps = std::clamp(static_cast<int>(std::ceil(chord / 4.0f)), 2, 18);

    float prevX = p1.x;
    float prevY = p1.y;
    float prevP = p1.pressure;

    auto mapRadius = [this](float p, float len) -> float {
        const float attack = (profile_.taperLengthPx > 0.0f)
            ? std::clamp(len / profile_.taperLengthPx, 0.25f, 1.0f)
            : 1.0f;
        const float factor = profile_.minRadiusFactor +
                             (profile_.maxRadiusFactor - profile_.minRadiusFactor) * p;
        return std::max(1.0f, strokeRadius_ * factor * attack);
    };
    auto mapOpacity = [this](float p) -> float {
        const float factor = profile_.minOpacityFactor +
                             (profile_.maxOpacityFactor - profile_.minOpacityFactor) * p;
        return std::clamp(strokeOpacity_ * factor, 0.04f, 1.0f);
    };

    float prevR = mapRadius(prevP, strokeLengthPx_);
    float prevO = mapOpacity(prevP);

    for (int i = 1; i <= subSteps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(subSteps);
        const float x = catmullRom(p0.x, p1.x, p2.x, p3.x, t);
        const float y = catmullRom(p0.y, p1.y, p2.y, p3.y, t);
        const float p = std::clamp(p1.pressure + (p2.pressure - p1.pressure) * t, 0.08f, 1.0f);

        strokeLengthPx_ += std::hypot(x - prevX, y - prevY);
        const float r = mapRadius(p, strokeLengthPx_);
        const float o = mapOpacity(p);

        stampWithArcSpacing(prevX, prevY, prevR, prevO, x, y, r, o, timestampMs);

        prevX = x;
        prevY = y;
        prevR = r;
        prevO = o;
    }
}

void GlCanvasEngine::beginStroke(
    float screenX, float screenY, double timestampMs,
    float hwPressure, uint32_t rgba, float radius, float opacity, int brushType
) {
    filter_.reset();
    const auto [fx, fy] = filter_.filter(screenX, screenY, timestampMs);
    float cx = 0.0f;
    float cy = 0.0f;
    screenToCanvas(fx, fy, cx, cy);

    profile_ = profileForType(static_cast<BrushType>(brushType));
    strokeRgba_ = rgba;
    strokeRadius_ = radius;
    strokeOpacity_ = opacity;
    activeStroke_ = true;
    strokeLengthPx_ = 0.0f;
    distSinceLastDab_ = 0.0f;
    pendingLengthPx_ = 0.0f;
    pendingDabs_.clear();
    lastPendingX_ = cx;
    lastPendingY_ = cy;
    hasLastPending_ = true;
    strokePts_.clear();

    const float effP = computeEffectivePressure(cx, cy, timestampMs, hwPressure);
    strokePts_.push_back({cx, cy, effP});

    tileStore_.beginStroke();
    commandLog_.beginStroke(rgba, radius, opacity, profile_.erase);
    commandLog_.appendPoint(cx, cy, effP);

    const float initR = std::max(1.0f, strokeRadius_ * (profile_.minRadiusFactor +
        (profile_.maxRadiusFactor - profile_.minRadiusFactor) * effP) * 0.35f);
    const float initO = std::clamp(strokeOpacity_ * (profile_.minOpacityFactor +
        (profile_.maxOpacityFactor - profile_.minOpacityFactor) * effP), 0.05f, 1.0f);
    enqueueDab(cx, cy, initR, initO, 0.0f, timestampMs);
}

void GlCanvasEngine::moveStroke(
    float screenX, float screenY, double timestampMs, float hwPressure
) {
    if (!activeStroke_) {
        return;
    }
    const auto [fx, fy] = filter_.filter(screenX, screenY, timestampMs);
    float cx = 0.0f;
    float cy = 0.0f;
    screenToCanvas(fx, fy, cx, cy);

    if (!strokePts_.empty() && std::hypot(cx - strokePts_.back().x, cy - strokePts_.back().y) < 0.6f) {
        return;
    }

    const float effP = computeEffectivePressure(cx, cy, timestampMs, hwPressure);
    strokePts_.push_back({cx, cy, effP});
    commandLog_.appendPoint(cx, cy, effP);

    const std::size_t n = strokePts_.size();
    if (n >= 3) {
        evaluateCatmullRomSegment(strokePts_[n - 3], strokePts_[n - 2],
                                  strokePts_[n - 1], strokePts_[n - 1], timestampMs);
    } else if (n == 2) {
        evaluateCatmullRomSegment(strokePts_[0], strokePts_[0], strokePts_[1], strokePts_[1], timestampMs);
    }
}

void GlCanvasEngine::endStroke() {
    if (!activeStroke_) {
        return;
    }
    flushTaperedEndDabs();

    activeStroke_ = false;
    hasLastPending_ = false;
    strokePts_.clear();
    tileStore_.commitStroke();
    commandLog_.commitStroke();
}

void GlCanvasEngine::cancelStroke() {
    if (!activeStroke_) {
        return;
    }
    activeStroke_ = false;
    hasLastPending_ = false;
    pendingDabs_.clear();
    pendingLengthPx_ = 0.0f;
    strokePts_.clear();
    tileStore_.cancelStroke();
    commandLog_.cancelStroke();
}

bool GlCanvasEngine::undo() {
    if (tileStore_.undo()) {
        commandLog_.stepBack();
        return true;
    }
    return false;
}

bool GlCanvasEngine::redo() {
    if (tileStore_.redo()) {
        commandLog_.stepForward();
        return true;
    }
    return false;
}

} // namespace esquisse
