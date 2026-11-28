#pragma once

#include "engine/BrushProfile.hpp"
#include "engine/CommandLog.hpp"
#include "engine/OneEuroFilter.hpp"
#include "engine/TileStore.hpp"

#include <GLES2/gl2.h>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace esquisse {

struct CanvasPoint {
    float x = 0.0f;
    float y = 0.0f;
    float pressure = 1.0f;
};

struct PendingDab {
    float x = 0.0f;
    float y = 0.0f;
    float radius = 1.0f;
    float opacity = 1.0f;
    float segLen = 0.0f;
    double timestampMs = 0.0;
};

/**
 * Moteur de rendu OpenGL ES 2.0 par tuiles 256x256 avec spline Catmull-Rom,
 * dynamique vitesse/temps de pause, effilement (taper) et grain papier.
 */
class GlCanvasEngine {
public:
    GlCanvasEngine(int canvasWidth = 1920, int canvasHeight = 1200);
    ~GlCanvasEngine();

    void onSurfaceCreated();
    void onSurfaceChanged(int width, int height);
    void onDrawFrame();

    void setCamera(float panX, float panY, float zoom, float rotationRad);
    void beginStroke(float screenX, float screenY, double timestampMs,
                     float hwPressure, uint32_t rgba, float radius, float opacity, int brushType);
    void moveStroke(float screenX, float screenY, double timestampMs, float hwPressure);
    void endStroke();
    void cancelStroke();

    bool undo();
    bool redo();
    bool canUndo() const noexcept { return tileStore_.canUndo(); }
    bool canRedo() const noexcept { return tileStore_.canRedo(); }

private:
    void screenToCanvas(float sx, float sy, float& cx, float& cy) const noexcept;
    void evaluateCatmullRomSegment(const CanvasPoint& p0, const CanvasPoint& p1,
                                   const CanvasPoint& p2, const CanvasPoint& p3,
                                   double timestampMs);
    void stampWithArcSpacing(float x0, float y0, float r0, float o0,
                             float x1, float y1, float r1, float o1,
                             double timestampMs);
    void enqueueDab(float x, float y, float radius, float opacity, float segLen, double timestampMs);
    void flushOldDabs();
    void flushTaperedEndDabs();
    float computeEffectivePressure(float cx, float cy, double timestampMs, float hwPressure);
    void syncDirtyTileTextures();
    void releaseGlResources();
    static GLuint compileShader(GLenum type, const char* src);
    static GLuint createProgram(const char* vertSrc, const char* fragSrc);

    TileStore tileStore_;
    CommandLog commandLog_;
    OneEuroFilter filter_;

    int viewWidth_ = 1;
    int viewHeight_ = 1;

    float panX_ = 0.0f;
    float panY_ = 0.0f;
    float zoom_ = 1.0f;
    float rotationRad_ = 0.0f;

    // État du tracé actif
    bool activeStroke_ = false;
    BrushProfile profile_;
    uint32_t strokeRgba_ = 0xFF1E1E1Eu;
    float strokeRadius_ = 8.0f;
    float strokeOpacity_ = 1.0f;

    double lastTimeMs_ = 0.0;
    float smoothedSpeed_ = 0.0f;
    float dwellAccumulator_ = 0.0f;
    float strokeLengthPx_ = 0.0f;
    float distSinceLastDab_ = 0.0f;
    float pendingLengthPx_ = 0.0f;
    float lastPendingX_ = 0.0f;
    float lastPendingY_ = 0.0f;
    bool hasLastPending_ = false;
    std::vector<CanvasPoint> strokePts_;
    std::vector<PendingDab> pendingDabs_;

    // Ressources OpenGL ES
    GLuint program_ = 0;
    GLint aPosLoc_ = -1;
    GLint aUvLoc_ = -1;
    GLint uMatrixLoc_ = -1;
    GLint uTexLoc_ = -1;
    GLint uSolidColorLoc_ = -1;
    GLint uUseTextureLoc_ = -1;
    GLuint paperTexture_ = 0;

    std::unordered_map<TileCoord, GLuint, TileCoordHash> tileTextures_;
};

} // namespace esquisse
