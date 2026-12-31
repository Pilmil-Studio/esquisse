#include "GlesRenderBackend.hpp"

#include <GLES3/gl3.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <memory>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "GlesShaders.hpp"
#include "core/Mosaic.hpp"
#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {

constexpr int kTileSize = static_cast<int>(kTileWidth);
constexpr int kCommitChunk = 1024;
constexpr int kDirectChunkSize = kTileSize - 2; // marge de 1 px pour l'interpolation bilinéaire
constexpr int kPboRingSize = 8;   // taille par défaut ; le profil d'appareil la règle avant init()
constexpr int kPboRingMin = 4;
constexpr int kPboRingMax = 32;
constexpr std::size_t kInitialInstanceCapacity = 4096;
// Pointes image gardées en texture (64 Kio au plus chacune) ; au-delà, la moins récemment utilisée cède sa place et sera
// renvoyée depuis la RAM au besoin.
constexpr int kMaxTipTextures = 8;

static_assert(offsetof(Dab, x) == 0, "Dab::x doit être à l'offset 0");
static_assert(offsetof(Dab, y) == sizeof(float), "Dab::y doit suivre Dab::x");
static_assert(offsetof(Dab, radius) == 2 * sizeof(float), "Dab::radius doit suivre Dab::y");
static_assert(offsetof(Dab, flow) == 3 * sizeof(float), "Dab::flow doit suivre Dab::radius");
static_assert(offsetof(Dab, angle) == 4 * sizeof(float), "Dab::angle doit suivre Dab::flow");
static_assert(offsetof(Dab, aspect) == 5 * sizeof(float), "Dab::aspect doit suivre Dab::angle");
static_assert(offsetof(Dab, colourJitter) == 6 * sizeof(float) + 1, "Dab::colourJitter doit suivre Dab::tipShape");
static_assert(sizeof(Dab) == 28, "Dab ne doit pas grandir (Metal exige 28 octets)");

#ifndef NDEBUG
inline void checkGlError(const char* where) noexcept {
    const GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        std::fprintf(stderr, "[Esquisse GLES] Erreur GL 0x%04X dans %s\n",
                     static_cast<unsigned>(err), where);
    }
}
#else
inline void checkGlError(const char*) noexcept {}
#endif

// Sauvegarde et restaure le FBO et le viewport de l'appelant autour des passes internes.
struct ScopedFboViewport {
    GLint prevFbo = 0;
    GLint prevViewport[4] = {0, 0, 0, 0};

    ScopedFboViewport() noexcept {
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
        glGetIntegerv(GL_VIEWPORT, prevViewport);
    }
    ~ScopedFboViewport() noexcept {
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
        glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
    }
    ScopedFboViewport(const ScopedFboViewport&) = delete;
    ScopedFboViewport& operator=(const ScopedFboViewport&) = delete;
};

void unpackColorRgb(std::uint32_t rgba, float out[3]) noexcept {
    out[0] = static_cast<float>((rgba >> 16) & 0xFFu) / 255.0f;
    out[1] = static_cast<float>((rgba >> 8) & 0xFFu) / 255.0f;
    out[2] = static_cast<float>(rgba & 0xFFu) / 255.0f;
}

void unpackColorArgb(std::uint32_t argb, float out[4]) noexcept {
    out[3] = static_cast<float>((argb >> 24) & 0xFFu) / 255.0f;
    out[0] = static_cast<float>((argb >> 16) & 0xFFu) / 255.0f;
    out[1] = static_cast<float>((argb >> 8) & 0xFFu) / 255.0f;
    out[2] = static_cast<float>(argb & 0xFFu) / 255.0f;
}

bool invertMat3f(const float m[9], float inv[9]) noexcept {
    const double c00 = static_cast<double>(m[4]) * m[8] - static_cast<double>(m[5]) * m[7];
    const double c01 = static_cast<double>(m[5]) * m[6] - static_cast<double>(m[3]) * m[8];
    const double c02 = static_cast<double>(m[3]) * m[7] - static_cast<double>(m[4]) * m[6];
    const double det = static_cast<double>(m[0]) * c00 + static_cast<double>(m[1]) * c01 +
                       static_cast<double>(m[2]) * c02;
    if (std::abs(det) < 1e-12) {
        return false;
    }
    const double invDet = 1.0 / det;
    inv[0] = static_cast<float>(c00 * invDet);
    inv[1] = static_cast<float>((static_cast<double>(m[2]) * m[7] - static_cast<double>(m[1]) * m[8]) * invDet);
    inv[2] = static_cast<float>((static_cast<double>(m[1]) * m[5] - static_cast<double>(m[2]) * m[4]) * invDet);
    inv[3] = static_cast<float>(c01 * invDet);
    inv[4] = static_cast<float>((static_cast<double>(m[0]) * m[8] - static_cast<double>(m[2]) * m[6]) * invDet);
    inv[5] = static_cast<float>((static_cast<double>(m[2]) * m[3] - static_cast<double>(m[0]) * m[5]) * invDet);
    inv[6] = static_cast<float>(c02 * invDet);
    inv[7] = static_cast<float>((static_cast<double>(m[1]) * m[6] - static_cast<double>(m[0]) * m[7]) * invDet);
    inv[8] = static_cast<float>((static_cast<double>(m[0]) * m[4] - static_cast<double>(m[1]) * m[3]) * invDet);
    return true;
}

void toColMajorMat3(const float* rowMajor, float colMajor[9]) noexcept {
    if (rowMajor == nullptr) {
        colMajor[0] = 1.0f; colMajor[1] = 0.0f; colMajor[2] = 0.0f;
        colMajor[3] = 0.0f; colMajor[4] = 1.0f; colMajor[5] = 0.0f;
        colMajor[6] = 0.0f; colMajor[7] = 0.0f; colMajor[8] = 1.0f;
        return;
    }
    colMajor[0] = rowMajor[0]; colMajor[1] = rowMajor[3]; colMajor[2] = rowMajor[6];
    colMajor[3] = rowMajor[1]; colMajor[4] = rowMajor[4]; colMajor[5] = rowMajor[7];
    colMajor[6] = rowMajor[2]; colMajor[7] = rowMajor[5]; colMajor[8] = rowMajor[8];
}

void transformPoint2D(const float m[9], float x, float y, float& ox, float& oy) noexcept {
    const float w = m[6] * x + m[7] * y + m[8];
    if (std::abs(w) < 1e-6f) {
        ox = 0.0f;
        oy = 0.0f;
        return;
    }
    ox = (m[0] * x + m[1] * y + m[2]) / w;
    oy = (m[3] * x + m[4] * y + m[5]) / w;
}

// Rectangle à l'écran (origine en haut à gauche), borné au viewport.
struct ScreenBox {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool empty() const noexcept { return x0 >= x1 || y0 >= y1; }
    bool intersects(const ScreenBox& o) const noexcept { return x0 < o.x1 && o.x0 < x1 && y0 < o.y1 && o.y0 < y1; }
};

// Boîte d'écran d'un rectangle de toile, avec 2 px de marge : évite une frange GL_LINEAR au bord d'une zone effacée
// (clearWet).
ScreenBox screenBox(const float view[9], float left, float top, float right, float bottom, int width,
                    int height) noexcept {
    const float xs[2] = {left, right};
    const float ys[2] = {top, bottom};
    float minX = 0.0f, maxX = 0.0f, minY = 0.0f, maxY = 0.0f;
    for (int iy = 0; iy < 2; ++iy) {
        for (int ix = 0; ix < 2; ++ix) {
            float px = 0.0f, py = 0.0f;
            transformPoint2D(view, xs[ix], ys[iy], px, py);
            if (ix == 0 && iy == 0) {
                minX = maxX = px;
                minY = maxY = py;
            } else {
                minX = std::min(minX, px);
                maxX = std::max(maxX, px);
                minY = std::min(minY, py);
                maxY = std::max(maxY, py);
            }
        }
    }
    return {std::max(0, static_cast<int>(std::floor(minX)) - 2), std::max(0, static_cast<int>(std::floor(minY)) - 2),
            std::min(width, static_cast<int>(std::ceil(maxX)) + 2),
            std::min(height, static_cast<int>(std::ceil(maxY)) + 2)};
}

float computeViewZoom(const float* view, int canvasW, int canvasH) noexcept {
    if (view == nullptr) {
        return 1.0f;
    }
    const float cx = static_cast<float>(canvasW) * 0.5f;
    const float cy = static_cast<float>(canvasH) * 0.5f;
    float p0x = 0.0f, p0y = 0.0f;
    float pxx = 0.0f, pxy = 0.0f;
    float pyx = 0.0f, pyy = 0.0f;
    transformPoint2D(view, cx, cy, p0x, p0y);
    transformPoint2D(view, cx + 1.0f, cy, pxx, pxy);
    transformPoint2D(view, cx, cy + 1.0f, pyx, pyy);
    const float sx = std::hypot(pxx - p0x, pxy - p0y);
    const float sy = std::hypot(pyx - p0x, pyy - p0y);
    return std::min(sx, sy);
}

// source : morceaux terminés par nullptr. defines (facultatif) est inséré juste après la ligne #version.
GLuint compileShader(GLenum type, const char* const* source, const char* defines) noexcept {
    const GLuint shader = glCreateShader(type);
    if (shader == 0) {
        return 0;
    }
    std::vector<const char*> parts;
    std::vector<GLint> lengths;   // négatif : chaîne terminée par un zéro
    const char* body = std::strchr(source[0], '\n') + 1;
    parts.push_back(source[0]);
    lengths.push_back(static_cast<GLint>(body - source[0]));
    parts.push_back(defines != nullptr ? defines : "");
    lengths.push_back(-1);
    parts.push_back(body);
    lengths.push_back(-1);
    for (const char* const* chunk = source + 1; *chunk != nullptr; ++chunk) {
        parts.push_back(*chunk);
        lengths.push_back(-1);
    }
    glShaderSource(shader, static_cast<GLsizei>(parts.size()), parts.data(), lengths.data());
    glCompileShader(shader);
    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE) {
#ifndef NDEBUG
        GLint logLen = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLen);
        if (logLen > 1) {
            std::vector<char> log(static_cast<std::size_t>(logLen));
            glGetShaderInfoLog(shader, logLen, nullptr, log.data());
            std::fprintf(stderr, "[Esquisse GLES] Erreur compilation shader : %s\n", log.data());
        }
#endif
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint linkProgram(const char* const* vertSrc, const char* const* fragSrc, const char* defines = nullptr) noexcept {
    const GLuint vs = compileShader(GL_VERTEX_SHADER, vertSrc, defines);
    if (vs == 0) {
        return 0;
    }
    const GLuint fs = compileShader(GL_FRAGMENT_SHADER, fragSrc, defines);
    if (fs == 0) {
        glDeleteShader(vs);
        return 0;
    }
    const GLuint prog = glCreateProgram();
    if (prog == 0) {
        glDeleteShader(vs);
        glDeleteShader(fs);
        return 0;
    }
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDetachShader(prog, vs);
    glDetachShader(prog, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = GL_FALSE;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
#ifndef NDEBUG
        GLint logLen = 0;
        glGetProgramiv(prog, GL_INFO_LOG_LENGTH, &logLen);
        if (logLen > 1) {
            std::vector<char> log(static_cast<std::size_t>(logLen));
            glGetProgramInfoLog(prog, logLen, nullptr, log.data());
            std::fprintf(stderr, "[Esquisse GLES] Erreur édition liens programme : %s\n", log.data());
        }
#endif
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}

void unpackTileRows(const std::uint8_t* src, int copyW, int copyH, int localX, int localY,
                    std::uint8_t* dst) noexcept {
    if (copyW <= 0 || copyH <= 0) {
        std::memset(dst, 0, kTileBytes);
        return;
    }
    if (copyW == kTileSize && copyH == kTileSize && localX == 0 && localY == 0) {
        std::memcpy(dst, src, kTileBytes);
        return;
    }
    std::memset(dst, 0, kTileBytes);
    const std::size_t rowBytes = static_cast<std::size_t>(copyW) * kTileChannels;
    for (int row = 0; row < copyH; ++row) {
        const std::size_t srcOffset = static_cast<std::size_t>(row) * rowBytes;
        const std::size_t dstOffset =
            (static_cast<std::size_t>(localY + row) * kTileWidth + static_cast<std::size_t>(localX)) *
            kTileChannels;
        std::memcpy(dst + dstOffset, src + srcOffset, rowBytes);
    }
}

class GlesRenderBackendImpl final : public GlesRenderBackend {
public:
    GlesRenderBackendImpl() = default;
    ~GlesRenderBackendImpl() override {
        release();
    }

    GlesCapabilities capabilities() const override { return caps_; }

    bool init(int canvasW, int canvasH) override;
    void setReadbackRingSize(int slots) override;
    void setGpuSnapshotCapacity(int slots) override { gpuSlotsRequested_ = std::max(0, slots); }
    int gpuSnapshotCapacity() const override { return ready_ ? gpuSlots_ : 0; }
    void gpuSnapshotTile(int slot, int tx, int ty) override;
    void gpuSwapTile(int slot, int tx, int ty) override;
    ReadbackTicket requestGpuSnapshotReadback(int slot, int tx, int ty) override;
    bool readGpuSnapshotNow(int slot, int tx, int ty, std::uint8_t* out) override;
    void release() override;
    bool ready() const override { return ready_; }

    void uploadActiveTile(int tx, int ty, const std::uint8_t* pixels) override;

    void beginStroke(const StrokeStyle& style) override;
    void stampWet(const Dab* dabs, int n) override;
    void clearWet(const CanvasRect& r) override;
    void commitWet(const CanvasRect& r) override;

    void restartStrokeDabCounter() noexcept override { strokeDabCounter_ = 0; }

    bool registerBitmapTip(std::int32_t id, const std::uint8_t* alpha, int w, int h) override;
    void unregisterBitmapTip(std::int32_t id) override;
    void clearBitmapTips() override;
    void setExtendedBrushDynamics(const BrushParams& params, std::uint64_t seed) override;
    void setTipMipmaps(bool enabled) override;

    void setTileablePreview(bool enabled) noexcept override { tileMode_ = enabled ? 1 : 0; }
    bool tileablePreview() const noexcept override { return tileMode_ != 0; }
    void setTileableMode(int mode) noexcept override { tileMode_ = pixel_math::sanitizeTileMode(mode); }
    int tileableMode() const noexcept override { return tileMode_; }

    void setCloneSource(float srcX, float srcY, int layerId, bool aligned) override;
    void clearCloneSource() override;
    void setCloneSourceTile(int tx, int ty, const std::uint8_t* pixels) override;
    void clearCloneSourceTiles() override;
    void setCloneActiveBrush(bool active) noexcept override { cloneBrush_ = active; }
    void stampClone(const Dab* dabs, int n) override;
    bool cloneOffset(float& x, float& y) const noexcept override {
        x = cloneOffsetX_;
        y = cloneOffsetY_;
        return cloneActive_ && cloneOffsetSet_;
    }
    void setCloneOffset(float x, float y) noexcept override {
        cloneOffsetX_ = x;
        cloneOffsetY_ = y;
        cloneOffsetSet_ = cloneActive_;
    }
    bool hasCloneSource() const noexcept override { return cloneActive_; }

    ReadbackTicket requestReadback(int tx, int ty) override;
    bool pollReadback(ReadbackTicket t, std::uint8_t* out) override;
    void flushReadbacks() override;
    void pumpReadbacks() override;
    void waitOldestReadback() override;

    void beginComposite(Composite which) override;
    void compositeTile(Composite which, int tx, int ty, const std::uint8_t* pixels,
                       float opacity, BlendMode mode, const std::uint8_t* clipBase) override;
    void endComposite(Composite which) override;

    void setActiveOpacity(float opacity) override;
    void setActiveClipped(bool clipped) override;
    void uploadClipBaseTile(int tx, int ty, const std::uint8_t* pixels) override;

    void setFinalMode(bool enabled) override;
    void finalTileBegin(int tx, int ty) override;
    void finalTileApply(const std::uint8_t* pixels, float opacity, BlendMode mode,
                        const std::uint8_t* clipBase) override;
    void finalTileEnd() override;

    bool supportsGroupedFinal() const override { return caps_.groupedFinalReady; }
    void setMaxGroupDepth(int depth) override;
    void setActiveBlendMode(BlendMode mode) override { activeBlendMode_ = mode; }
    bool finalTileBeginGrouped(int tx, int ty, bool clearBase) override;
    bool finalGroupPush() override;
    bool finalGroupPushPassThrough() override;
    void finalApplyActive() override;
    void finalGroupPop(float opacity, BlendMode mode, const std::uint8_t* clipBase,
                       const std::uint8_t* maskTile) override;
    void finalGroupPopPassThrough(float opacity, const std::uint8_t* maskTile) override;
    int finalGroupBufferBytes() const override;
    void releaseGroupBuffers() override;

    bool setActiveTarget(ActiveTarget target) override;
    bool uploadMaskedLayerTile(int tx, int ty, const std::uint8_t* pixels) override;

    void stampDirect(const Dab* dabs, int n, const DirectParams& params) override;

    void setSelectionActive(bool active) override;
    void setSelectionTile(int tx, int ty, const std::uint8_t* cov) override;

    void setSelectionVeil(float alpha) override;
    void setVeilTile(int tx, int ty, const std::uint8_t* cov) override;
    void setVeilTransform(const float m[6]) override;

    bool liftedBegin(int originX, int originY, int texW, int texH, int texel) override;
    void liftedUploadRect(int x, int y, int w, int h, const std::uint8_t* rgba) override;
    void liftedSetTransform(const float m[6]) override;
    void liftedEnd() override;

    void setPresentOptions(const PresentOptions& options) override;

    void present(const float view[9], const CanvasRect& dirty,
                 const Dab* screenOnlyDabs, int nScreenOnly) override;

private:
    struct ReadbackEntry {
        ReadbackTicket ticket = 0;
        int pboSlot = -1;
        GLsync fence = nullptr;
        int copyW = 0;
        int copyH = 0;
        int localX = 0;
        int localY = 0;
        std::size_t readBytes = 0;
        bool readyInCpu = false;
        // Relecture différée : anneau plein à la demande, glReadPixels pas encore émis (file deferred_).
        bool deferred = false;
        int atlasSlot = -1;   // >= 0 : relecture d'un emplacement de l'atlas d'historique, pas du calque actif
        int tileX = 0;
        int tileY = 0;
        std::vector<std::uint8_t> cpuPixels;
    };

    // Emplacements d'uniformes de la dynamique étendue (programmes compilés avec ESQ_EXTENDED seulement).
    struct DynamicsLocs {
        GLint seed16 = -1, contourNoise = -1, hasTip = -1, tipTex = -1, tipMip = -1, dualShape = -1, dualScale = -1, dualStrength = -1;
        GLint dualGrain = -1, dualGrainScale = -1;
    };
    struct CloneLocs {
        GLint tex = -1, offset = -1, wrap = -1;
    };
    struct StampProgram {
        GLuint prog = 0;
        GLint canvasSize = -1, hardness = -1, grainStrength = -1, paperTex = -1, colourPass = -1;
        GLint jitterOn = -1, baseColour = -1, jitterAmp = -1;
        DynamicsLocs dyn;
    };
    struct DabsProgram {
        GLuint prog = 0;
        GLint canvasSize = -1, view = -1, viewportSize = -1, hardness = -1, opacity = -1, grainStrength = -1, grainLift = -1;
        GLint paperTex = -1, grayscale = -1, negative = -1, clipBaseTex = -1, activeClipped = -1, hasClipBaseTex = -1;
        GLint hasSel = -1, selTex = -1, jitterOn = -1, baseColour = -1, jitterAmp = -1, clone = -1;
        CloneLocs cloneLocs;
        DynamicsLocs dyn;
    };
    // Trait en cours lu par l'affichage et le mode final (kGlslApplyWet).
    struct StrokeSourceLocs {
        GLint source = -1, wetColTex = -1;
        CloneLocs clone;
    };
    struct TipEntry {
        pixel_math::BitmapTip tip;   // gardée en RAM : survit à la perte du contexte GL
        GLuint tex = 0;
        std::uint64_t lastUse = 0;
    };

    static DynamicsLocs dynamicsLocs(GLuint prog) noexcept;
    static CloneLocs cloneLocs(GLuint prog) noexcept;
    static StrokeSourceLocs strokeSourceLocs(GLuint prog) noexcept;
    static bool linkStampProgram(StampProgram& p, const char* defines) noexcept;
    static bool linkDabsProgram(DabsProgram& p, const char* defines) noexcept;
    bool dualTipOn() const noexcept { return dualTipShape_ >= 0 && dualTipStrength_ > 0.0f; }
    // true si la brosse demande la dynamique étendue et que ses programmes sont prêts (compilés au premier besoin).
    bool useExtendedPrograms() noexcept;
    // Uniformes de la dynamique étendue ; lie la pointe image sur l'unité donnée.
    void applyDynamics(const DynamicsLocs& locs, int tipUnit) noexcept;
    void applyClone(const CloneLocs& locs, int unit, float offsetX, float offsetY) const noexcept;
    GLuint tipTexture(std::int32_t id) noexcept;
    void deleteRetiredTips() noexcept;
    // Envoie les tampons (et leurs copies raccordées) comme instances ; renvoie leur nombre.
    // firstIndex : indice du premier tampon dans le trait ; tous à 0 si provisional.
    int uploadDabs(const Dab* dabs, int n, bool withIndex, std::uint32_t firstIndex, bool provisional) noexcept;
    void drawDabs(int n, bool withIndex) noexcept;

    bool wrapX() const noexcept { return pixel_math::tileWrapsX(tileMode_); }
    bool wrapY() const noexcept { return pixel_math::tileWrapsY(tileMode_); }
    // Découpe un rectangle brut aux bords de la toile sur les axes raccordés : fn(rectangle de toile, x brut, y brut).
    template <typename Fn>
    void forEachWrappedPiece(const CanvasRect& raw, Fn&& fn) const;

    // Le trait en cours clone, mais sa source n'a pas pu être allouée : il ne dépose rien (plutôt qu'un aplat).
    bool cloneSourceMissing() const noexcept { return cloneStroke_ && !cloneSnapshotValid_; }
    int strokeSource() const noexcept;
    void bindStrokeSource(const StrokeSourceLocs& locs, int unit) noexcept;
    bool ensureCloneTexture() noexcept;
    void latchCloneOffset(const Dab& first) noexcept;
    static void uploadRgbaTile(GLuint tex, const CanvasRect& clipped, const std::uint8_t* pixels) noexcept;
    static void clearFboRect(GLuint fbo, const CanvasRect& r) noexcept;

    CanvasRect clipToCanvas(const CanvasRect& r) const noexcept;
    void probeCapabilities(bool& tryHalfFloat) noexcept;
    bool createPrograms() noexcept;
    void destroyPrograms() noexcept;
    bool createGeometry() noexcept;
    bool createTexturesAndFbos() noexcept;
    bool createPboRing() noexcept;
    bool createRenderTarget(GLuint& tex, GLuint& fbo, GLenum internalFmt, GLenum fmt,
                            GLenum type, int w, int h, GLint filter) noexcept;
    bool ensureClipBaseTarget() noexcept;
    bool ensureWorkClipTile() noexcept;
    bool ensureFinalTileTarget() noexcept;
    void clearFboZero(GLuint fbo) noexcept;
    void updateCanvasSamplingFilter(GLint filter) noexcept;
    void blendTileOntoFbo(GLuint targetFbo, int dstW, int dstH, int dstX, int dstY,
                          int copyW, int copyH, int localX, int localY,
                          const std::uint8_t* pixels, float opacity, BlendMode mode,
                          const std::uint8_t* clipBase) noexcept;
    // Peindre dans la sélection : lie la couverture sur l'unité 7 pour le programme courant (ou désactive).
    void bindSelection(GLint hasLoc, GLint texLoc) noexcept;
    void unbindSelection() noexcept;
    int findFreePboSlot() const noexcept;
    int acquireFreePboSlot() noexcept;
    void pruneStalePboQueue() noexcept;
    void completeEntryToCpu(ReadbackEntry& entry) noexcept;
    // Émet le glReadPixels d'une relecture (calque actif dans son état courant) dans l'emplacement donné.
    void issueReadback(ReadbackEntry& entry, int slot) noexcept;
    // Émet, dans l'ordre, les relectures différées tant qu'un emplacement est libre (sans attendre).
    void pumpDeferred() noexcept;
    // Avant toute écriture dans le calque actif : émet les relectures différées dont la tuile recoupe r.
    // Sans emplacement libre, termine l'ancienne relecture vers la RAM (seul cas bloquant, rare).
    void flushDeferredOverlapping(const CanvasRect& r) noexcept;
    // Avant d'écrire dans un emplacement de l'atlas : émet, dans l'ordre, les différées jusqu'à la dernière qui le lit.
    void flushDeferredForSlot(int slot) noexcept;
    // Source d'une relecture : calque actif, ou emplacement de l'atlas.
    void readbackSource(const ReadbackEntry& entry, const CanvasRect& clipped, GLuint& fbo, int& x, int& y) const noexcept;
    bool createGpuAtlas() noexcept;
    void atlasOrigin(int slot, int& x, int& y) const noexcept;
    void blitRegion(GLuint src, int sx, int sy, GLuint dst, int dx, int dy, int w, int h) noexcept;
    // Relecture immédiate vers la RAM, sans PBO (repli si aucun emplacement ne peut être libéré).
    void readToCpuNow(ReadbackEntry& entry) noexcept;
    // Émet une relecture différée dans un emplacement (en libérant le plus ancien si besoin), sinon la lit tout de suite.
    void issueOrReadNow(ReadbackEntry& entry) noexcept;

    // Fusionne une texture-tuile (déjà sur le GPU) sur targetFbo : mêmes formules que blendTileOntoFbo.
    void blendTexOntoFbo(GLuint targetFbo, int dstW, int dstH, int dstX, int dstY, int copyW, int copyH,
                         GLuint srcTex, float opacity, BlendMode mode, bool hasClip, bool hasMask) noexcept;
    bool uploadWorkClip(const std::uint8_t* clipBase, int copyW, int copyH, int localX, int localY) noexcept;
    // Mode final : dessine below (stage 0 : + actif ; 1 : below seul ; 2 : actif seul) de la tuile courante dans fbo.
    void drawFinalBegin(int stage, GLuint targetFbo, int copyW, int copyH, const CanvasRect& clipped) noexcept;
    bool finalTileRect(CanvasRect& clipped, int& copyW, int& copyH) const noexcept;
    // Mode final de groupe.
    GLuint currentFinalFbo() const noexcept;
    bool ensureGroupLevel(int depth) noexcept;
    bool ensureActiveSrcTarget() noexcept;
    void blendActiveOntoFinal(int copyW, int copyH, const CanvasRect& clipped) noexcept;
    bool ensureGroupMaskTex() noexcept;
    bool uploadGroupMask(const std::uint8_t* maskTile) noexcept;
    void freeGroupLevels(int fromDepth) noexcept;
    void freeMaskedLayer() noexcept;
    bool maskTargetLive() const noexcept { return activeTarget_ == ActiveTarget::Mask && maskedLayerTex_ != 0; }

    int canvasW_ = 0;
    int canvasH_ = 0;
    bool ready_ = false;

    PresentOptions options_{};
    GlesCapabilities caps_{};
    StrokeStyle style_{};

    float activeOpacity_ = 1.0f;
    bool activeClipped_ = false;
    bool finalMode_ = false;
    int finalTx_ = 0;
    int finalTy_ = 0;
    bool hasPrevDirectDab_ = false;
    Dab prevDirectDab_{};

    // Textures & FBO pleine toile
    GLuint belowTex_ = 0;
    GLuint belowFbo_ = 0;
    GLuint activeTex_ = 0;
    GLuint activeFbo_ = 0;
    GLuint aboveTex_ = 0;
    GLuint aboveFbo_ = 0;
    GLuint wetTex_ = 0;
    GLuint wetFbo_ = 0;
    // Gigue de couleur : RVB prémultiplié par la couverture cumulée + couverture en A, allouée au premier tampon
    // avec gigue et libérée quand une brosse sans gigue prend le relais, à release() et au trim.
    GLuint wetColTex_ = 0;
    GLuint wetColFbo_ = 0;
    bool colourJitter_ = false;
    float jitterAmp_[3] = {0.0f, 0.0f, 0.0f};
    // Pointes image, seconde pointe, bruit de contour.
    std::unordered_map<std::int32_t, TipEntry> tips_;
    std::vector<GLuint> retiredTips_;   // textures remplacées, supprimées au prochain tracé (contexte GL courant)
    std::uint64_t tipUseSeq_ = 0;
    bool tipMipmaps_ = false;
    std::int32_t bitmapTipId_ = -1;
    float contourNoise_ = 0.0f;
    std::int32_t dualTipShape_ = -1;
    float dualTipScale_ = 1.0f;
    float dualTipStrength_ = 0.0f;
    float dualGrain_ = 0.0f;
    float dualGrainScale_ = 1.0f;
    std::uint32_t strokeSeed16_ = 0;
    std::uint32_t strokeDabCounter_ = 0;
    bool extendedFailed_ = false;       // variante refusée par le pilote : trait sans dynamique étendue

    // Motif raccordable : 0 = non, 1 = X et Y, 2 = X seul, 3 = Y seul.
    int tileMode_ = 0;
    std::vector<Dab> dabScratch_;
    std::vector<std::uint32_t> dabIndexScratch_;

    // Clonage : une seule texture pleine toile, allouée tant qu'une source est active. Contient les tuiles fournies par
    // le moteur (calque désigné ou composite visible), sinon un instantané du calque actif pris au début du trait.
    bool cloneBrush_ = true;
    bool cloneStroke_ = false;
    bool cloneTilesProvided_ = false;
    std::vector<bool> cloneTileFilled_; // tuiles non vides dans cloneTex_ ; vide : texture à remettre à zéro
    GLuint cloneTex_ = 0;
    GLuint cloneFbo_ = 0;
    bool cloneActive_ = false;
    bool cloneAligned_ = false;
    bool cloneOffsetSet_ = false;
    float cloneSrcX_ = 0.0f;
    float cloneSrcY_ = 0.0f;
    float cloneOffsetX_ = 0.0f;
    float cloneOffsetY_ = 0.0f;
    bool cloneSnapshotValid_ = false;
    void freeWetColour() noexcept;
    void freeCloneSnapshot() noexcept;
    bool ensureWetColour() noexcept;
    // Atlas d'historique (évolution 17, phase 4) et tuile d'échange.
    int gpuSlotsRequested_ = 0;
    int gpuSlots_ = 0;
    int atlasCols_ = 0;
    GLuint atlasTex_ = 0;
    GLuint atlasFbo_ = 0;
    GLuint swapTex_ = 0;
    GLuint swapFbo_ = 0;
    GLuint clipBaseTex_ = 0; // R8 alloué uniquement si nécessaire
    GLuint clipBaseFbo_ = 0;
    GLint presentFilter_ = GL_NEAREST;

    // Couverture de sélection R8 pleine toile, allouée à la première utilisation (peindre dans la sélection).
    GLuint selTex_ = 0;
    GLuint selFbo_ = 0;
    bool selActive_ = false;
    GLint commitWetHasSelLoc_ = -1, commitWetSelTexLoc_ = -1;
    GLint commitPigHasSelLoc_ = -1, commitPigSelTexLoc_ = -1;
    GLint finBegHasSelLoc_ = -1, finBegSelTexLoc_ = -1;
    GLint dirHasSelLoc_ = -1, dirSelTexLoc_ = -1;
    GLint presCanHasSelLoc_ = -1, presCanSelTexLoc_ = -1;

    // Voile hors sélection : couverture R8 pleine toile propre au voile (allouée seulement tant qu'il est actif), lue par
    // texelFetch dans present(). veilXform_ : la couverture suit une transformation affine (inverse dans veilInv_).
    GLuint veilTex_ = 0;
    GLuint veilFbo_ = 0;
    float veilAlpha_ = 0.0f;
    bool veilXform_ = false;
    float veilInv_[6] = {1, 0, 0, 1, 0, 0};
    GLint presCanVeilModeLoc_ = -1, presCanVeilTexLoc_ = -1, presCanVeilAlphaLoc_ = -1;
    GLint presCanVeilInvLoc_ = -1, presCanVeilInvTLoc_ = -1;

    // Aperçu de transformation (v3) : texture réduite du contenu soulevé, lue par texelFetch dans present()
    GLuint liftTex_ = 0;
    bool liftDrawn_ = false;
    int liftW_ = 0;
    int liftH_ = 0;
    int liftOriginX_ = 0;
    int liftOriginY_ = 0;
    int liftTexel_ = 1;
    float liftInv_[6] = {1, 0, 0, 1, 0, 0};

    // Tuiles de travail (256×256) et texture de grain papier
    GLuint workTileTex_ = 0;
    GLuint pingPongTex_ = 0;
    // Copie du dessous pour commitWet pigmentaire : grands blocs (au lieu de tuiles 256) = moins de vidanges FBO.
    GLuint commitPingTex_ = 0;
    int commitPingW_ = 0;
    int commitPingH_ = 0;
    GLuint workClipTex_ = 0; // R8 256×256 alloué uniquement si nécessaire
    GLuint finalTileTex_ = 0;
    GLuint finalTileFbo_ = 0;

    // Mode final de groupe : un tampon 256×256 par niveau (B d'un groupe isolé ou S d'un groupe Transmettre partiel),
    // alloué à la première utilisation, borné par maxGroupDepth_ (≤ 16 × 256 Kio) ; source du calque actif et masque
    // de tuile alloués à la première tuile groupée.
    struct GroupLevel {
        GLuint tex = 0;
        GLuint fbo = 0;
    };
    static constexpr int kGroupLevelsMax = 16;
    std::array<GroupLevel, kGroupLevelsMax> groupLevels_{};
    std::array<bool, kGroupLevelsMax> groupPass_{};   // niveau d : Transmettre (le tampon porte S, la cible reste celle du dessous)
    int maxGroupDepth_ = 4;
    int groupDepth_ = 0;
    bool groupedActive_ = false;
    GLuint activeSrcTex_ = 0;
    GLuint activeSrcFbo_ = 0;
    GLuint groupMaskTex_ = 0;
    BlendMode activeBlendMode_ = BlendMode::Normal;

    // Cible d'édition Masque : calque sous le masque, toile entière (alloué tant que la cible Masque est active).
    ActiveTarget activeTarget_ = ActiveTarget::Pixels;
    GLuint maskedLayerTex_ = 0;
    GLuint maskedLayerFbo_ = 0;
    GLuint paperTex_ = 0;
    std::vector<std::uint8_t> clipScratch_;

    // Géométrie réutilisée (un seul VAO / 2 VBO)
    GLuint vao_ = 0;
    GLuint quadVbo_ = 0;
    GLuint instanceVbo_ = 0;
    GLuint dabIndexVbo_ = 0;   // indice de tampon par instance, programmes étendus seulement
    std::size_t instanceCapacity_ = 0;

    // Anneau de 8 PBO pour la relecture asynchrone
    // Taille de l'anneau choisie par le profil d'appareil (setReadbackRingSize), appliquée à init().
    int pboRingSize_ = kPboRingSize;
    std::vector<GLuint> pbo_;
    std::vector<bool> pboInUse_;
    std::deque<ReadbackTicket> pboQueue_;
    std::deque<ReadbackTicket> deferred_; // relectures sans emplacement PBO, FIFO
    std::unordered_map<ReadbackTicket, ReadbackEntry> readbacks_;
    ReadbackTicket nextTicket_ = 1;

    // Programmes et emplacements d'uniformes
    StampProgram stampWet_;
    StampProgram stampWetExt_;
    GLint commitWetColTexLoc_ = -1, commitWetHasColLoc_ = -1;
    GLint commitWetCloneLoc_ = -1;
    CloneLocs commitWetCloneLocs_;
    GLint commitPigColTexLoc_ = -1, commitPigHasColLoc_ = -1;

    GLuint commitWetProg_ = 0;
    GLint commitWetDstRectLoc_ = -1;
    GLint commitWetCanvasSizeLoc_ = -1;
    GLint commitWetUvRectLoc_ = -1;
    GLint commitWetTexLoc_ = -1;
    GLint commitWetColorLoc_ = -1;
    GLint commitWetOpacityLoc_ = -1;
    GLint commitWetEraseLoc_ = -1;
    GLint commitWetPaperLoc_ = -1;
    GLint commitPigSpectralLoc_ = -1;
    // 0 : fusion simple ; 1 : pigment ; 2 : spectral. La gomme n'en a pas.
    int pigmentMode() const noexcept { return style_.erase ? 0 : style_.spectral ? 2 : (style_.pigment ? 1 : 0); }
    GLint finBegPaperLoc_ = -1;
    // 0 : peinture ; 1 : gomme ; 2 : gomme grainée « mie de pain ».
    int eraseMode() const noexcept { return style_.erase ? (style_.grainLift ? 2 : 1) : 0; }

    GLuint commitWetPigmentProg_ = 0;
    GLint commitPigDstRectLoc_ = -1;
    GLint commitPigCanvasSizeLoc_ = -1;
    GLint commitPigUvRectLoc_ = -1;
    GLint commitPigWetTexLoc_ = -1;
    GLint commitPigDstTexLoc_ = -1;
    GLint commitPigDstOriginLoc_ = -1;
    GLint commitPigColorLoc_ = -1;
    GLint commitPigOpacityLoc_ = -1;
    GLint commitPigAlphaLockLoc_ = -1;

    GLuint compositeNormalProg_ = 0;
    GLint compNormDstRectLoc_ = -1;
    GLint compNormCanvasSizeLoc_ = -1;
    GLint compNormUvRectLoc_ = -1;
    GLint compNormSrcTexLoc_ = -1;
    GLint compNormOpacityLoc_ = -1;
    GLint compNormMaskTexLoc_ = -1;
    GLint compNormHasMaskLoc_ = -1;

    GLuint compositeBlendProg_ = 0;
    GLint compBlendDstRectLoc_ = -1;
    GLint compBlendCanvasSizeLoc_ = -1;
    GLint compBlendUvRectLoc_ = -1;
    GLint compBlendSrcTexLoc_ = -1;
    GLint compBlendDstTexLoc_ = -1;
    GLint compBlendClipTexLoc_ = -1;
    GLint compBlendOpacityLoc_ = -1;
    GLint compBlendModeLoc_ = -1;
    GLint compBlendHasClipLoc_ = -1;
    GLint compBlendMaskTexLoc_ = -1;
    GLint compBlendHasMaskLoc_ = -1;

    GLuint finalBeginProg_ = 0;
    GLint finBegDstRectLoc_ = -1;
    GLint finBegCanvasSizeLoc_ = -1;
    GLint finBegUvRectLoc_ = -1;
    GLint finBegBelowTexLoc_ = -1;
    GLint finBegActiveTexLoc_ = -1;
    GLint finBegWetTexLoc_ = -1;
    GLint finBegClipBaseTexLoc_ = -1;
    GLint finBegStrokeColorLoc_ = -1;
    GLint finBegStrokeOpacityLoc_ = -1;
    GLint finBegStrokeEraseLoc_ = -1;
    GLint finBegStrokeAlphaLockLoc_ = -1;
    GLint finBegStrokePigmentLoc_ = -1;
    GLint finBegActiveOpacityLoc_ = -1;
    GLint finBegActiveClippedLoc_ = -1;
    GLint finBegHasClipBaseTexLoc_ = -1;
    GLint finBegStageLoc_ = -1;
    StrokeSourceLocs finBegStrokeSrc_;
    GLint finBegMaskTargetLoc_ = -1;
    GLint finBegMaskedTexLoc_ = -1;

    GLuint stampDirectProg_ = 0;
    GLint dirDstRectLoc_ = -1;
    GLint dirCanvasSizeLoc_ = -1;
    GLint dirUvRectLoc_ = -1;
    GLint dirDstTexLoc_ = -1;
    GLint dirSrcTexLoc_ = -1;
    GLint dirDstOriginLoc_ = -1;
    GLint dirSrcOriginLoc_ = -1;
    GLint dirSrcSizeLoc_ = -1;
    GLint dirWrapShiftLoc_ = -1;
    GLint dirDabCenterLoc_ = -1;
    GLint dirRadiusLoc_ = -1;
    GLint dirFrameLoc_ = -1;
    GLint dirTipShapeLoc_ = -1;
    GLint dirHardnessLoc_ = -1;
    GLint dirFlowLoc_ = -1;
    GLint dirStrengthLoc_ = -1;
    GLint dirDeltaLoc_ = -1;

    // Fin d'un groupe Transmettre partiel (facultatif : sans lui, caps_.groupedFinalReady = false).
    GLuint groupPassProg_ = 0;
    GLint grpPassDstRectLoc_ = -1;
    GLint grpPassCanvasSizeLoc_ = -1;
    GLint grpPassUvRectLoc_ = -1;
    GLint grpPassAccTexLoc_ = -1;
    GLint grpPassSavedTexLoc_ = -1;
    GLint grpPassMaskTexLoc_ = -1;
    GLint grpPassHasMaskLoc_ = -1;
    GLint grpPassOpacityLoc_ = -1;

    GLuint presentCanvasProg_ = 0;
    GLint presCanViewLoc_ = -1;
    GLint presCanCanvasSizeLoc_ = -1;
    GLint presCanViewportSizeLoc_ = -1;
    GLint presCanBelowTexLoc_ = -1;
    GLint presCanActiveTexLoc_ = -1;
    GLint presCanWetTexLoc_ = -1;
    GLint presCanAboveTexLoc_ = -1;
    GLint presCanPaperTexLoc_ = -1;
    GLint presCanClipBaseTexLoc_ = -1;
    GLint presCanPaperColorLoc_ = -1;
    GLint presCanPaperGrainLoc_ = -1;
    GLint presCanStrokeColorLoc_ = -1;
    GLint presCanStrokeOpacityLoc_ = -1;
    GLint presCanStrokeEraseLoc_ = -1;
    GLint presCanStrokeAlphaLockLoc_ = -1;
    GLint presCanStrokePigmentLoc_ = -1;
    GLint presCanActiveOpacityLoc_ = -1;
    GLint presCanActiveClippedLoc_ = -1;
    GLint presCanHasClipBaseTexLoc_ = -1;
    GLint presCanFinalModeLoc_ = -1;
    GLint presCanActiveBlendLoc_ = -1;
    StrokeSourceLocs presCanStrokeSrc_;
    GLint presCanMaskTargetLoc_ = -1;
    GLint presCanMaskedTexLoc_ = -1;
    GLint presCanGrayscaleLoc_ = -1;
    GLint presCanNegativeLoc_ = -1;
    GLint presCanGridTypeLoc_ = -1;
    GLint presCanGridSpacingLoc_ = -1;
    GLint presCanGridColorLoc_ = -1;
    GLint presCanView2x2Loc_ = -1;
    GLint presCanInvView2x2Loc_ = -1;
    GLint presCanHasLiftLoc_ = -1;
    GLint presCanLiftTexLoc_ = -1;
    GLint presCanLiftTexSizeLoc_ = -1;
    GLint presCanLiftOriginLoc_ = -1;
    GLint presCanLiftTexelLoc_ = -1;
    GLint presCanLiftInvLoc_ = -1;
    GLint presCanLiftInvTLoc_ = -1;

    DabsProgram presentDabs_;
    DabsProgram presentDabsExt_;
};

CanvasRect GlesRenderBackendImpl::clipToCanvas(const CanvasRect& r) const noexcept {
    return CanvasRect{
        std::max(0, r.x0),
        std::max(0, r.y0),
        std::min(canvasW_, r.x1),
        std::min(canvasH_, r.y1),
    };
}

void GlesRenderBackendImpl::probeCapabilities(bool& tryHalfFloat) noexcept {
    caps_ = GlesCapabilities{};
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &caps_.maxTextureSize);

    GLint major = 0;
    GLint minor = 0;
    glGetIntegerv(GL_MAJOR_VERSION, &major);
    glGetIntegerv(GL_MINOR_VERSION, &minor);

    bool hasHalfFloatExt = (major > 3) || (major == 3 && minor >= 2);

    GLint numExt = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &numExt);
    for (GLint i = 0; i < numExt; ++i) {
        const auto* raw = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (raw == nullptr) {
            continue;
        }
        const std::string_view ext(raw);
        if (ext == "GL_EXT_shader_framebuffer_fetch" || ext == "GL_ARM_shader_framebuffer_fetch") {
            caps_.framebufferFetch = true;
        } else if (ext == "GL_EXT_color_buffer_half_float" || ext == "GL_EXT_color_buffer_float") {
            hasHalfFloatExt = true;
        }
    }
    tryHalfFloat = hasHalfFloatExt;
}

GlesRenderBackendImpl::DynamicsLocs GlesRenderBackendImpl::dynamicsLocs(GLuint prog) noexcept {
    DynamicsLocs l;
    l.seed16 = glGetUniformLocation(prog, "uSeed16");
    l.contourNoise = glGetUniformLocation(prog, "uContourNoise");
    l.hasTip = glGetUniformLocation(prog, "uHasTip");
    l.tipTex = glGetUniformLocation(prog, "uTipTex");
    l.tipMip = glGetUniformLocation(prog, "uTipMip");
    l.dualShape = glGetUniformLocation(prog, "uDualShape");
    l.dualScale = glGetUniformLocation(prog, "uDualScale");
    l.dualStrength = glGetUniformLocation(prog, "uDualStrength");
    l.dualGrain = glGetUniformLocation(prog, "uDualGrain");
    l.dualGrainScale = glGetUniformLocation(prog, "uDualGrainScale");
    return l;
}

GlesRenderBackendImpl::CloneLocs GlesRenderBackendImpl::cloneLocs(GLuint prog) noexcept {
    CloneLocs l;
    l.tex = glGetUniformLocation(prog, "uCloneTex");
    l.offset = glGetUniformLocation(prog, "uCloneOffset");
    l.wrap = glGetUniformLocation(prog, "uCloneWrap");
    return l;
}

GlesRenderBackendImpl::StrokeSourceLocs GlesRenderBackendImpl::strokeSourceLocs(GLuint prog) noexcept {
    StrokeSourceLocs l;
    l.source = glGetUniformLocation(prog, "uStrokeSource");
    l.wetColTex = glGetUniformLocation(prog, "uWetColTex");
    l.clone = cloneLocs(prog);
    return l;
}

bool GlesRenderBackendImpl::linkStampProgram(StampProgram& p, const char* defines) noexcept {
    p.prog = linkProgram(gles_shaders::kStampWetVert, gles_shaders::kStampWetFrag, defines);
    if (p.prog == 0) {
        return false;
    }
    p.canvasSize = glGetUniformLocation(p.prog, "uCanvasSize");
    p.hardness = glGetUniformLocation(p.prog, "uHardness");
    p.grainStrength = glGetUniformLocation(p.prog, "uGrainStrength");
    p.paperTex = glGetUniformLocation(p.prog, "uPaperTex");
    p.colourPass = glGetUniformLocation(p.prog, "uColourPass");
    p.jitterOn = glGetUniformLocation(p.prog, "uJitterOn");
    p.baseColour = glGetUniformLocation(p.prog, "uBaseColour");
    p.jitterAmp = glGetUniformLocation(p.prog, "uJitterAmp");
    p.dyn = dynamicsLocs(p.prog);
    return true;
}

bool GlesRenderBackendImpl::linkDabsProgram(DabsProgram& p, const char* defines) noexcept {
    p.prog = linkProgram(gles_shaders::kPresentDabsVert, gles_shaders::kPresentDabsFrag, defines);
    if (p.prog == 0) {
        return false;
    }
    p.canvasSize = glGetUniformLocation(p.prog, "uCanvasSize");
    p.view = glGetUniformLocation(p.prog, "uView");
    p.viewportSize = glGetUniformLocation(p.prog, "uViewportSize");
    p.hardness = glGetUniformLocation(p.prog, "uHardness");
    p.opacity = glGetUniformLocation(p.prog, "uOpacity");
    p.grainStrength = glGetUniformLocation(p.prog, "uGrainStrength");
    p.grainLift = glGetUniformLocation(p.prog, "uGrainLift");
    p.paperTex = glGetUniformLocation(p.prog, "uPaperTex");
    p.grayscale = glGetUniformLocation(p.prog, "uGrayscale");
    p.negative = glGetUniformLocation(p.prog, "uNegative");
    p.clipBaseTex = glGetUniformLocation(p.prog, "uClipBaseTex");
    p.activeClipped = glGetUniformLocation(p.prog, "uActiveClipped");
    p.hasClipBaseTex = glGetUniformLocation(p.prog, "uHasClipBaseTex");
    p.hasSel = glGetUniformLocation(p.prog, "uHasSel");
    p.selTex = glGetUniformLocation(p.prog, "uSelTex");
    p.jitterOn = glGetUniformLocation(p.prog, "uJitterOn");
    p.baseColour = glGetUniformLocation(p.prog, "uBaseColour");
    p.jitterAmp = glGetUniformLocation(p.prog, "uJitterAmp");
    p.clone = glGetUniformLocation(p.prog, "uClone");
    p.cloneLocs = cloneLocs(p.prog);
    p.dyn = dynamicsLocs(p.prog);
    return true;
}

bool GlesRenderBackendImpl::useExtendedPrograms() noexcept {
    const bool wanted = contourNoise_ > 0.0f || dualTipOn() || tips_.count(bitmapTipId_) != 0u;
    if (!wanted || !ready_ || extendedFailed_) {
        return false;
    }
    if (stampWetExt_.prog != 0 && presentDabsExt_.prog != 0) {
        return true;
    }
    constexpr const char* kDefines = "#define ESQ_EXTENDED 1\n";
    if (!linkStampProgram(stampWetExt_, kDefines) || !linkDabsProgram(presentDabsExt_, kDefines)) {
        extendedFailed_ = true;
        return false;
    }
    return true;
}

bool GlesRenderBackendImpl::createPrograms() noexcept {
    commitWetProg_ = linkProgram(gles_shaders::kCanvasRectVert, gles_shaders::kCommitWetFrag);
    commitWetPigmentProg_ = linkProgram(gles_shaders::kCanvasRectVert, gles_shaders::kCommitWetPigmentFrag);
    compositeNormalProg_ = linkProgram(gles_shaders::kCanvasRectVert, gles_shaders::kCompositeNormalFrag);
    compositeBlendProg_ = linkProgram(gles_shaders::kCanvasRectVert, gles_shaders::kCompositeBlendFrag);
    finalBeginProg_ = linkProgram(gles_shaders::kCanvasRectVert, gles_shaders::kFinalBeginFrag);
    stampDirectProg_ = linkProgram(gles_shaders::kCanvasRectVert, gles_shaders::kStampDirectFrag);
    presentCanvasProg_ = linkProgram(gles_shaders::kPresentCanvasVert, gles_shaders::kPresentCanvasFrag);

    if (!linkStampProgram(stampWet_, nullptr) || !linkDabsProgram(presentDabs_, nullptr) || !commitWetProg_ || !commitWetPigmentProg_ || !compositeNormalProg_ ||
        !compositeBlendProg_ || !finalBeginProg_ || !stampDirectProg_ ||
        !presentCanvasProg_) {
        return false;
    }

    commitWetColTexLoc_ = glGetUniformLocation(commitWetProg_, "uWetColTex");
    commitWetHasColLoc_ = glGetUniformLocation(commitWetProg_, "uHasWetCol");
    commitWetCloneLoc_ = glGetUniformLocation(commitWetProg_, "uClone");
    commitWetCloneLocs_ = cloneLocs(commitWetProg_);
    commitPigColTexLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uWetColTex");
    commitPigHasColLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uHasWetCol");

    commitWetDstRectLoc_ = glGetUniformLocation(commitWetProg_, "uDstRect");
    commitWetCanvasSizeLoc_ = glGetUniformLocation(commitWetProg_, "uCanvasSize");
    commitWetUvRectLoc_ = glGetUniformLocation(commitWetProg_, "uUvRect");
    commitWetTexLoc_ = glGetUniformLocation(commitWetProg_, "uWetTex");
    commitWetColorLoc_ = glGetUniformLocation(commitWetProg_, "uColor");
    commitWetOpacityLoc_ = glGetUniformLocation(commitWetProg_, "uOpacity");
    commitWetEraseLoc_ = glGetUniformLocation(commitWetProg_, "uErase");
    commitWetPaperLoc_ = glGetUniformLocation(commitWetProg_, "uPaperTex");

    commitPigDstRectLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uDstRect");
    commitPigCanvasSizeLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uCanvasSize");
    commitPigUvRectLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uUvRect");
    commitPigWetTexLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uWetTex");
    commitPigDstTexLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uDstTex");
    commitPigDstOriginLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uDstOrigin");
    commitPigColorLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uColor");
    commitPigOpacityLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uOpacity");
    commitPigAlphaLockLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uAlphaLock");
    commitPigSpectralLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uSpectral");

    compNormDstRectLoc_ = glGetUniformLocation(compositeNormalProg_, "uDstRect");
    compNormCanvasSizeLoc_ = glGetUniformLocation(compositeNormalProg_, "uCanvasSize");
    compNormUvRectLoc_ = glGetUniformLocation(compositeNormalProg_, "uUvRect");
    compNormSrcTexLoc_ = glGetUniformLocation(compositeNormalProg_, "uSrcTex");
    compNormOpacityLoc_ = glGetUniformLocation(compositeNormalProg_, "uOpacity");
    compNormMaskTexLoc_ = glGetUniformLocation(compositeNormalProg_, "uMaskTex");
    compNormHasMaskLoc_ = glGetUniformLocation(compositeNormalProg_, "uHasMask");

    compBlendDstRectLoc_ = glGetUniformLocation(compositeBlendProg_, "uDstRect");
    compBlendCanvasSizeLoc_ = glGetUniformLocation(compositeBlendProg_, "uCanvasSize");
    compBlendUvRectLoc_ = glGetUniformLocation(compositeBlendProg_, "uUvRect");
    compBlendSrcTexLoc_ = glGetUniformLocation(compositeBlendProg_, "uSrcTex");
    compBlendDstTexLoc_ = glGetUniformLocation(compositeBlendProg_, "uDstTex");
    compBlendClipTexLoc_ = glGetUniformLocation(compositeBlendProg_, "uClipTex");
    compBlendOpacityLoc_ = glGetUniformLocation(compositeBlendProg_, "uOpacity");
    compBlendModeLoc_ = glGetUniformLocation(compositeBlendProg_, "uBlendMode");
    compBlendHasClipLoc_ = glGetUniformLocation(compositeBlendProg_, "uHasClipBase");
    compBlendMaskTexLoc_ = glGetUniformLocation(compositeBlendProg_, "uMaskTex");
    compBlendHasMaskLoc_ = glGetUniformLocation(compositeBlendProg_, "uHasMask");

    finBegDstRectLoc_ = glGetUniformLocation(finalBeginProg_, "uDstRect");
    finBegCanvasSizeLoc_ = glGetUniformLocation(finalBeginProg_, "uCanvasSize");
    finBegUvRectLoc_ = glGetUniformLocation(finalBeginProg_, "uUvRect");
    finBegBelowTexLoc_ = glGetUniformLocation(finalBeginProg_, "uBelowTex");
    finBegActiveTexLoc_ = glGetUniformLocation(finalBeginProg_, "uActiveTex");
    finBegWetTexLoc_ = glGetUniformLocation(finalBeginProg_, "uWetTex");
    finBegClipBaseTexLoc_ = glGetUniformLocation(finalBeginProg_, "uClipBaseTex");
    finBegStrokeColorLoc_ = glGetUniformLocation(finalBeginProg_, "uStrokeColor");
    finBegStrokeOpacityLoc_ = glGetUniformLocation(finalBeginProg_, "uStrokeOpacity");
    finBegStrokeEraseLoc_ = glGetUniformLocation(finalBeginProg_, "uStrokeErase");
    finBegStrokeAlphaLockLoc_ = glGetUniformLocation(finalBeginProg_, "uStrokeAlphaLock");
    finBegStrokePigmentLoc_ = glGetUniformLocation(finalBeginProg_, "uStrokePigment");
    finBegPaperLoc_ = glGetUniformLocation(finalBeginProg_, "uPaperTex");
    finBegActiveOpacityLoc_ = glGetUniformLocation(finalBeginProg_, "uActiveOpacity");
    finBegActiveClippedLoc_ = glGetUniformLocation(finalBeginProg_, "uActiveClipped");
    finBegHasClipBaseTexLoc_ = glGetUniformLocation(finalBeginProg_, "uHasClipBaseTex");
    finBegStrokeSrc_ = strokeSourceLocs(finalBeginProg_);
    presCanStrokeSrc_ = strokeSourceLocs(presentCanvasProg_);
    finBegStageLoc_ = glGetUniformLocation(finalBeginProg_, "uStage");
    finBegMaskTargetLoc_ = glGetUniformLocation(finalBeginProg_, "uMaskTarget");
    finBegMaskedTexLoc_ = glGetUniformLocation(finalBeginProg_, "uMaskedLayerTex");

    dirDstRectLoc_ = glGetUniformLocation(stampDirectProg_, "uDstRect");
    dirCanvasSizeLoc_ = glGetUniformLocation(stampDirectProg_, "uCanvasSize");
    dirUvRectLoc_ = glGetUniformLocation(stampDirectProg_, "uUvRect");
    dirDstTexLoc_ = glGetUniformLocation(stampDirectProg_, "uDstTex");
    dirSrcTexLoc_ = glGetUniformLocation(stampDirectProg_, "uSrcTex");
    dirDstOriginLoc_ = glGetUniformLocation(stampDirectProg_, "uDstOrigin");
    dirSrcOriginLoc_ = glGetUniformLocation(stampDirectProg_, "uSrcOrigin");
    dirSrcSizeLoc_ = glGetUniformLocation(stampDirectProg_, "uSrcSize");
    dirWrapShiftLoc_ = glGetUniformLocation(stampDirectProg_, "uWrapShift");
    dirDabCenterLoc_ = glGetUniformLocation(stampDirectProg_, "uDabCenter");
    dirRadiusLoc_ = glGetUniformLocation(stampDirectProg_, "uRadius");
    dirFrameLoc_ = glGetUniformLocation(stampDirectProg_, "uFrame");
    dirTipShapeLoc_ = glGetUniformLocation(stampDirectProg_, "uTipShape");
    dirHardnessLoc_ = glGetUniformLocation(stampDirectProg_, "uHardness");
    dirFlowLoc_ = glGetUniformLocation(stampDirectProg_, "uFlow");
    dirStrengthLoc_ = glGetUniformLocation(stampDirectProg_, "uStrength");
    dirDeltaLoc_ = glGetUniformLocation(stampDirectProg_, "uDelta");

    presCanViewLoc_ = glGetUniformLocation(presentCanvasProg_, "uView");
    presCanCanvasSizeLoc_ = glGetUniformLocation(presentCanvasProg_, "uCanvasSize");
    presCanViewportSizeLoc_ = glGetUniformLocation(presentCanvasProg_, "uViewportSize");
    presCanBelowTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uBelowTex");
    presCanActiveTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uActiveTex");
    presCanWetTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uWetTex");
    presCanAboveTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uAboveTex");
    presCanPaperTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uPaperTex");
    presCanClipBaseTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uClipBaseTex");
    presCanPaperColorLoc_ = glGetUniformLocation(presentCanvasProg_, "uPaperColor");
    presCanPaperGrainLoc_ = glGetUniformLocation(presentCanvasProg_, "uPaperGrain");
    presCanStrokeColorLoc_ = glGetUniformLocation(presentCanvasProg_, "uStrokeColor");
    presCanStrokeOpacityLoc_ = glGetUniformLocation(presentCanvasProg_, "uStrokeOpacity");
    presCanStrokeEraseLoc_ = glGetUniformLocation(presentCanvasProg_, "uStrokeErase");
    presCanStrokeAlphaLockLoc_ = glGetUniformLocation(presentCanvasProg_, "uStrokeAlphaLock");
    presCanStrokePigmentLoc_ = glGetUniformLocation(presentCanvasProg_, "uStrokePigment");
    presCanActiveOpacityLoc_ = glGetUniformLocation(presentCanvasProg_, "uActiveOpacity");
    presCanActiveClippedLoc_ = glGetUniformLocation(presentCanvasProg_, "uActiveClipped");
    presCanHasClipBaseTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uHasClipBaseTex");
    presCanFinalModeLoc_ = glGetUniformLocation(presentCanvasProg_, "uFinalMode");
    presCanActiveBlendLoc_ = glGetUniformLocation(presentCanvasProg_, "uActiveBlendMode");
    presCanMaskTargetLoc_ = glGetUniformLocation(presentCanvasProg_, "uMaskTarget");
    presCanMaskedTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uMaskedLayerTex");
    presCanGrayscaleLoc_ = glGetUniformLocation(presentCanvasProg_, "uGrayscale");
    presCanNegativeLoc_ = glGetUniformLocation(presentCanvasProg_, "uNegative");
    presCanGridTypeLoc_ = glGetUniformLocation(presentCanvasProg_, "uGridType");
    presCanGridSpacingLoc_ = glGetUniformLocation(presentCanvasProg_, "uGridSpacing");
    presCanGridColorLoc_ = glGetUniformLocation(presentCanvasProg_, "uGridColor");
    presCanView2x2Loc_ = glGetUniformLocation(presentCanvasProg_, "uView2x2");
    presCanInvView2x2Loc_ = glGetUniformLocation(presentCanvasProg_, "uInvView2x2");
    presCanHasLiftLoc_ = glGetUniformLocation(presentCanvasProg_, "uHasLift");
    presCanLiftTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uLiftTex");
    presCanLiftTexSizeLoc_ = glGetUniformLocation(presentCanvasProg_, "uLiftTexSize");
    presCanLiftOriginLoc_ = glGetUniformLocation(presentCanvasProg_, "uLiftOrigin");
    presCanLiftTexelLoc_ = glGetUniformLocation(presentCanvasProg_, "uLiftTexel");
    presCanLiftInvLoc_ = glGetUniformLocation(presentCanvasProg_, "uLiftInv");
    presCanLiftInvTLoc_ = glGetUniformLocation(presentCanvasProg_, "uLiftInvT");


    commitWetHasSelLoc_ = glGetUniformLocation(commitWetProg_, "uHasSel");
    commitWetSelTexLoc_ = glGetUniformLocation(commitWetProg_, "uSelTex");
    commitPigHasSelLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uHasSel");
    commitPigSelTexLoc_ = glGetUniformLocation(commitWetPigmentProg_, "uSelTex");
    finBegHasSelLoc_ = glGetUniformLocation(finalBeginProg_, "uHasSel");
    finBegSelTexLoc_ = glGetUniformLocation(finalBeginProg_, "uSelTex");
    dirHasSelLoc_ = glGetUniformLocation(stampDirectProg_, "uHasSel");
    dirSelTexLoc_ = glGetUniformLocation(stampDirectProg_, "uSelTex");
    presCanHasSelLoc_ = glGetUniformLocation(presentCanvasProg_, "uHasSel");
    presCanSelTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uSelTex");
    presCanVeilModeLoc_ = glGetUniformLocation(presentCanvasProg_, "uVeilMode");
    presCanVeilTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uVeilTex");
    presCanVeilAlphaLoc_ = glGetUniformLocation(presentCanvasProg_, "uVeilAlpha");
    presCanVeilInvLoc_ = glGetUniformLocation(presentCanvasProg_, "uVeilInv");
    presCanVeilInvTLoc_ = glGetUniformLocation(presentCanvasProg_, "uVeilInvT");

    // Facultatif : sans ce programme, le moteur retombe sur l'affichage sans isolation de groupe.
    groupPassProg_ = linkProgram(gles_shaders::kCanvasRectVert, gles_shaders::kGroupPassThroughFrag);
    caps_.groupedFinalReady = (groupPassProg_ != 0);
    if (groupPassProg_ != 0) {
        grpPassDstRectLoc_ = glGetUniformLocation(groupPassProg_, "uDstRect");
        grpPassCanvasSizeLoc_ = glGetUniformLocation(groupPassProg_, "uCanvasSize");
        grpPassUvRectLoc_ = glGetUniformLocation(groupPassProg_, "uUvRect");
        grpPassAccTexLoc_ = glGetUniformLocation(groupPassProg_, "uAccTex");
        grpPassSavedTexLoc_ = glGetUniformLocation(groupPassProg_, "uSavedTex");
        grpPassMaskTexLoc_ = glGetUniformLocation(groupPassProg_, "uMaskTex");
        grpPassHasMaskLoc_ = glGetUniformLocation(groupPassProg_, "uHasMask");
        grpPassOpacityLoc_ = glGetUniformLocation(groupPassProg_, "uOpacity");
    }

    return true;
}

void GlesRenderBackendImpl::destroyPrograms() noexcept {
    glUseProgram(0);
    auto delProg = [](GLuint& p) {
        if (p != 0) {
            glDeleteProgram(p);
            p = 0;
        }
    };
    delProg(stampWet_.prog);
    delProg(stampWetExt_.prog);
    delProg(commitWetProg_);
    delProg(commitWetPigmentProg_);
    delProg(compositeNormalProg_);
    delProg(compositeBlendProg_);
    delProg(finalBeginProg_);
    delProg(groupPassProg_);
    delProg(stampDirectProg_);
    delProg(presentCanvasProg_);
    delProg(presentDabs_.prog);
    delProg(presentDabsExt_.prog);
    extendedFailed_ = false;
}

bool GlesRenderBackendImpl::createGeometry() noexcept {
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &quadVbo_);
    glGenBuffers(1, &instanceVbo_);
    glGenBuffers(1, &dabIndexVbo_);
    if (!vao_ || !quadVbo_ || !instanceVbo_ || !dabIndexVbo_) {
        return false;
    }

    static constexpr float kQuadVertices[8] = {
        0.0f, 0.0f,
        1.0f, 0.0f,
        0.0f, 1.0f,
        1.0f, 1.0f,
    };

    glBindVertexArray(vao_);

    glBindBuffer(GL_ARRAY_BUFFER, quadVbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuadVertices), kQuadVertices, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glVertexAttribDivisor(0, 0);

    instanceCapacity_ = kInitialInstanceCapacity;
    glBindBuffer(GL_ARRAY_BUFFER, instanceVbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(instanceCapacity_ * sizeof(Dab)),
                 nullptr, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(sizeof(Dab)), nullptr);
    glVertexAttribDivisor(1, 1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, static_cast<GLsizei>(sizeof(Dab)),
                          reinterpret_cast<const void*>(offsetof(Dab, angle)));
    glVertexAttribDivisor(2, 1);
    glEnableVertexAttribArray(3);
    glVertexAttribIPointer(3, 1, GL_UNSIGNED_BYTE, static_cast<GLsizei>(sizeof(Dab)),
                           reinterpret_cast<const void*>(offsetof(Dab, tipShape)));
    glVertexAttribDivisor(3, 1);
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 3, GL_BYTE, GL_TRUE, static_cast<GLsizei>(sizeof(Dab)),
                          reinterpret_cast<const void*>(offsetof(Dab, colourJitter)));
    glVertexAttribDivisor(4, 1);
    // Attribut 5 (indice du tampon) : décrit ici, activé seulement le temps d'un dessin étendu (drawDabs).
    glBindBuffer(GL_ARRAY_BUFFER, dabIndexVbo_);
    glVertexAttribIPointer(5, 1, GL_UNSIGNED_INT, static_cast<GLsizei>(sizeof(std::uint32_t)), nullptr);
    glVertexAttribDivisor(5, 1);

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    return true;
}

bool GlesRenderBackendImpl::createRenderTarget(GLuint& tex, GLuint& fbo, GLenum internalFmt,
                                               GLenum fmt, GLenum type, int w, int h,
                                               GLint filter) noexcept {
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(internalFmt), w, h, 0, fmt, type, nullptr);

    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &tex);
        fbo = 0;
        tex = 0;
        return false;
    }
    clearFboZero(fbo);
    return true;
}

void GlesRenderBackendImpl::clearFboZero(GLuint fbo) noexcept {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

bool GlesRenderBackendImpl::createTexturesAndFbos() noexcept {
    bool tryHalfFloat = false;
    probeCapabilities(tryHalfFloat);
    if (caps_.maxTextureSize <= 0 || canvasW_ > caps_.maxTextureSize || canvasH_ > caps_.maxTextureSize) {
        return false;
    }

    presentFilter_ = GL_NEAREST;
    if (!createRenderTarget(belowTex_, belowFbo_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE,
                            canvasW_, canvasH_, presentFilter_) ||
        !createRenderTarget(activeTex_, activeFbo_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE,
                            canvasW_, canvasH_, presentFilter_) ||
        !createRenderTarget(aboveTex_, aboveFbo_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE,
                            canvasW_, canvasH_, presentFilter_)) {
        return false;
    }

    bool wetCreated = false;
    if (tryHalfFloat) {
        wetCreated = createRenderTarget(wetTex_, wetFbo_, GL_R16F, GL_RED, GL_HALF_FLOAT,
                                        canvasW_, canvasH_, presentFilter_);
        caps_.halfFloatRenderable = wetCreated;
    }
    if (!wetCreated) {
        caps_.halfFloatRenderable = false;
        if (!createRenderTarget(wetTex_, wetFbo_, GL_R8, GL_RED, GL_UNSIGNED_BYTE,
                                canvasW_, canvasH_, presentFilter_)) {
            return false;
        }
    }

    auto createWorkTile = [](GLuint& tex) -> bool {
        glGenTextures(1, &tex);
        if (tex == 0) {
            return false;
        }
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kTileSize, kTileSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindTexture(GL_TEXTURE_2D, 0);
        return true;
    };
    if (!createWorkTile(workTileTex_) || !createWorkTile(pingPongTex_)) {
        return false;
    }

    const std::vector<std::uint8_t> grain = pixel_math::buildPaperGrainTexture();
    glGenTextures(1, &paperTex_);
    if (paperTex_ == 0) {
        return false;
    }
    glBindTexture(GL_TEXTURE_2D, paperTex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, kTileSize, kTileSize, 0, GL_RED, GL_UNSIGNED_BYTE, grain.data());
    glBindTexture(GL_TEXTURE_2D, 0);

    return true;
}

bool GlesRenderBackendImpl::ensureClipBaseTarget() noexcept {
    if (clipBaseTex_ != 0 && clipBaseFbo_ != 0) {
        return true;
    }
    ScopedFboViewport scoped;
    return createRenderTarget(clipBaseTex_, clipBaseFbo_, GL_R8, GL_RED, GL_UNSIGNED_BYTE,
                              canvasW_, canvasH_, presentFilter_);
}

bool GlesRenderBackendImpl::ensureWorkClipTile() noexcept {
    if (workClipTex_ != 0) {
        return true;
    }
    glGenTextures(1, &workClipTex_);
    if (workClipTex_ == 0) {
        return false;
    }
    glBindTexture(GL_TEXTURE_2D, workClipTex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, kTileSize, kTileSize, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

bool GlesRenderBackendImpl::ensureFinalTileTarget() noexcept {
    if (finalTileTex_ != 0 && finalTileFbo_ != 0) {
        return true;
    }
    ScopedFboViewport scoped;
    return createRenderTarget(finalTileTex_, finalTileFbo_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE,
                              kTileSize, kTileSize, GL_NEAREST);
}

bool GlesRenderBackendImpl::createPboRing() noexcept {
    pbo_.assign(static_cast<std::size_t>(pboRingSize_), 0u);
    pboInUse_.assign(static_cast<std::size_t>(pboRingSize_), false);
    glGenBuffers(pboRingSize_, pbo_.data());
    for (std::size_t i = 0; i < pbo_.size(); ++i) {
        if (pbo_[i] == 0) {
            return false;
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[i]);
        glBufferData(GL_PIXEL_PACK_BUFFER, static_cast<GLsizeiptr>(kTileBytes), nullptr, GL_STREAM_READ);
        pboInUse_[i] = false;
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    return true;
}

void GlesRenderBackendImpl::setReadbackRingSize(int slots) {
    pboRingSize_ = std::clamp(slots, kPboRingMin, kPboRingMax);
}

bool GlesRenderBackendImpl::init(int canvasW, int canvasH) {
    if (ready_) {
        release();
    }
    if (canvasW <= 0 || canvasH <= 0) {
        return false;
    }

    ScopedFboViewport scoped;
    canvasW_ = canvasW;
    canvasH_ = canvasH;

    if (!createTexturesAndFbos() || !createPrograms() || !createGeometry() || !createPboRing() ||
        !createGpuAtlas()) {
        release();
        return false;
    }

    style_ = StrokeStyle{};
    activeOpacity_ = 1.0f;
    activeClipped_ = false;
    finalMode_ = false;
    finalTx_ = 0;
    finalTy_ = 0;
    hasPrevDirectDab_ = false;
    ready_ = true;
    checkGlError("init");
    return true;
}

void GlesRenderBackendImpl::release() {
    for (auto& [ticket, entry] : readbacks_) {
        (void)ticket;
        if (entry.fence != nullptr) {
            glDeleteSync(entry.fence);
            entry.fence = nullptr;
        }
    }
    readbacks_.clear();
    pboQueue_.clear();
    deferred_.clear();
    for (std::size_t i = 0; i < pbo_.size(); ++i) {
        if (pbo_[i] != 0) {
            glDeleteBuffers(1, &pbo_[i]);
            pbo_[i] = 0;
        }
        pboInUse_[i] = false;
    }

    auto delFbo = [](GLuint& fbo) {
        if (fbo != 0) {
            glDeleteFramebuffers(1, &fbo);
            fbo = 0;
        }
    };
    auto delTex = [](GLuint& tex) {
        if (tex != 0) {
            glDeleteTextures(1, &tex);
            tex = 0;
        }
    };

    delFbo(belowFbo_);
    delFbo(activeFbo_);
    delFbo(atlasFbo_);
    delTex(atlasTex_);
    delFbo(swapFbo_);
    delTex(swapTex_);
    gpuSlots_ = 0;
    atlasCols_ = 0;
    delFbo(aboveFbo_);
    delFbo(wetFbo_);
    delFbo(wetColFbo_);
    delTex(wetColTex_);
    delFbo(cloneFbo_);
    delTex(cloneTex_);
    cloneSnapshotValid_ = false;
    cloneStroke_ = false;
    cloneTilesProvided_ = false;
    cloneTileFilled_.clear();
    for (auto& [id, entry] : tips_) {
        (void)id;
        delTex(entry.tex);   // l'alpha reste en RAM : renvoyé au premier tracé du prochain contexte
    }
    deleteRetiredTips();
    delFbo(clipBaseFbo_);
    delFbo(finalTileFbo_);
    freeGroupLevels(1);
    delFbo(activeSrcFbo_);
    delTex(activeSrcTex_);
    delTex(groupMaskTex_);
    freeMaskedLayer();
    groupDepth_ = 0;
    groupedActive_ = false;
    activeBlendMode_ = BlendMode::Normal;
    delFbo(selFbo_);
    delTex(selTex_);
    selActive_ = false;
    delFbo(veilFbo_);
    delTex(veilTex_);
    veilAlpha_ = 0.0f;
    veilXform_ = false;

    delTex(belowTex_);
    delTex(activeTex_);
    delTex(aboveTex_);
    delTex(wetTex_);
    delTex(clipBaseTex_);
    delTex(workTileTex_);
    delTex(pingPongTex_);
    delTex(commitPingTex_);
    commitPingW_ = 0;
    commitPingH_ = 0;
    delTex(workClipTex_);
    delTex(finalTileTex_);
    delTex(paperTex_);
    delTex(liftTex_);
    liftDrawn_ = false;
    clipScratch_.clear();
    clipScratch_.shrink_to_fit();

    if (instanceVbo_ != 0) {
        glDeleteBuffers(1, &instanceVbo_);
        instanceVbo_ = 0;
    }
    if (dabIndexVbo_ != 0) {
        glDeleteBuffers(1, &dabIndexVbo_);
        dabIndexVbo_ = 0;
    }
    if (quadVbo_ != 0) {
        glDeleteBuffers(1, &quadVbo_);
        quadVbo_ = 0;
    }
    if (vao_ != 0) {
        glDeleteVertexArrays(1, &vao_);
        vao_ = 0;
    }
    instanceCapacity_ = 0;

    destroyPrograms();

    canvasW_ = 0;
    canvasH_ = 0;
    caps_ = GlesCapabilities{};
    style_ = StrokeStyle{};
    activeOpacity_ = 1.0f;
    activeClipped_ = false;
    finalMode_ = false;
    finalTx_ = 0;
    finalTy_ = 0;
    hasPrevDirectDab_ = false;
    ready_ = false;
}

// clipped : tuile limitée à la toile (jamais découpée en haut ni à gauche). pixels : tuile entière.
void GlesRenderBackendImpl::uploadRgbaTile(GLuint tex, const CanvasRect& clipped, const std::uint8_t* pixels) noexcept {
    glBindTexture(GL_TEXTURE_2D, tex);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, kTileSize);
    glTexSubImage2D(GL_TEXTURE_2D, 0, clipped.x0, clipped.y0, clipped.x1 - clipped.x0, clipped.y1 - clipped.y0,
                    GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void GlesRenderBackendImpl::clearFboRect(GLuint fbo, const CanvasRect& r) noexcept {
    ScopedFboViewport scoped;
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glEnable(GL_SCISSOR_TEST);
    glScissor(r.x0, r.y0, r.x1 - r.x0, r.y1 - r.y0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
}

void GlesRenderBackendImpl::uploadActiveTile(int tx, int ty, const std::uint8_t* pixels) {
    if (!ready_) {
        return;
    }
    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }

    flushDeferredOverlapping(clipped);

    if (pixels == nullptr) {
        clearFboRect(activeFbo_, clipped);
    } else {
        uploadRgbaTile(activeTex_, clipped, pixels);
    }
    checkGlError("uploadActiveTile");
}

void GlesRenderBackendImpl::bindSelection(GLint hasLoc, GLint texLoc) noexcept {
    const bool on = selActive_ && selTex_ != 0;
    glUniform1i(hasLoc, on ? 1 : 0);
    if (on) {
        glUniform1i(texLoc, 7);
        glActiveTexture(GL_TEXTURE7);
        glBindTexture(GL_TEXTURE_2D, selTex_);
        glActiveTexture(GL_TEXTURE0);
    }
}

void GlesRenderBackendImpl::unbindSelection() noexcept {
    if (selActive_ && selTex_ != 0) {
        glActiveTexture(GL_TEXTURE7);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE0);
    }
}

void GlesRenderBackendImpl::setSelectionActive(bool active) {
    if (!ready_) {
        return;
    }
    if (active && selTex_ == 0) {
        // Tuiles jamais fournies = couverture 0 : la texture démarre vide.
        ScopedFboViewport scoped;
        if (!createRenderTarget(selTex_, selFbo_, GL_R8, GL_RED, GL_UNSIGNED_BYTE, canvasW_, canvasH_, GL_NEAREST)) {
            selTex_ = 0;
            selFbo_ = 0;
            selActive_ = false;
            return;
        }
    } else if (active && !selActive_) {
        // Une tuile non fournie compte pour 0 : effacer la couverture de la sélection précédente.
        ScopedFboViewport scoped;
        clearFboZero(selFbo_);
    }
    selActive_ = active;
    checkGlError("setSelectionActive");
}

void GlesRenderBackendImpl::setSelectionTile(int tx, int ty, const std::uint8_t* cov) {
    if (!ready_ || !selActive_ || selTex_ == 0) {
        return;
    }
    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }
    const int copyW = clipped.x1 - clipped.x0;
    const int copyH = clipped.y1 - clipped.y0;
    const int localX = clipped.x0 - baseX;
    const int localY = clipped.y0 - baseY;
    clipScratch_.assign(static_cast<std::size_t>(copyW) * static_cast<std::size_t>(copyH), 0);
    if (cov != nullptr) {
        for (int row = 0; row < copyH; ++row) {
            std::memcpy(clipScratch_.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(copyW),
                        cov + static_cast<std::size_t>(localY + row) * static_cast<std::size_t>(kTileSize) +
                            static_cast<std::size_t>(localX),
                        static_cast<std::size_t>(copyW));
        }
    }
    glBindTexture(GL_TEXTURE_2D, selTex_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, clipped.x0, clipped.y0, copyW, copyH,
                    GL_RED, GL_UNSIGNED_BYTE, clipScratch_.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    checkGlError("setSelectionTile");
}

void GlesRenderBackendImpl::setSelectionVeil(float alpha) {
    if (!ready_) {
        return;
    }
    if (!(alpha > 0.0f)) {   // inclut NaN
        if (veilTex_ != 0) {
            glDeleteFramebuffers(1, &veilFbo_);
            glDeleteTextures(1, &veilTex_);
            veilFbo_ = 0;
            veilTex_ = 0;
        }
        veilAlpha_ = 0.0f;
        veilXform_ = false;
        return;
    }
    if (veilTex_ == 0) {
        // Tuiles jamais fournies = couverture 0 : tout est voilé tant que le moteur n'a rien envoyé.
        ScopedFboViewport scoped;
        if (!createRenderTarget(veilTex_, veilFbo_, GL_R8, GL_RED, GL_UNSIGNED_BYTE, canvasW_, canvasH_, GL_NEAREST)) {
            veilTex_ = 0;
            veilFbo_ = 0;
            veilAlpha_ = 0.0f;
            return;
        }
    }
    veilAlpha_ = std::min(alpha, 1.0f);
    checkGlError("setSelectionVeil");
}

void GlesRenderBackendImpl::setVeilTile(int tx, int ty, const std::uint8_t* cov) {
    if (!ready_ || veilTex_ == 0) {
        return;
    }
    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }
    const int copyW = clipped.x1 - clipped.x0;
    const int copyH = clipped.y1 - clipped.y0;
    const int localX = clipped.x0 - baseX;
    const int localY = clipped.y0 - baseY;
    clipScratch_.assign(static_cast<std::size_t>(copyW) * static_cast<std::size_t>(copyH), 0);
    if (cov != nullptr) {
        for (int row = 0; row < copyH; ++row) {
            std::memcpy(clipScratch_.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(copyW),
                        cov + static_cast<std::size_t>(localY + row) * static_cast<std::size_t>(kTileSize) +
                            static_cast<std::size_t>(localX),
                        static_cast<std::size_t>(copyW));
        }
    }
    glBindTexture(GL_TEXTURE_2D, veilTex_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, clipped.x0, clipped.y0, copyW, copyH,
                    GL_RED, GL_UNSIGNED_BYTE, clipScratch_.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    checkGlError("setVeilTile");
}

void GlesRenderBackendImpl::setVeilTransform(const float m[6]) {
    if (m == nullptr) {
        veilXform_ = false;
        return;
    }
    const double a = m[0], b = m[1], c = m[2], d = m[3], tx = m[4], ty = m[5];
    const double det = a * d - b * c;
    if (!std::isfinite(det) || std::abs(det) < 1e-12) {
        // Matrice non inversible : le contenu est masqué, donc rien n'est « dans » la sélection.
        veilInv_[0] = veilInv_[1] = veilInv_[2] = veilInv_[3] = 0.0f;
        veilInv_[4] = veilInv_[5] = -1.0e6f;
        veilXform_ = true;
        return;
    }
    const double ia = d / det, ib = -b / det, ic = -c / det, id = a / det;
    veilInv_[0] = static_cast<float>(ia);
    veilInv_[1] = static_cast<float>(ib);
    veilInv_[2] = static_cast<float>(ic);
    veilInv_[3] = static_cast<float>(id);
    veilInv_[4] = static_cast<float>(-(ia * tx + ic * ty));
    veilInv_[5] = static_cast<float>(-(ib * tx + id * ty));
    veilXform_ = true;
}

void GlesRenderBackendImpl::beginStroke(const StrokeStyle& style) {
    style_ = style;
    hasPrevDirectDab_ = false;
    strokeDabCounter_ = 0;
    if (!ready_) {
        return;
    }
    ScopedFboViewport scoped;
    clearFboZero(wetFbo_);
    if (wetColFbo_ != 0) {
        clearFboZero(wetColFbo_);
    }
    cloneStroke_ = cloneActive_ && cloneBrush_ && !style.erase;
    cloneSnapshotValid_ = false;
    if (cloneStroke_) {
        if (!cloneAligned_) {
            cloneOffsetSet_ = false;
        }
        cloneSnapshotValid_ = ensureCloneTexture();
        if (cloneSnapshotValid_ && cloneTilesProvided_) {
            if (cloneTileFilled_.empty()) {
                clearFboZero(cloneFbo_);   // source entièrement vide : aucune tuile envoyée
            }
        } else if (cloneSnapshotValid_) {
            glBindFramebuffer(GL_READ_FRAMEBUFFER, activeFbo_);
            glBindTexture(GL_TEXTURE_2D, cloneTex_);
            glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, canvasW_, canvasH_);
            glBindTexture(GL_TEXTURE_2D, 0);
        }
    }
    checkGlError("beginStroke");
}

void GlesRenderBackendImpl::setExtendedBrushDynamics(const BrushParams& params, std::uint64_t seed) {
    const BrushParams amp = colourAmplitudes(params);
    jitterAmp_[0] = std::clamp(amp.hueJitter, 0.0f, 1.0f);
    jitterAmp_[1] = std::clamp(amp.satJitter, 0.0f, 1.0f);
    jitterAmp_[2] = std::clamp(amp.lightJitter, 0.0f, 1.0f);
    colourJitter_ = jitterAmp_[0] > 0.0f || jitterAmp_[1] > 0.0f || jitterAmp_[2] > 0.0f;
    dualGrain_ = std::clamp(params.dualGrain, 0.0f, 1.0f);
    dualGrainScale_ = std::clamp(params.dualGrainScale, 0.25f, 8.0f);
    if (!colourJitter_ && ready_) {
        freeWetColour();
    }
    bitmapTipId_ = params.bitmapTipId;
    contourNoise_ = std::clamp(params.contourNoise, 0.0f, 1.0f);
    dualTipShape_ = params.dualTipShape;
    dualTipScale_ = std::clamp(params.dualTipScale, 0.1f, 4.0f);
    dualTipStrength_ = std::clamp(params.dualTipStrength, 0.0f, 1.0f);
    strokeSeed16_ = static_cast<std::uint32_t>(seed & 0xFFFFu);
}

bool GlesRenderBackendImpl::registerBitmapTip(std::int32_t id, const std::uint8_t* alpha, int w, int h) {
    if (id < 0) {
        return false;
    }
    pixel_math::BitmapTip tip = pixel_math::makeBitmapTip(alpha, w, h);
    if (tip.alpha.empty()) {
        return false;
    }
    unregisterBitmapTip(id);
    tips_[id].tip = std::move(tip);
    return true;
}

void GlesRenderBackendImpl::setTipMipmaps(bool enabled) {
    if (enabled == tipMipmaps_) {
        return;
    }
    tipMipmaps_ = enabled;
    for (auto& [id, entry] : tips_) {
        (void)id;
        if (entry.tex != 0) {
            retiredTips_.push_back(entry.tex);
            entry.tex = 0; // recréée au prochain tracé
        }
    }
}

// L'enregistrement peut se faire sans contexte GL (avant init) : les textures ne sont touchées qu'au tracé.
void GlesRenderBackendImpl::unregisterBitmapTip(std::int32_t id) {
    const auto it = tips_.find(id);
    if (it == tips_.end()) {
        return;
    }
    if (it->second.tex != 0) {
        retiredTips_.push_back(it->second.tex);
    }
    tips_.erase(it);
}

void GlesRenderBackendImpl::clearBitmapTips() {
    for (const auto& [id, entry] : tips_) {
        (void)id;
        if (entry.tex != 0) {
            retiredTips_.push_back(entry.tex);
        }
    }
    tips_.clear();
}

void GlesRenderBackendImpl::deleteRetiredTips() noexcept {
    if (!retiredTips_.empty()) {
        glDeleteTextures(static_cast<GLsizei>(retiredTips_.size()), retiredTips_.data());
        retiredTips_.clear();
    }
}

GLuint GlesRenderBackendImpl::tipTexture(std::int32_t id) noexcept {
    deleteRetiredTips();
    const auto it = tips_.find(id);
    if (it == tips_.end()) {
        return 0;
    }
    it->second.lastUse = ++tipUseSeq_;
    if (it->second.tex != 0) {
        return it->second.tex;
    }
    int live = 0;
    TipEntry* oldest = nullptr;
    for (auto& [otherId, entry] : tips_) {
        (void)otherId;
        if (entry.tex != 0) {
            ++live;
            if (oldest == nullptr || entry.lastUse < oldest->lastUse) {
                oldest = &entry;
            }
        }
    }
    if (live >= kMaxTipTextures) {
        glDeleteTextures(1, &oldest->tex);
        oldest->tex = 0;
    }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, tipMipmaps_ ? GL_LINEAR_MIPMAP_NEAREST : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    const pixel_math::BitmapTip& tip = it->second.tip;
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, tip.w, tip.h, 0, GL_RED, GL_UNSIGNED_BYTE, tip.alpha.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (tipMipmaps_) {
        glGenerateMipmap(GL_TEXTURE_2D);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    it->second.tex = tex;
    return tex;
}

void GlesRenderBackendImpl::applyDynamics(const DynamicsLocs& locs, int tipUnit) noexcept {
    const GLenum unit = static_cast<GLenum>(GL_TEXTURE0 + tipUnit);
    glActiveTexture(unit);
    const GLuint tex = tipTexture(bitmapTipId_);
    glBindTexture(GL_TEXTURE_2D, tex);
    glActiveTexture(GL_TEXTURE0);
    glUniform1i(locs.tipTex, tipUnit);
    glUniform1i(locs.hasTip, tex != 0 ? 1 : 0);
    glUniform1ui(locs.seed16, strokeSeed16_);
    glUniform1f(locs.contourNoise, contourNoise_);
    glUniform1i(locs.dualShape, dualTipOn() ? dualTipShape_ : -1);
    glUniform1f(locs.dualScale, dualTipScale_);
    glUniform1f(locs.dualStrength, dualTipStrength_);
    glUniform1i(locs.tipMip, tipMipmaps_ ? 1 : 0);
    glUniform1f(locs.dualGrain, dualGrain_);
    glUniform1f(locs.dualGrainScale, dualGrainScale_);
}

void GlesRenderBackendImpl::setCloneSource(float srcX, float srcY, int, bool aligned) {
    cloneActive_ = true;
    cloneSrcX_ = srcX;
    cloneSrcY_ = srcY;
    cloneAligned_ = aligned;
    cloneOffsetSet_ = false;
}

void GlesRenderBackendImpl::clearCloneSource() {
    cloneActive_ = false;
    cloneStroke_ = false;
    cloneOffsetSet_ = false;
    clearCloneSourceTiles();
}

void GlesRenderBackendImpl::setCloneSourceTile(int tx, int ty, const std::uint8_t* pixels) {
    if (!ready_ || tx < 0 || ty < 0) {
        return;
    }
    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }
    cloneTilesProvided_ = true;
    const int tilesX = (canvasW_ + kTileSize - 1) / kTileSize;
    const int tilesY = (canvasH_ + kTileSize - 1) / kTileSize;
    const std::size_t idx = static_cast<std::size_t>(ty) * static_cast<std::size_t>(tilesX) + static_cast<std::size_t>(tx);
    if (pixels == nullptr) {
        if (!cloneTileFilled_.empty() && cloneTileFilled_[idx]) {
            clearFboRect(cloneFbo_, clipped);
            cloneTileFilled_[idx] = false;
        }
        return;
    }
    if (!ensureCloneTexture()) {
        return;
    }
    if (cloneTileFilled_.empty()) {
        // Première tuile de cette source : la texture peut encore porter la précédente.
        ScopedFboViewport scoped;
        clearFboZero(cloneFbo_);
        cloneTileFilled_.assign(static_cast<std::size_t>(tilesX) * static_cast<std::size_t>(tilesY), false);
    }
    uploadRgbaTile(cloneTex_, clipped, pixels);
    cloneTileFilled_[idx] = true;
    checkGlError("setCloneSourceTile");
}

void GlesRenderBackendImpl::clearCloneSourceTiles() {
    cloneTilesProvided_ = false;
    cloneTileFilled_.clear();
    // Source encore active : la texture resservira au prochain trait (le moteur renvoie les tuiles à chaque trait).
    if (ready_ && !cloneActive_) {
        freeCloneSnapshot();
    }
}

bool GlesRenderBackendImpl::ensureCloneTexture() noexcept {
    if (cloneTex_ != 0) {
        return true;
    }
    ScopedFboViewport scoped;
    if (!createRenderTarget(cloneTex_, cloneFbo_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, canvasW_, canvasH_,
                            GL_NEAREST)) {
        cloneTex_ = 0;
        cloneFbo_ = 0;
        return false;
    }
    return true;
}

void GlesRenderBackendImpl::latchCloneOffset(const Dab& first) noexcept {
    if (!cloneOffsetSet_) {
        cloneOffsetX_ = cloneSrcX_ - first.x;
        cloneOffsetY_ = cloneSrcY_ - first.y;
        cloneOffsetSet_ = true;
    }
}

void GlesRenderBackendImpl::applyClone(const CloneLocs& locs, int unit, float offsetX, float offsetY) const noexcept {
    glUniform1i(locs.tex, unit);
    glUniform2f(locs.offset, offsetX, offsetY);
    glUniform2i(locs.wrap, wrapX() ? 1 : 0, wrapY() ? 1 : 0);
    glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
    glBindTexture(GL_TEXTURE_2D, cloneTex_);
    glActiveTexture(GL_TEXTURE0);
}

int GlesRenderBackendImpl::strokeSource() const noexcept {
    if (cloneStroke_) {
        return 2;
    }
    return (colourJitter_ && !style_.erase && wetColTex_ != 0) ? 1 : 0;
}

void GlesRenderBackendImpl::bindStrokeSource(const StrokeSourceLocs& locs, int unit) noexcept {
    const int source = strokeSource();
    glUniform1i(locs.source, source);
    glUniform1i(locs.wetColTex, unit);   // les deux échantillonneurs partagent l'unité : un seul est lu
    glUniform1i(locs.clone.tex, unit);
    if (source == 2) {
        applyClone(locs.clone, unit, cloneOffsetX_, cloneOffsetY_);
    } else if (source == 1) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glBindTexture(GL_TEXTURE_2D, wetColTex_);
        glActiveTexture(GL_TEXTURE0);
    }
}

// Dépose chaque tampon directement dans le calque actif, l'un après l'autre (le masque humide doit être vide).
void GlesRenderBackendImpl::stampClone(const Dab* dabs, int n) {
    if (!ready_ || !cloneActive_ || !cloneBrush_ || dabs == nullptr || n <= 0) {
        return;
    }
    if (!cloneStroke_) {
        const std::uint32_t counter = strokeDabCounter_;
        beginStroke(style_);
        strokeDabCounter_ = counter;
    }
    const float grain = style_.grainStrength;
    style_.grainStrength = 0.0f;
    for (int i = 0; i < n; ++i) {
        stampWet(&dabs[i], 1);
        const float reach = dabBoundsRadius(dabs[i]) + 1.0f;
        CanvasRect r{static_cast<int>(std::floor(dabs[i].x - reach)), static_cast<int>(std::floor(dabs[i].y - reach)),
                     static_cast<int>(std::ceil(dabs[i].x + reach)), static_cast<int>(std::ceil(dabs[i].y + reach))};
        if (wrapX()) {
            r.x0 = 0;
            r.x1 = canvasW_;
        }
        if (wrapY()) {
            r.y0 = 0;
            r.y1 = canvasH_;
        }
        commitWet(r);
    }
    style_.grainStrength = grain;
}

void GlesRenderBackendImpl::freeWetColour() noexcept {
    if (wetColFbo_ != 0) {
        glDeleteFramebuffers(1, &wetColFbo_);
        wetColFbo_ = 0;
    }
    if (wetColTex_ != 0) {
        glDeleteTextures(1, &wetColTex_);
        wetColTex_ = 0;
    }
}

void GlesRenderBackendImpl::freeCloneSnapshot() noexcept {
    if (cloneFbo_ != 0) {
        glDeleteFramebuffers(1, &cloneFbo_);
        cloneFbo_ = 0;
    }
    if (cloneTex_ != 0) {
        glDeleteTextures(1, &cloneTex_);
        cloneTex_ = 0;
    }
    cloneSnapshotValid_ = false;
    cloneTileFilled_.clear();
}

bool GlesRenderBackendImpl::ensureWetColour() noexcept {
    if (wetColTex_ != 0) {
        return true;
    }
    bool created = false;
    if (caps_.halfFloatRenderable) {
        created = createRenderTarget(wetColTex_, wetColFbo_, GL_RGBA16F, GL_RGBA, GL_HALF_FLOAT,
                                     canvasW_, canvasH_, GL_NEAREST);
    }
    if (!created) {
        created = createRenderTarget(wetColTex_, wetColFbo_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE,
                                     canvasW_, canvasH_, GL_NEAREST);
    }
    if (!created) {
        wetColTex_ = 0;
        wetColFbo_ = 0;
    }
    return created;
}

int GlesRenderBackendImpl::uploadDabs(const Dab* dabs, int n, bool withIndex, std::uint32_t firstIndex,
                                      bool provisional) noexcept {
    dabIndexScratch_.clear();
    if (tileMode_ != 0) {
        // Une copie par passage de bord, à la suite de l'original : l'ordre de dépôt reste celui du trait.
        dabScratch_.clear();
        for (int i = 0; i < n; ++i) {
            pixel_math::appendWrappedDabs(dabs[i], provisional ? 0u : firstIndex + static_cast<std::uint32_t>(i),
                                          canvasW_, canvasH_, tileMode_, dabScratch_, dabIndexScratch_);
        }
        dabs = dabScratch_.data();
        n = static_cast<int>(dabScratch_.size());
    } else if (withIndex) {
        for (int i = 0; i < n; ++i) {
            dabIndexScratch_.push_back(provisional ? 0u : firstIndex + static_cast<std::uint32_t>(i));
        }
    }
    if (n <= 0) {
        return 0;
    }
    const std::size_t count = static_cast<std::size_t>(n);
    glBindBuffer(GL_ARRAY_BUFFER, instanceVbo_);
    if (count > instanceCapacity_) {
        instanceCapacity_ = count;
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(instanceCapacity_ * sizeof(Dab)),
                     dabs, GL_DYNAMIC_DRAW);
    } else {
        glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(count * sizeof(Dab)), dabs);
    }
    if (withIndex) {
        glBindBuffer(GL_ARRAY_BUFFER, dabIndexVbo_);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(count * sizeof(std::uint32_t)), dabIndexScratch_.data(),
                     GL_STREAM_DRAW);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return n;
}

// VAO déjà lié.
void GlesRenderBackendImpl::drawDabs(int n, bool withIndex) noexcept {
    if (withIndex) {
        glEnableVertexAttribArray(5);
    }
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, n);
    if (withIndex) {
        glDisableVertexAttribArray(5);
    }
}

void GlesRenderBackendImpl::stampWet(const Dab* dabs, int n) {
    if (!ready_ || dabs == nullptr || n <= 0) {
        return;
    }
    if (cloneStroke_) {
        latchCloneOffset(dabs[0]);
    }
    const std::uint32_t firstIndex = strokeDabCounter_;
    strokeDabCounter_ += static_cast<std::uint32_t>(n);
    ScopedFboViewport scoped;
    // Couleur propre à chaque tampon : seulement hors gomme, et si la texture de couleur a pu être allouée
    // (avant de lier les cibles : la création change le FBO courant et le masque de couleur).
    const bool jitter = colourJitter_ && !style_.erase && ensureWetColour();

    const bool extended = useExtendedPrograms();
    const int instances = uploadDabs(dabs, n, extended, firstIndex, false);
    if (instances == 0) {
        return;
    }
    const StampProgram& p = extended ? stampWetExt_ : stampWet_;

    glBindFramebuffer(GL_FRAMEBUFFER, wetFbo_);
    glViewport(0, 0, canvasW_, canvasH_);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER);
    glColorMask(GL_TRUE, GL_FALSE, GL_FALSE, GL_FALSE);

    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);

    glUseProgram(p.prog);
    glUniform2f(p.canvasSize, static_cast<float>(canvasW_), static_cast<float>(canvasH_));
    glUniform1f(p.hardness, style_.hardness);
    glUniform1f(p.grainStrength, std::max(0.0f, style_.grainStrength));
    glUniform1i(p.colourPass, 0);
    float base[3]{};
    unpackColorRgb(style_.rgba, base);
    glUniform1i(p.jitterOn, jitter ? 1 : 0);
    glUniform3fv(p.baseColour, 1, base);
    glUniform3fv(p.jitterAmp, 1, jitterAmp_);

    if (extended) {
        applyDynamics(p.dyn, 1);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, paperTex_);
    glUniform1i(p.paperTex, 0);

    glBindVertexArray(vao_);
    drawDabs(instances, extended);
    if (jitter) {
        // Seconde passe : mêmes tampons, même couverture, vers la texture de couleur. RVB' = RVB + couleur × c × (1 − A),
        // A' = c + A × (1 − c) : équivalent au mélange par part du nouveau dépôt du rendu CPU.
        glBindFramebuffer(GL_FRAMEBUFFER, wetColFbo_);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glBlendFuncSeparate(GL_ONE_MINUS_DST_ALPHA, GL_ONE, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        glUniform1i(p.colourPass, 1);
        drawDabs(instances, extended);
        glUniform1i(p.colourPass, 0);
    }
    glBindVertexArray(0);

    if (extended) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE0);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    checkGlError("stampWet");
}

void GlesRenderBackendImpl::clearWet(const CanvasRect& r) {
    if (!ready_) {
        return;
    }
    const CanvasRect clipped = clipToCanvas(r);
    if (clipped.empty()) {
        return;
    }
    ScopedFboViewport scoped;
    glBindFramebuffer(GL_FRAMEBUFFER, wetFbo_);
    glEnable(GL_SCISSOR_TEST);
    glScissor(clipped.x0, clipped.y0, clipped.x1 - clipped.x0, clipped.y1 - clipped.y0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (wetColFbo_ != 0) {
        glBindFramebuffer(GL_FRAMEBUFFER, wetColFbo_);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glDisable(GL_SCISSOR_TEST);
    checkGlError("clearWet");
}

void GlesRenderBackendImpl::commitWet(const CanvasRect& r) {
    if (!ready_) {
        return;
    }
    const CanvasRect clipped = clipToCanvas(r);
    if (clipped.empty()) {
        return;
    }
    // Gomme verrouillée en alpha : sans effet sur l'alpha (ni sur le RVB prémultiplié).
    if ((style_.erase && style_.alphaLock) || cloneSourceMissing()) {
        clearWet(clipped);
        checkGlError("commitWet");
        return;
    }
    flushDeferredOverlapping(clipped);

    const int rw = clipped.x1 - clipped.x0;
    const int rh = clipped.y1 - clipped.y0;
    const float fw = static_cast<float>(canvasW_);
    const float fh = static_cast<float>(canvasH_);
    float color[3]{};
    unpackColorRgb(style_.rgba, color);
    const float opacity = std::clamp(style_.opacity, 0.0f, 1.0f);
    const bool useClone = strokeSource() == 2;
    const bool useJitter = strokeSource() == 1;

    // Le clonage prime sur le pigment, comme dans le rendu CPU.
    if (pigmentMode() != 0 && !useClone) {
        ScopedFboViewport scoped;
        if (commitPingTex_ == 0) {
            commitPingW_ = std::min(kCommitChunk, canvasW_);
            commitPingH_ = std::min(kCommitChunk, canvasH_);
            glGenTextures(1, &commitPingTex_);
            glBindTexture(GL_TEXTURE_2D, commitPingTex_);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, commitPingW_, commitPingH_, 0, GL_RGBA,
                         GL_UNSIGNED_BYTE, nullptr);
            glBindTexture(GL_TEXTURE_2D, 0);
        }
        for (int y0 = clipped.y0; y0 < clipped.y1; y0 += commitPingH_) {
            const int subH = std::min(commitPingH_, clipped.y1 - y0);
            for (int x0 = clipped.x0; x0 < clipped.x1; x0 += commitPingW_) {
                const int subW = std::min(commitPingW_, clipped.x1 - x0);

                // Ping-pong de la sous-zone pour lire le dessous en linéaire Kubelka-Munk.
                glBindFramebuffer(GL_READ_FRAMEBUFFER, activeFbo_);
                glBindTexture(GL_TEXTURE_2D, commitPingTex_);
                glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x0, y0, subW, subH);
                glBindTexture(GL_TEXTURE_2D, 0);

                glBindFramebuffer(GL_FRAMEBUFFER, activeFbo_);
                glViewport(0, 0, canvasW_, canvasH_);
                glDisable(GL_SCISSOR_TEST);
                glDisable(GL_CULL_FACE);
                glDisable(GL_DITHER);
                glDisable(GL_BLEND);
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

                glUseProgram(commitWetPigmentProg_);
                glUniform4f(commitPigDstRectLoc_, static_cast<float>(x0), static_cast<float>(y0),
                            static_cast<float>(subW), static_cast<float>(subH));
                glUniform2f(commitPigCanvasSizeLoc_, fw, fh);
                glUniform4f(commitPigUvRectLoc_, static_cast<float>(x0) / fw,
                            static_cast<float>(y0) / fh,
                            static_cast<float>(subW) / fw, static_cast<float>(subH) / fh);
                glUniform2i(commitPigDstOriginLoc_, x0, y0);
                glUniform3fv(commitPigColorLoc_, 1, color);
                glUniform1f(commitPigOpacityLoc_, opacity);
                glUniform1i(commitPigAlphaLockLoc_, style_.alphaLock ? 1 : 0);
                glUniform1i(commitPigSpectralLoc_, style_.spectral ? 1 : 0);
                bindSelection(commitPigHasSelLoc_, commitPigSelTexLoc_);

                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, wetTex_);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
                glUniform1i(commitPigWetTexLoc_, 0);
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, commitPingTex_);
                glUniform1i(commitPigDstTexLoc_, 1);
                glUniform1i(commitPigHasColLoc_, useJitter ? 1 : 0);
                if (useJitter) {
                    glActiveTexture(GL_TEXTURE2);
                    glBindTexture(GL_TEXTURE_2D, wetColTex_);
                    glUniform1i(commitPigColTexLoc_, 2);
                    glActiveTexture(GL_TEXTURE1);
                }

                glBindVertexArray(vao_);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                glBindVertexArray(0);

                if (useJitter) {
                    glActiveTexture(GL_TEXTURE2);
                    glBindTexture(GL_TEXTURE_2D, 0);
                }
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, 0);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, 0);
                unbindSelection();
            }
        }
        clearWet(clipped);
        checkGlError("commitWet");
        return;
    }

    {
        ScopedFboViewport scoped;
        glBindFramebuffer(GL_FRAMEBUFFER, activeFbo_);
        glViewport(0, 0, canvasW_, canvasH_);
        glEnable(GL_SCISSOR_TEST);
        glScissor(clipped.x0, clipped.y0, rw, rh);
        glDisable(GL_CULL_FACE);
        glDisable(GL_DITHER);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        if (style_.erase) {
            glBlendFunc(GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
        } else if (style_.alphaLock) {
            glBlendFuncSeparate(GL_DST_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
        } else {
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        }

        glUseProgram(commitWetProg_);
        glUniform4f(commitWetDstRectLoc_, static_cast<float>(clipped.x0),
                    static_cast<float>(clipped.y0), static_cast<float>(rw), static_cast<float>(rh));
        glUniform2f(commitWetCanvasSizeLoc_, fw, fh);
        glUniform4f(commitWetUvRectLoc_, static_cast<float>(clipped.x0) / fw,
                    static_cast<float>(clipped.y0) / fh,
                    static_cast<float>(rw) / fw, static_cast<float>(rh) / fh);

        glUniform3fv(commitWetColorLoc_, 1, color);
        glUniform1f(commitWetOpacityLoc_, opacity);
        glUniform1i(commitWetEraseLoc_, eraseMode());
        if (style_.grainLift) {
            glActiveTexture(GL_TEXTURE4);
            glBindTexture(GL_TEXTURE_2D, paperTex_);
            glActiveTexture(GL_TEXTURE0);
        }
        glUniform1i(commitWetPaperLoc_, 4);
        bindSelection(commitWetHasSelLoc_, commitWetSelTexLoc_);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, wetTex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glUniform1i(commitWetTexLoc_, 0);
        glUniform1i(commitWetCloneLoc_, useClone ? 1 : 0);
        glUniform1i(commitWetHasColLoc_, useJitter ? 1 : 0);
        if (useClone) {
            applyClone(commitWetCloneLocs_, 2, cloneOffsetX_, cloneOffsetY_);
        } else if (useJitter) {
            glActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D, wetColTex_);
            glUniform1i(commitWetColTexLoc_, 2);
            glActiveTexture(GL_TEXTURE0);
        }

        glBindVertexArray(vao_);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glBindVertexArray(0);

        if (useClone || useJitter) {
            glActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D, 0);
            glActiveTexture(GL_TEXTURE0);
        }
        glBindTexture(GL_TEXTURE_2D, 0);
        unbindSelection();
        glDisable(GL_BLEND);
        glDisable(GL_SCISSOR_TEST);
    }

    clearWet(clipped);
    checkGlError("commitWet");
}

void GlesRenderBackendImpl::completeEntryToCpu(ReadbackEntry& entry) noexcept {
    if (entry.readyInCpu || entry.pboSlot < 0) {
        return;
    }
    if (entry.fence != nullptr) {
        glClientWaitSync(entry.fence, GL_SYNC_FLUSH_COMMANDS_BIT, GL_TIMEOUT_IGNORED);
        glDeleteSync(entry.fence);
        entry.fence = nullptr;
    }
    entry.cpuPixels.resize(kTileBytes);
    if (entry.readBytes > 0) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[static_cast<std::size_t>(entry.pboSlot)]);
        const void* mapped = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0,
                                              static_cast<GLsizeiptr>(entry.readBytes),
                                              GL_MAP_READ_BIT);
        if (mapped != nullptr) {
            unpackTileRows(static_cast<const std::uint8_t*>(mapped),
                           entry.copyW, entry.copyH, entry.localX, entry.localY,
                           entry.cpuPixels.data());
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        } else {
            std::memset(entry.cpuPixels.data(), 0, kTileBytes);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    } else {
        std::memset(entry.cpuPixels.data(), 0, kTileBytes);
    }
    pboInUse_[static_cast<std::size_t>(entry.pboSlot)] = false;
    entry.pboSlot = -1;
    entry.readyInCpu = true;
}

int GlesRenderBackendImpl::findFreePboSlot() const noexcept {
    for (std::size_t i = 0; i < pboInUse_.size(); ++i) {
        if (!pboInUse_[i]) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int GlesRenderBackendImpl::acquireFreePboSlot() noexcept {
    const int free = findFreePboSlot();
    if (free >= 0) {
        return free;
    }
    // Anneau plein : on attend la plus ancienne relecture encore sur PBO et on la transfère en RAM.
    while (!pboQueue_.empty()) {
        const ReadbackTicket oldest = pboQueue_.front();
        pboQueue_.pop_front();
        auto it = readbacks_.find(oldest);
        if (it != readbacks_.end() && !it->second.readyInCpu && it->second.pboSlot >= 0) {
            const int slot = it->second.pboSlot;
            completeEntryToCpu(it->second);
            return slot;
        }
    }
    return -1;
}

void GlesRenderBackendImpl::issueReadback(ReadbackEntry& entry, int slot) noexcept {
    const int baseX = entry.tileX * kTileSize;
    const int baseY = entry.tileY * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    entry.pboSlot = slot;
    entry.deferred = false;
    entry.copyW = clipped.x1 - clipped.x0;
    entry.copyH = clipped.y1 - clipped.y0;
    entry.localX = clipped.x0 - baseX;
    entry.localY = clipped.y0 - baseY;
    entry.readBytes = static_cast<std::size_t>(entry.copyW) *
                      static_cast<std::size_t>(entry.copyH) * kTileChannels;

    GLuint srcFbo = 0;
    int srcX = 0;
    int srcY = 0;
    readbackSource(entry, clipped, srcFbo, srcX, srcY);
    ScopedFboViewport scoped;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, srcFbo);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[static_cast<std::size_t>(slot)]);
    glReadPixels(srcX, srcY, entry.copyW, entry.copyH,
                 GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);

    entry.fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    pboInUse_[static_cast<std::size_t>(slot)] = true;
    pboQueue_.push_back(entry.ticket);
}

void GlesRenderBackendImpl::pruneStalePboQueue() noexcept {
    while (!pboQueue_.empty() && readbacks_.find(pboQueue_.front()) == readbacks_.end()) {
        pboQueue_.pop_front();
    }
}

void GlesRenderBackendImpl::pumpDeferred() noexcept {
    while (!deferred_.empty()) {
        const int slot = findFreePboSlot();
        if (slot < 0) {
            return;
        }
        const ReadbackTicket ticket = deferred_.front();
        deferred_.pop_front();
        auto it = readbacks_.find(ticket);
        if (it != readbacks_.end() && it->second.deferred) {
            issueReadback(it->second, slot);
        }
    }
    checkGlError("pumpDeferred");
}

void GlesRenderBackendImpl::flushDeferredOverlapping(const CanvasRect& r) noexcept {
    if (deferred_.empty() || r.empty()) {
        return;
    }
    // D'abord les emplacements libres, dans l'ordre : les relectures qui ne recoupent pas r partent aussi.
    pumpDeferred();
    // Le moteur relit strictement dans l'ordre des tickets : émettre une différée avant une plus ancienne pourrait
    // remplir l'anneau de tickets récents et bloquer sa file. On émet donc, dans l'ordre, toutes les différées
    // jusqu'à la dernière qui recoupe r.
    std::size_t lastOverlap = 0;
    bool anyOverlap = false;
    for (std::size_t i = 0; i < deferred_.size(); ++i) {
        auto it = readbacks_.find(deferred_[i]);
        if (it == readbacks_.end() || !it->second.deferred || it->second.atlasSlot >= 0) {
            continue;
        }
        const int baseX = it->second.tileX * kTileSize;
        const int baseY = it->second.tileY * kTileSize;
        if (r.x0 < baseX + kTileSize && r.x1 > baseX && r.y0 < baseY + kTileSize && r.y1 > baseY) {
            lastOverlap = i;
            anyOverlap = true;
        }
    }
    if (!anyOverlap) {
        return;
    }
    for (std::size_t i = 0; i <= lastOverlap; ++i) {
        const ReadbackTicket ticket = deferred_.front();
        deferred_.pop_front();
        auto it = readbacks_.find(ticket);
        if (it != readbacks_.end() && it->second.deferred) {
            issueOrReadNow(it->second);
        }
    }
    checkGlError("flushDeferredOverlapping");
}

void GlesRenderBackendImpl::readToCpuNow(ReadbackEntry& entry) noexcept {
    const int baseX = entry.tileX * kTileSize;
    const int baseY = entry.tileY * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    entry.deferred = false;
    entry.pboSlot = -1;
    entry.readyInCpu = true;
    entry.cpuPixels.resize(kTileBytes);
    if (clipped.empty()) {
        std::memset(entry.cpuPixels.data(), 0, kTileBytes);
        return;
    }
    const int copyW = clipped.x1 - clipped.x0;
    const int copyH = clipped.y1 - clipped.y0;
    std::vector<std::uint8_t> rows(static_cast<std::size_t>(copyW) * static_cast<std::size_t>(copyH) * kTileChannels);
    GLuint srcFbo = 0;
    int srcX = 0;
    int srcY = 0;
    readbackSource(entry, clipped, srcFbo, srcX, srcY);
    ScopedFboViewport scoped;
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, srcFbo);
    glReadPixels(srcX, srcY, copyW, copyH, GL_RGBA, GL_UNSIGNED_BYTE, rows.data());
    unpackTileRows(rows.data(), copyW, copyH, clipped.x0 - baseX, clipped.y0 - baseY, entry.cpuPixels.data());
    checkGlError("readToCpuNow");
}

void GlesRenderBackendImpl::issueOrReadNow(ReadbackEntry& entry) noexcept {
    const int slot = acquireFreePboSlot();
    if (slot >= 0) {
        issueReadback(entry, slot);
    } else {
        readToCpuNow(entry);
    }
}

void GlesRenderBackendImpl::flushDeferredForSlot(int slot) noexcept {
    if (deferred_.empty()) {
        return;
    }
    pumpDeferred();
    std::size_t last = 0;
    bool found = false;
    for (std::size_t i = 0; i < deferred_.size(); ++i) {
        auto it = readbacks_.find(deferred_[i]);
        if (it != readbacks_.end() && it->second.deferred && it->second.atlasSlot == slot) {
            last = i;
            found = true;
        }
    }
    if (!found) {
        return;
    }
    for (std::size_t i = 0; i <= last; ++i) {
        const ReadbackTicket ticket = deferred_.front();
        deferred_.pop_front();
        auto it = readbacks_.find(ticket);
        if (it != readbacks_.end() && it->second.deferred) {
            issueOrReadNow(it->second);
        }
    }
}

void GlesRenderBackendImpl::readbackSource(const ReadbackEntry& entry, const CanvasRect& clipped, GLuint& fbo,
                                           int& x, int& y) const noexcept {
    if (entry.atlasSlot >= 0) {
        fbo = atlasFbo_;
        atlasOrigin(entry.atlasSlot, x, y);
        x += clipped.x0 - entry.tileX * kTileSize;
        y += clipped.y0 - entry.tileY * kTileSize;
    } else {
        fbo = activeFbo_;
        x = clipped.x0;
        y = clipped.y0;
    }
}

bool GlesRenderBackendImpl::createGpuAtlas() noexcept {
    gpuSlots_ = 0;
    atlasCols_ = 0;
    if (gpuSlotsRequested_ <= 0) {
        return true;   // fonction non demandée : rien à créer
    }
    GLint maxTex = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
    const int maxCols = std::max(1, static_cast<int>(maxTex) / kTileSize);
    const int slots = std::min(gpuSlotsRequested_, maxCols * maxCols);
    int cols = 1;
    while (cols * cols < slots) {
        ++cols;
    }
    const int rows = (slots + cols - 1) / cols;
    if (!createRenderTarget(atlasTex_, atlasFbo_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE,
                            cols * kTileSize, rows * kTileSize, GL_NEAREST) ||
        !createRenderTarget(swapTex_, swapFbo_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, kTileSize, kTileSize,
                            GL_NEAREST)) {
        // Pas assez de mémoire graphique : l'historique reste sur le CPU, sans échec de l'init.
        if (atlasFbo_ != 0) { glDeleteFramebuffers(1, &atlasFbo_); atlasFbo_ = 0; }
        if (atlasTex_ != 0) { glDeleteTextures(1, &atlasTex_); atlasTex_ = 0; }
        for (int i = 0; i < 16 && glGetError() != GL_NO_ERROR; ++i) {
        }
        return true;
    }
    gpuSlots_ = slots;
    atlasCols_ = cols;
    return true;
}

void GlesRenderBackendImpl::atlasOrigin(int slot, int& x, int& y) const noexcept {
    const int cols = std::max(1, atlasCols_);
    x = (slot % cols) * kTileSize;
    y = (slot / cols) * kTileSize;
}

void GlesRenderBackendImpl::blitRegion(GLuint src, int sx, int sy, GLuint dst, int dx, int dy, int w,
                                       int h) noexcept {
    glBindFramebuffer(GL_READ_FRAMEBUFFER, src);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dst);
    glBlitFramebuffer(sx, sy, sx + w, sy + h, dx, dy, dx + w, dy + h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
}

void GlesRenderBackendImpl::gpuSnapshotTile(int slot, int tx, int ty) {
    if (!ready_ || slot < 0 || slot >= gpuSlots_) {
        return;
    }
    const CanvasRect clipped =
        clipToCanvas(CanvasRect{tx * kTileSize, ty * kTileSize, (tx + 1) * kTileSize, (ty + 1) * kTileSize});
    if (clipped.empty()) {
        return;
    }
    flushDeferredForSlot(slot);   // une relecture en attente de cet emplacement doit voir l'ancien contenu
    int ax = 0;
    int ay = 0;
    atlasOrigin(slot, ax, ay);
    ScopedFboViewport scoped;
    glDisable(GL_SCISSOR_TEST);
    blitRegion(activeFbo_, clipped.x0, clipped.y0, atlasFbo_, ax, ay, clipped.x1 - clipped.x0,
               clipped.y1 - clipped.y0);
    checkGlError("gpuSnapshotTile");
}

void GlesRenderBackendImpl::gpuSwapTile(int slot, int tx, int ty) {
    if (!ready_ || slot < 0 || slot >= gpuSlots_) {
        return;
    }
    const CanvasRect clipped =
        clipToCanvas(CanvasRect{tx * kTileSize, ty * kTileSize, (tx + 1) * kTileSize, (ty + 1) * kTileSize});
    if (clipped.empty()) {
        return;
    }
    flushDeferredOverlapping(clipped);   // écriture dans le calque actif
    flushDeferredForSlot(slot);          // écriture dans l'emplacement
    const int w = clipped.x1 - clipped.x0;
    const int h = clipped.y1 - clipped.y0;
    int ax = 0;
    int ay = 0;
    atlasOrigin(slot, ax, ay);
    ScopedFboViewport scoped;
    glDisable(GL_SCISSOR_TEST);
    blitRegion(activeFbo_, clipped.x0, clipped.y0, swapFbo_, 0, 0, w, h);
    blitRegion(atlasFbo_, ax, ay, activeFbo_, clipped.x0, clipped.y0, w, h);
    blitRegion(swapFbo_, 0, 0, atlasFbo_, ax, ay, w, h);
    checkGlError("gpuSwapTile");
}

ReadbackTicket GlesRenderBackendImpl::requestGpuSnapshotReadback(int slot, int tx, int ty) {
    if (!ready_ || slot < 0 || slot >= gpuSlots_) {
        return 0;
    }
    const CanvasRect clipped =
        clipToCanvas(CanvasRect{tx * kTileSize, ty * kTileSize, (tx + 1) * kTileSize, (ty + 1) * kTileSize});
    const ReadbackTicket ticket = nextTicket_++;
    ReadbackEntry entry;
    entry.ticket = ticket;
    entry.tileX = tx;
    entry.tileY = ty;
    entry.atlasSlot = slot;
    if (clipped.empty()) {
        entry.readyInCpu = true;
        readbacks_.emplace(ticket, std::move(entry));
        return ticket;
    }
    pumpDeferred();
    const int pbo = deferred_.empty() ? findFreePboSlot() : -1;
    if (pbo < 0) {
        entry.deferred = true;
        deferred_.push_back(ticket);
        readbacks_.emplace(ticket, std::move(entry));
        return ticket;
    }
    issueReadback(entry, pbo);
    readbacks_.emplace(ticket, std::move(entry));
    checkGlError("requestGpuSnapshotReadback");
    return ticket;
}

bool GlesRenderBackendImpl::readGpuSnapshotNow(int slot, int tx, int ty, std::uint8_t* out) {
    if (!ready_ || out == nullptr || slot < 0 || slot >= gpuSlots_) {
        return false;
    }
    ReadbackEntry entry;
    entry.tileX = tx;
    entry.tileY = ty;
    entry.atlasSlot = slot;
    readToCpuNow(entry);
    std::memcpy(out, entry.cpuPixels.data(), kTileBytes);
    return true;
}

ReadbackTicket GlesRenderBackendImpl::requestReadback(int tx, int ty) {
    if (!ready_) {
        return 0;
    }
    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    const ReadbackTicket ticket = nextTicket_++;

    ReadbackEntry entry;
    entry.ticket = ticket;
    entry.tileX = tx;
    entry.tileY = ty;
    if (clipped.empty()) {
        entry.readyInCpu = true;
        readbacks_.emplace(ticket, std::move(entry));
        return ticket;
    }

    // Jamais bloquant : sans emplacement libre (ou derrière des différées, pour garder l'ordre), on diffère.
    pumpDeferred();
    const int slot = deferred_.empty() ? findFreePboSlot() : -1;
    if (slot < 0) {
        entry.deferred = true;
        deferred_.push_back(ticket);
        readbacks_.emplace(ticket, std::move(entry));
        return ticket;
    }

    issueReadback(entry, slot);
    readbacks_.emplace(ticket, std::move(entry));

    checkGlError("requestReadback");
    return ticket;
}

void GlesRenderBackendImpl::pumpReadbacks() {
    if (!ready_) {
        return;
    }
    pumpDeferred();
}

void GlesRenderBackendImpl::waitOldestReadback() {
    if (!ready_) {
        return;
    }
    pumpDeferred();
    // Une seule attente : la plus ancienne relecture encore sur PBO (la tête de file du moteur, les émissions
    // restant dans l'ordre). Les différées ne sont pas forcées : elles partent à mesure que des emplacements se libèrent.
    while (!pboQueue_.empty()) {
        auto it = readbacks_.find(pboQueue_.front());
        if (it != readbacks_.end() && !it->second.readyInCpu && it->second.pboSlot >= 0) {
            completeEntryToCpu(it->second);
            break;
        }
        pboQueue_.pop_front();
    }
    pumpDeferred();
}

bool GlesRenderBackendImpl::pollReadback(ReadbackTicket t, std::uint8_t* out) {
    if (!ready_ || out == nullptr) {
        return false;
    }
    pumpDeferred();
    auto it = readbacks_.find(t);
    if (it == readbacks_.end()) {
        return false;
    }
    ReadbackEntry& entry = it->second;
    if (entry.deferred) {
        return false;
    }
    if (entry.readyInCpu) {
        if (entry.cpuPixels.size() == kTileBytes) {
            std::memcpy(out, entry.cpuPixels.data(), kTileBytes);
        } else {
            std::memset(out, 0, kTileBytes);
        }
        readbacks_.erase(it);
        pruneStalePboQueue();
        pumpDeferred();
        return true;
    }

    if (entry.fence != nullptr) {
        const GLenum waitRes = glClientWaitSync(entry.fence, GL_SYNC_FLUSH_COMMANDS_BIT, 0);
        if (waitRes != GL_ALREADY_SIGNALED && waitRes != GL_CONDITION_SATISFIED) {
            return false;
        }
        glDeleteSync(entry.fence);
        entry.fence = nullptr;
    }

    if (entry.pboSlot >= 0 && entry.readBytes > 0) {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[static_cast<std::size_t>(entry.pboSlot)]);
        const void* mapped = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0,
                                              static_cast<GLsizeiptr>(entry.readBytes),
                                              GL_MAP_READ_BIT);
        if (mapped != nullptr) {
            unpackTileRows(static_cast<const std::uint8_t*>(mapped),
                           entry.copyW, entry.copyH, entry.localX, entry.localY, out);
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        } else {
            std::memset(out, 0, kTileBytes);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        pboInUse_[static_cast<std::size_t>(entry.pboSlot)] = false;
    } else {
        std::memset(out, 0, kTileBytes);
    }

    readbacks_.erase(it);
    pruneStalePboQueue();
    pumpDeferred();
    checkGlError("pollReadback");
    return true;
}

void GlesRenderBackendImpl::flushReadbacks() {
    if (!ready_) {
        return;
    }
    // Les différées partent d'abord, dans l'ordre, en terminant les plus anciennes si l'anneau est plein.
    while (!deferred_.empty()) {
        const ReadbackTicket ticket = deferred_.front();
        deferred_.pop_front();
        auto it = readbacks_.find(ticket);
        if (it == readbacks_.end() || !it->second.deferred) {
            continue;
        }
        issueOrReadNow(it->second);
    }
    while (!pboQueue_.empty()) {
        const ReadbackTicket ticket = pboQueue_.front();
        pboQueue_.pop_front();
        auto it = readbacks_.find(ticket);
        if (it != readbacks_.end() && !it->second.readyInCpu) {
            completeEntryToCpu(it->second);
        }
    }
    checkGlError("flushReadbacks");
}

void GlesRenderBackendImpl::beginComposite(Composite which) {
    if (!ready_) {
        return;
    }
    ScopedFboViewport scoped;
    const GLuint targetFbo = (which == Composite::Below) ? belowFbo_ : aboveFbo_;
    clearFboZero(targetFbo);
    checkGlError("beginComposite");
}

void GlesRenderBackendImpl::blendTileOntoFbo(GLuint targetFbo, int dstW, int dstH, int dstX, int dstY,
                                             int copyW, int copyH, int localX, int localY,
                                             const std::uint8_t* pixels, float opacity,
                                             BlendMode mode, const std::uint8_t* clipBase) noexcept {
    // 1. Envoyer la tuile dans la tuile de travail.
    glBindTexture(GL_TEXTURE_2D, workTileTex_);
    const bool needSubrect = (localX != 0 || localY != 0 || copyW != kTileSize);
    if (needSubrect) {
        glPixelStorei(GL_UNPACK_ROW_LENGTH, kTileSize);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, localX);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, localY);
    }
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, copyW, copyH, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    if (needSubrect) {
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
        glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
    }
    glBindTexture(GL_TEXTURE_2D, 0);

    const bool hasClip = (clipBase != nullptr);
    if (hasClip && !uploadWorkClip(clipBase, copyW, copyH, localX, localY)) {
        return;
    }

    blendTexOntoFbo(targetFbo, dstW, dstH, dstX, dstY, copyW, copyH, workTileTex_, opacity, mode, hasClip, false);
}

// Envoie l'alpha de la tuile de base d'écrêtage (sous-rectangle copyW × copyH) dans workClipTex_.
bool GlesRenderBackendImpl::uploadWorkClip(const std::uint8_t* clipBase, int copyW, int copyH, int localX,
                                           int localY) noexcept {
    if (!ensureWorkClipTile()) {
        return false;
    }
    clipScratch_.resize(static_cast<std::size_t>(copyW) * static_cast<std::size_t>(copyH));
    for (int row = 0; row < copyH; ++row) {
        const std::size_t srcRow = static_cast<std::size_t>(localY + row) * static_cast<std::size_t>(kTileSize);
        for (int col = 0; col < copyW; ++col) {
            const std::size_t srcIdx = (srcRow + static_cast<std::size_t>(localX + col)) * kTileChannels;
            clipScratch_[static_cast<std::size_t>(row) * static_cast<std::size_t>(copyW) +
                         static_cast<std::size_t>(col)] = clipBase[srcIdx + 3];
        }
    }
    glBindTexture(GL_TEXTURE_2D, workClipTex_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, copyW, copyH, GL_RED, GL_UNSIGNED_BYTE, clipScratch_.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

// Fusionne la texture-tuile srcTex (coordonnées de tuile 0..copyW × 0..copyH) sur targetFbo à (dstX, dstY).
// hasClip : workClipTex_ déjà remplie. hasMask : groupMaskTex_ déjà remplie (masque de groupe, appliqué en premier).
void GlesRenderBackendImpl::blendTexOntoFbo(GLuint targetFbo, int dstW, int dstH, int dstX, int dstY,
                                            int copyW, int copyH, GLuint srcTex, float opacity,
                                            BlendMode mode, bool hasClip, bool hasMask) noexcept {
    ScopedFboViewport scoped;
    const float fw = static_cast<float>(dstW);
    const float fh = static_cast<float>(dstH);
    const float tileW = static_cast<float>(kTileSize);
    const float du = static_cast<float>(copyW) / tileW;
    const float dv = static_cast<float>(copyH) / tileW;

    if (mode != BlendMode::Normal || hasClip) {
        // Ping-pong : copier la zone de destination dans pingPongTex_, puis fusion sans blend GL.
        glBindFramebuffer(GL_READ_FRAMEBUFFER, targetFbo);
        glBindTexture(GL_TEXTURE_2D, pingPongTex_);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, dstX, dstY, copyW, copyH);
        glBindTexture(GL_TEXTURE_2D, 0);

        glBindFramebuffer(GL_FRAMEBUFFER, targetFbo);
        glViewport(0, 0, dstW, dstH);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_DITHER);
        glDisable(GL_BLEND);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

        glUseProgram(compositeBlendProg_);
        glUniform4f(compBlendDstRectLoc_, static_cast<float>(dstX),
                    static_cast<float>(dstY), static_cast<float>(copyW), static_cast<float>(copyH));
        glUniform2f(compBlendCanvasSizeLoc_, fw, fh);
        glUniform4f(compBlendUvRectLoc_, 0.0f, 0.0f, du, dv);
        glUniform1f(compBlendOpacityLoc_, opacity);
        glUniform1i(compBlendModeLoc_, static_cast<GLint>(mode));
        glUniform1i(compBlendHasClipLoc_, hasClip ? 1 : 0);
        glUniform1i(compBlendHasMaskLoc_, hasMask ? 1 : 0);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, srcTex);
        glUniform1i(compBlendSrcTexLoc_, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, pingPongTex_);
        glUniform1i(compBlendDstTexLoc_, 1);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, hasClip ? workClipTex_ : 0);
        glUniform1i(compBlendClipTexLoc_, 2);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, hasMask ? groupMaskTex_ : 0);
        glUniform1i(compBlendMaskTexLoc_, 3);

        glBindVertexArray(vao_);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glBindVertexArray(0);

        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, 0);
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, targetFbo);
        glViewport(0, 0, dstW, dstH);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_DITHER);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

        glUseProgram(compositeNormalProg_);
        glUniform4f(compNormDstRectLoc_, static_cast<float>(dstX),
                    static_cast<float>(dstY), static_cast<float>(copyW), static_cast<float>(copyH));
        glUniform2f(compNormCanvasSizeLoc_, fw, fh);
        glUniform4f(compNormUvRectLoc_, 0.0f, 0.0f, du, dv);
        glUniform1f(compNormOpacityLoc_, opacity);
        glUniform1i(compNormHasMaskLoc_, hasMask ? 1 : 0);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, srcTex);
        glUniform1i(compNormSrcTexLoc_, 0);
        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, hasMask ? groupMaskTex_ : 0);
        glUniform1i(compNormMaskTexLoc_, 3);

        glBindVertexArray(vao_);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glBindVertexArray(0);

        glActiveTexture(GL_TEXTURE3);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, 0);
        glDisable(GL_BLEND);
    }
}

void GlesRenderBackendImpl::compositeTile(Composite which, int tx, int ty, const std::uint8_t* pixels,
                                          float opacity, BlendMode mode, const std::uint8_t* clipBase) {
    if (!ready_ || pixels == nullptr) {
        return;
    }
    const std::uint8_t opByte = pixel_math::floatToByte(std::clamp(opacity, 0.0f, 1.0f));
    if (opByte == 0) {
        return;
    }
    const float clampedOpacity = static_cast<float>(opByte) / 255.0f;

    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }

    const int copyW = clipped.x1 - clipped.x0;
    const int copyH = clipped.y1 - clipped.y0;
    const int localX = clipped.x0 - baseX;
    const int localY = clipped.y0 - baseY;
    const GLuint targetFbo = (which == Composite::Below) ? belowFbo_ : aboveFbo_;

    blendTileOntoFbo(targetFbo, canvasW_, canvasH_, clipped.x0, clipped.y0,
                     copyW, copyH, localX, localY, pixels, clampedOpacity, mode, clipBase);
    checkGlError("compositeTile");
}

void GlesRenderBackendImpl::endComposite(Composite which) {
    (void)which;
}

void GlesRenderBackendImpl::setActiveOpacity(float opacity) {
    activeOpacity_ = static_cast<float>(pixel_math::floatToByte(opacity)) / 255.0f;
}

void GlesRenderBackendImpl::setActiveClipped(bool clipped) {
    activeClipped_ = clipped;
}

void GlesRenderBackendImpl::uploadClipBaseTile(int tx, int ty, const std::uint8_t* pixels) {
    if (!ready_) {
        return;
    }
    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }
    const int copyW = clipped.x1 - clipped.x0;
    const int copyH = clipped.y1 - clipped.y0;
    const int localX = clipped.x0 - baseX;
    const int localY = clipped.y0 - baseY;

    if (pixels == nullptr) {
        if (clipBaseFbo_ == 0) {
            return;
        }
        ScopedFboViewport scoped;
        glBindFramebuffer(GL_FRAMEBUFFER, clipBaseFbo_);
        glEnable(GL_SCISSOR_TEST);
        glScissor(clipped.x0, clipped.y0, copyW, copyH);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
        checkGlError("uploadClipBaseTile");
        return;
    }

    if (!ensureClipBaseTarget()) {
        return;
    }
    clipScratch_.resize(static_cast<std::size_t>(copyW) * static_cast<std::size_t>(copyH));
    for (int row = 0; row < copyH; ++row) {
        const std::size_t srcRow =
            static_cast<std::size_t>(localY + row) * static_cast<std::size_t>(kTileSize);
        for (int col = 0; col < copyW; ++col) {
            const std::size_t srcIdx = (srcRow + static_cast<std::size_t>(localX + col)) * kTileChannels;
            clipScratch_[static_cast<std::size_t>(row) * static_cast<std::size_t>(copyW) +
                         static_cast<std::size_t>(col)] = pixels[srcIdx + 3];
        }
    }
    glBindTexture(GL_TEXTURE_2D, clipBaseTex_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, clipped.x0, clipped.y0, copyW, copyH,
                    GL_RED, GL_UNSIGNED_BYTE, clipScratch_.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    checkGlError("uploadClipBaseTile");
}

void GlesRenderBackendImpl::setFinalMode(bool enabled) {
    finalMode_ = enabled;
}

bool GlesRenderBackendImpl::finalTileRect(CanvasRect& clipped, int& copyW, int& copyH) const noexcept {
    const int baseX = finalTx_ * kTileSize;
    const int baseY = finalTy_ * kTileSize;
    clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    copyW = clipped.x1 - clipped.x0;
    copyH = clipped.y1 - clipped.y0;
    return !clipped.empty();
}

void GlesRenderBackendImpl::drawFinalBegin(int stage, GLuint targetFbo, int copyW, int copyH,
                                           const CanvasRect& clipped) noexcept {
    updateCanvasSamplingFilter(GL_NEAREST);

    const float fw = static_cast<float>(canvasW_);
    const float fh = static_cast<float>(canvasH_);
    const float tileW = static_cast<float>(kTileSize);

    ScopedFboViewport scoped;
    glBindFramebuffer(GL_FRAMEBUFFER, targetFbo);
    glViewport(0, 0, kTileSize, kTileSize);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    float strokeColor[3]{};
    unpackColorRgb(style_.rgba, strokeColor);
    const bool maskTarget = maskTargetLive();

    glUseProgram(finalBeginProg_);
    glUniform4f(finBegDstRectLoc_, 0.0f, 0.0f, static_cast<float>(copyW), static_cast<float>(copyH));
    glUniform2f(finBegCanvasSizeLoc_, tileW, tileW);
    glUniform4f(finBegUvRectLoc_, static_cast<float>(clipped.x0) / fw,
                static_cast<float>(clipped.y0) / fh,
                static_cast<float>(copyW) / fw, static_cast<float>(copyH) / fh);
    glUniform3fv(finBegStrokeColorLoc_, 1, strokeColor);
    glUniform1f(finBegStrokeOpacityLoc_, cloneSourceMissing() ? 0.0f : std::clamp(style_.opacity, 0.0f, 1.0f));
    glUniform1i(finBegStrokeEraseLoc_, eraseMode());
    if (style_.erase && style_.grainLift) {
        glActiveTexture(GL_TEXTURE4);
        glBindTexture(GL_TEXTURE_2D, paperTex_);
    }
    glUniform1i(finBegPaperLoc_, 4);
    glUniform1i(finBegStrokeAlphaLockLoc_, style_.alphaLock ? 1 : 0);
    glUniform1i(finBegStrokePigmentLoc_, pigmentMode());
    glUniform1f(finBegActiveOpacityLoc_, activeOpacity_);
    glUniform1i(finBegActiveClippedLoc_, activeClipped_ ? 1 : 0);
    glUniform1i(finBegHasClipBaseTexLoc_, clipBaseTex_ != 0 ? 1 : 0);
    glUniform1i(finBegStageLoc_, stage);
    glUniform1i(finBegMaskTargetLoc_, maskTarget ? 1 : 0);
    glUniform1i(finBegMaskedTexLoc_, 9);
    bindSelection(finBegHasSelLoc_, finBegSelTexLoc_);
    bindStrokeSource(finBegStrokeSrc_, 10);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, belowTex_);
    glUniform1i(finBegBelowTexLoc_, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, activeTex_);
    glUniform1i(finBegActiveTexLoc_, 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, wetTex_);
    glUniform1i(finBegWetTexLoc_, 2);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, clipBaseTex_);
    glUniform1i(finBegClipBaseTexLoc_, 3);
    if (maskTarget) {
        glActiveTexture(GL_TEXTURE9);
        glBindTexture(GL_TEXTURE_2D, maskedLayerTex_);
    }

    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);

    if (maskTarget) {
        glActiveTexture(GL_TEXTURE9);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glActiveTexture(GL_TEXTURE10);
    glBindTexture(GL_TEXTURE_2D, 0);
    for (int unit = 3; unit >= 0; --unit) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    unbindSelection();
}

void GlesRenderBackendImpl::finalTileBegin(int tx, int ty) {
    if (!ready_) {
        return;
    }
    groupDepth_ = 0;
    groupedActive_ = false;
    finalTx_ = tx;
    finalTy_ = ty;
    CanvasRect clipped;
    int copyW = 0;
    int copyH = 0;
    if (!finalTileRect(clipped, copyW, copyH)) {
        return;
    }
    if (!ensureFinalTileTarget()) {
        return;
    }
    if (activeBlendMode_ != BlendMode::Normal && ensureActiveSrcTarget()) {
        drawFinalBegin(1, finalTileFbo_, copyW, copyH, clipped);
        blendActiveOntoFinal(copyW, copyH, clipped);
    } else {
        drawFinalBegin(0, finalTileFbo_, copyW, copyH, clipped);
    }
    checkGlError("finalTileBegin");
}

void GlesRenderBackendImpl::finalTileApply(const std::uint8_t* pixels, float opacity, BlendMode mode,
                                           const std::uint8_t* clipBase) {
    if (!ready_ || pixels == nullptr || finalTileFbo_ == 0) {
        return;
    }
    const GLuint targetFbo = currentFinalFbo();
    const std::uint8_t opByte = pixel_math::floatToByte(std::clamp(opacity, 0.0f, 1.0f));
    if (opByte == 0) {
        return;
    }
    const float clampedOpacity = static_cast<float>(opByte) / 255.0f;
    const int baseX = finalTx_ * kTileSize;
    const int baseY = finalTy_ * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }
    const int copyW = clipped.x1 - clipped.x0;
    const int copyH = clipped.y1 - clipped.y0;
    const int localX = clipped.x0 - baseX;
    const int localY = clipped.y0 - baseY;

    blendTileOntoFbo(targetFbo, kTileSize, kTileSize, 0, 0,
                     copyW, copyH, localX, localY, pixels, clampedOpacity, mode, clipBase);
    checkGlError("finalTileApply");
}

void GlesRenderBackendImpl::finalTileEnd() {
    // Une pile restée ouverte est abandonnée sans fusion : seul le niveau 0 est publié.
    groupDepth_ = 0;
    groupedActive_ = false;
    if (!ready_ || finalTileFbo_ == 0) {
        return;
    }
    const int baseX = finalTx_ * kTileSize;
    const int baseY = finalTy_ * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return;
    }
    const int copyW = clipped.x1 - clipped.x0;
    const int copyH = clipped.y1 - clipped.y0;

    ScopedFboViewport scoped;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, finalTileFbo_);
    glBindTexture(GL_TEXTURE_2D, aboveTex_);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, clipped.x0, clipped.y0, 0, 0, copyW, copyH);
    glBindTexture(GL_TEXTURE_2D, 0);
    checkGlError("finalTileEnd");
}

// --- Mode final de groupe (évolution 19, §3.2 et §3.3) -------------------------------------------------------

GLuint GlesRenderBackendImpl::currentFinalFbo() const noexcept {
    for (int d = groupDepth_; d >= 1; --d) {
        if (!groupPass_[static_cast<std::size_t>(d - 1)]) {
            return groupLevels_[static_cast<std::size_t>(d - 1)].fbo;
        }
    }
    return finalTileFbo_;
}

bool GlesRenderBackendImpl::ensureGroupLevel(int depth) noexcept {
    if (depth < 1 || depth > kGroupLevelsMax) {
        return false;
    }
    GroupLevel& level = groupLevels_[static_cast<std::size_t>(depth - 1)];
    if (level.tex != 0 && level.fbo != 0) {
        return true;
    }
    ScopedFboViewport scoped;
    return createRenderTarget(level.tex, level.fbo, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, kTileSize, kTileSize,
                              GL_NEAREST);
}

bool GlesRenderBackendImpl::ensureActiveSrcTarget() noexcept {
    if (activeSrcTex_ != 0 && activeSrcFbo_ != 0) {
        return true;
    }
    ScopedFboViewport scoped;
    return createRenderTarget(activeSrcTex_, activeSrcFbo_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, kTileSize,
                              kTileSize, GL_NEAREST);
}

bool GlesRenderBackendImpl::ensureGroupMaskTex() noexcept {
    if (groupMaskTex_ != 0) {
        return true;
    }
    glGenTextures(1, &groupMaskTex_);
    if (groupMaskTex_ == 0) {
        return false;
    }
    glBindTexture(GL_TEXTURE_2D, groupMaskTex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, kTileSize, kTileSize, 0, GL_RED, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    if (glGetError() != GL_NO_ERROR) {
        glDeleteTextures(1, &groupMaskTex_);
        groupMaskTex_ = 0;
        return false;
    }
    return true;
}

bool GlesRenderBackendImpl::uploadGroupMask(const std::uint8_t* maskTile) noexcept {
    if (maskTile == nullptr || !ensureGroupMaskTex()) {
        return false;
    }
    glBindTexture(GL_TEXTURE_2D, groupMaskTex_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, kTileSize, kTileSize, GL_RED, GL_UNSIGNED_BYTE, maskTile);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

void GlesRenderBackendImpl::freeGroupLevels(int fromDepth) noexcept {
    for (int d = std::max(1, fromDepth); d <= kGroupLevelsMax; ++d) {
        GroupLevel& level = groupLevels_[static_cast<std::size_t>(d - 1)];
        if (level.fbo != 0) {
            glDeleteFramebuffers(1, &level.fbo);
            level.fbo = 0;
        }
        if (level.tex != 0) {
            glDeleteTextures(1, &level.tex);
            level.tex = 0;
        }
        groupPass_[static_cast<std::size_t>(d - 1)] = false;
    }
}

void GlesRenderBackendImpl::freeMaskedLayer() noexcept {
    if (maskedLayerFbo_ != 0) {
        glDeleteFramebuffers(1, &maskedLayerFbo_);
        maskedLayerFbo_ = 0;
    }
    if (maskedLayerTex_ != 0) {
        glDeleteTextures(1, &maskedLayerTex_);
        maskedLayerTex_ = 0;
    }
    activeTarget_ = ActiveTarget::Pixels;
}

void GlesRenderBackendImpl::setMaxGroupDepth(int depth) {
    maxGroupDepth_ = std::clamp(depth, 1, kGroupLevelsMax);
    if (groupDepth_ > maxGroupDepth_) {
        groupDepth_ = 0;
        groupedActive_ = false;
    }
    if (ready_) {
        freeGroupLevels(maxGroupDepth_ + 1);
    }
}

int GlesRenderBackendImpl::finalGroupBufferBytes() const {
    int bytes = 0;
    for (const GroupLevel& level : groupLevels_) {
        if (level.tex != 0) {
            bytes += static_cast<int>(kTileBytes);
        }
    }
    if (activeSrcTex_ != 0) {
        bytes += static_cast<int>(kTileBytes);
    }
    if (groupMaskTex_ != 0) {
        bytes += kTileSize * kTileSize;
    }
    return bytes;
}

void GlesRenderBackendImpl::releaseGroupBuffers() {
    groupDepth_ = 0;
    groupedActive_ = false;
    if (!ready_) {
        return;
    }
    freeGroupLevels(1);
    freeWetColour();
    if (!cloneStroke_) {
        freeCloneSnapshot();   // un trait de clonage en cours y lit encore sa source
    }
    if (activeSrcFbo_ != 0) {
        glDeleteFramebuffers(1, &activeSrcFbo_);
        activeSrcFbo_ = 0;
    }
    if (activeSrcTex_ != 0) {
        glDeleteTextures(1, &activeSrcTex_);
        activeSrcTex_ = 0;
    }
    if (groupMaskTex_ != 0) {
        glDeleteTextures(1, &groupMaskTex_);
        groupMaskTex_ = 0;
    }
}

bool GlesRenderBackendImpl::finalTileBeginGrouped(int tx, int ty, bool clearBase) {
    if (!ready_ || !caps_.groupedFinalReady) {
        return false;
    }
    groupDepth_ = 0;
    groupedActive_ = false;
    finalTx_ = tx;
    finalTy_ = ty;
    CanvasRect clipped;
    int copyW = 0;
    int copyH = 0;
    if (!finalTileRect(clipped, copyW, copyH)) {
        return false;
    }
    // Ressources de la tuile prises d'avance : un échec se voit ici (repli), jamais au milieu de la pile.
    if (!ensureFinalTileTarget() || !ensureActiveSrcTarget() || !ensureGroupMaskTex()) {
        return false;
    }
    drawFinalBegin(clearBase ? 3 : 1, finalTileFbo_, copyW, copyH, clipped);
    groupedActive_ = true;
    checkGlError("finalTileBeginGrouped");
    return true;
}

bool GlesRenderBackendImpl::finalGroupPush() {
    if (!ready_ || !groupedActive_ || groupDepth_ >= maxGroupDepth_) {
        return false;
    }
    const int depth = groupDepth_ + 1;
    if (!ensureGroupLevel(depth)) {
        return false;
    }
    {
        ScopedFboViewport scoped;
        clearFboZero(groupLevels_[static_cast<std::size_t>(depth - 1)].fbo);
    }
    groupPass_[static_cast<std::size_t>(depth - 1)] = false;
    groupDepth_ = depth;
    checkGlError("finalGroupPush");
    return true;
}

bool GlesRenderBackendImpl::finalGroupPushPassThrough() {
    if (!ready_ || !groupedActive_ || groupDepth_ >= maxGroupDepth_) {
        return false;
    }
    const int depth = groupDepth_ + 1;
    if (!ensureGroupLevel(depth)) {
        return false;
    }
    CanvasRect clipped;
    int copyW = 0;
    int copyH = 0;
    if (!finalTileRect(clipped, copyW, copyH)) {
        return false;
    }
    {
        // S = copie du niveau courant (la cible ne change pas : les enfants dessinent dessus).
        ScopedFboViewport scoped;
        glBindFramebuffer(GL_READ_FRAMEBUFFER, currentFinalFbo());
        glBindTexture(GL_TEXTURE_2D, groupLevels_[static_cast<std::size_t>(depth - 1)].tex);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, copyW, copyH);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    groupPass_[static_cast<std::size_t>(depth - 1)] = true;
    groupDepth_ = depth;
    checkGlError("finalGroupPushPassThrough");
    return true;
}

void GlesRenderBackendImpl::finalApplyActive() {
    if (!ready_ || !groupedActive_ || activeSrcFbo_ == 0) {
        return;
    }
    CanvasRect clipped;
    int copyW = 0;
    int copyH = 0;
    if (!finalTileRect(clipped, copyW, copyH)) {
        return;
    }
    blendActiveOntoFinal(copyW, copyH, clipped);
    checkGlError("finalApplyActive");
}

// Source du calque actif (+ masque humide, cible Masque, écrêtage, opacité) dans une tuile, puis fusion avec son mode.
void GlesRenderBackendImpl::blendActiveOntoFinal(int copyW, int copyH, const CanvasRect& clipped) noexcept {
    drawFinalBegin(2, activeSrcFbo_, copyW, copyH, clipped);
    blendTexOntoFbo(currentFinalFbo(), kTileSize, kTileSize, 0, 0, copyW, copyH, activeSrcTex_, 1.0f,
                    activeBlendMode_, false, false);
}

void GlesRenderBackendImpl::finalGroupPop(float opacity, BlendMode mode, const std::uint8_t* clipBase,
                                          const std::uint8_t* maskTile) {
    if (!ready_ || !groupedActive_ || groupDepth_ <= 0 ||
        groupPass_[static_cast<std::size_t>(groupDepth_ - 1)]) {
        return;
    }
    const int depth = groupDepth_;
    groupDepth_ = depth - 1;   // la cible redevient celle du dessous
    const std::uint8_t opByte = pixel_math::floatToByte(std::clamp(opacity, 0.0f, 1.0f));
    CanvasRect clipped;
    int copyW = 0;
    int copyH = 0;
    if (opByte == 0 || !finalTileRect(clipped, copyW, copyH)) {
        return;
    }
    const bool hasMask = uploadGroupMask(maskTile);
    const bool hasClip = clipBase != nullptr && uploadWorkClip(clipBase, copyW, copyH, 0, 0);
    if (clipBase != nullptr && !hasClip) {
        return;
    }
    blendTexOntoFbo(currentFinalFbo(), kTileSize, kTileSize, 0, 0, copyW, copyH,
                    groupLevels_[static_cast<std::size_t>(depth - 1)].tex,
                    static_cast<float>(opByte) / 255.0f, mode, hasClip, hasMask);
    checkGlError("finalGroupPop");
}

void GlesRenderBackendImpl::finalGroupPopPassThrough(float opacity, const std::uint8_t* maskTile) {
    if (!ready_ || !groupedActive_ || groupDepth_ <= 0 ||
        !groupPass_[static_cast<std::size_t>(groupDepth_ - 1)] || groupPassProg_ == 0) {
        return;
    }
    const int depth = groupDepth_;
    groupDepth_ = depth - 1;   // la cible n'a jamais changé : c'est celle du niveau isolé le plus proche
    const std::uint8_t opByte = pixel_math::floatToByte(std::clamp(opacity, 0.0f, 1.0f));
    CanvasRect clipped;
    int copyW = 0;
    int copyH = 0;
    if (!finalTileRect(clipped, copyW, copyH)) {
        return;
    }
    const bool hasMask = uploadGroupMask(maskTile);
    const GLuint target = currentFinalFbo();

    ScopedFboViewport scoped;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, target);
    glBindTexture(GL_TEXTURE_2D, pingPongTex_);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, copyW, copyH);
    glBindTexture(GL_TEXTURE_2D, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, target);
    glViewport(0, 0, kTileSize, kTileSize);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER);
    glDisable(GL_BLEND);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    const float tileW = static_cast<float>(kTileSize);
    glUseProgram(groupPassProg_);
    glUniform4f(grpPassDstRectLoc_, 0.0f, 0.0f, static_cast<float>(copyW), static_cast<float>(copyH));
    glUniform2f(grpPassCanvasSizeLoc_, tileW, tileW);
    glUniform4f(grpPassUvRectLoc_, 0.0f, 0.0f, static_cast<float>(copyW) / tileW, static_cast<float>(copyH) / tileW);
    glUniform1f(grpPassOpacityLoc_, static_cast<float>(opByte) / 255.0f);
    glUniform1i(grpPassHasMaskLoc_, hasMask ? 1 : 0);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, pingPongTex_);
    glUniform1i(grpPassAccTexLoc_, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, groupLevels_[static_cast<std::size_t>(depth - 1)].tex);
    glUniform1i(grpPassSavedTexLoc_, 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, hasMask ? groupMaskTex_ : 0);
    glUniform1i(grpPassMaskTexLoc_, 2);

    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glBindVertexArray(0);

    for (int unit = 2; unit >= 0; --unit) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    checkGlError("finalGroupPopPassThrough");
}

// --- Cible d'édition Masque (évolution 19, §4.3) ---------------------------------------------------------------

bool GlesRenderBackendImpl::setActiveTarget(ActiveTarget target) {
    if (target == ActiveTarget::Pixels) {
        freeMaskedLayer();
        return true;
    }
    if (!ready_ || finalBeginProg_ == 0) {
        return false;
    }
    if (maskedLayerTex_ == 0) {
        ScopedFboViewport scoped;
        if (!createRenderTarget(maskedLayerTex_, maskedLayerFbo_, GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, canvasW_,
                                canvasH_, presentFilter_)) {
            maskedLayerTex_ = 0;
            maskedLayerFbo_ = 0;
            return false;
        }
    }
    activeTarget_ = ActiveTarget::Mask;
    return true;
}

bool GlesRenderBackendImpl::uploadMaskedLayerTile(int tx, int ty, const std::uint8_t* pixels) {
    if (!ready_ || !maskTargetLive()) {
        return false;
    }
    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const CanvasRect clipped = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (clipped.empty()) {
        return true;
    }
    if (pixels == nullptr) {
        clearFboRect(maskedLayerFbo_, clipped);
    } else {
        uploadRgbaTile(maskedLayerTex_, clipped, pixels);
    }
    checkGlError("uploadMaskedLayerTile");
    return true;
}

template <typename Fn>
void GlesRenderBackendImpl::forEachWrappedPiece(const CanvasRect& raw, Fn&& fn) const {
    for (int y = raw.y0; y < raw.y1;) {
        const int cy = wrapY() ? pixel_math::wrapIndex(y, canvasH_) : y;
        const int h = wrapY() ? std::min(raw.y1 - y, canvasH_ - cy) : raw.y1 - y;
        for (int x = raw.x0; x < raw.x1;) {
            const int cx = wrapX() ? pixel_math::wrapIndex(x, canvasW_) : x;
            const int w = wrapX() ? std::min(raw.x1 - x, canvasW_ - cx) : raw.x1 - x;
            fn(CanvasRect{cx, cy, cx + w, cy + h}, x, y);
            x += w;
        }
        y += h;
    }
}

void GlesRenderBackendImpl::stampDirect(const Dab* dabs, int n, const DirectParams& params) {
    if (!ready_ || dabs == nullptr || n <= 0) {
        return;
    }
    const float strength = std::clamp(params.strength, 0.0f, 1.0f);
    const float fw = static_cast<float>(canvasW_);
    const float fh = static_cast<float>(canvasH_);
    ScopedFboViewport scoped;

    for (int i = 0; i < n; ++i) {
        const Dab& dab = dabs[i];
        if (!hasPrevDirectDab_) {
            prevDirectDab_ = dab;
            hasPrevDirectDab_ = true;
            continue;
        }
        const float dx = dab.x - prevDirectDab_.x;
        const float dy = dab.y - prevDirectDab_.y;
        prevDirectDab_ = dab;

        if ((dx == 0.0f && dy == 0.0f) || dab.radius <= 0.0f || dab.flow <= 0.0f || strength <= 0.0f) {
            continue;
        }
        const float clampedFlow = std::clamp(dab.flow, 0.0f, 1.0f);
        const pixel_math::DabFrame frame = pixel_math::makeDabFrame(dab);
        const float reach = dabBoundsRadius(dab);
        // Coordonnées brutes sur un axe raccordé, limitées à la toile sinon.
        int x0 = static_cast<int>(std::floor(dab.x - reach));
        int y0 = static_cast<int>(std::floor(dab.y - reach));
        int x1 = static_cast<int>(std::ceil(dab.x + reach));
        int y1 = static_cast<int>(std::ceil(dab.y + reach));
        if (!wrapX()) {
            x0 = std::max(0, x0);
            x1 = std::min(canvasW_, x1);
        }
        if (!wrapY()) {
            y0 = std::max(0, y0);
            y1 = std::min(canvasH_, y1);
        }
        if (x0 >= x1 || y0 >= y1) {
            continue;
        }
        forEachWrappedPiece(CanvasRect{x0, y0, x1, y1},
                            [this](const CanvasRect& piece, int, int) { flushDeferredOverlapping(piece); });

        // Parcourir les blocs dans le sens opposé à d pour ne jamais écraser active_avant(p - d).
        const int numX = (x1 - x0 + kDirectChunkSize - 1) / kDirectChunkSize;
        const int numY = (y1 - y0 + kDirectChunkSize - 1) / kDirectChunkSize;
        for (int iy = 0; iy < numY; ++iy) {
            const int jy = (dy >= 0.0f) ? (numY - 1 - iy) : iy;
            const int cy0 = y0 + jy * kDirectChunkSize;
            const int cy1 = std::min(y1, cy0 + kDirectChunkSize);

            for (int ix = 0; ix < numX; ++ix) {
                const int jx = (dx >= 0.0f) ? (numX - 1 - ix) : ix;
                const int cx0 = x0 + jx * kDirectChunkSize;
                const int cx1 = std::min(x1, cx0 + kDirectChunkSize);

                const int minSrcX = static_cast<int>(std::floor(static_cast<float>(cx0) - dx));
                const int maxSrcX = static_cast<int>(std::floor(static_cast<float>(cx1 - 1) - dx)) + 2;
                const int minSrcY = static_cast<int>(std::floor(static_cast<float>(cy0) - dy));
                const int maxSrcY = static_cast<int>(std::floor(static_cast<float>(cy1 - 1) - dy)) + 2;
                const int srcX0 = wrapX() ? minSrcX : std::max(0, minSrcX);
                const int srcY0 = wrapY() ? minSrcY : std::max(0, minSrcY);
                const int srcX1 = wrapX() ? maxSrcX : std::min(canvasW_, maxSrcX);
                const int srcY1 = wrapY() ? maxSrcY : std::min(canvasH_, maxSrcY);
                const int srcW = std::max(0, srcX1 - srcX0);
                const int srcH = std::max(0, srcY1 - srcY0);

                // Copier destination et source dans les tuiles de travail depuis activeFbo_.
                glBindFramebuffer(GL_READ_FRAMEBUFFER, activeFbo_);
                const auto copyToTile = [this](GLuint tex, const CanvasRect& raw) {
                    glBindTexture(GL_TEXTURE_2D, tex);
                    forEachWrappedPiece(raw, [&raw](const CanvasRect& piece, int rawX, int rawY) {
                        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, rawX - raw.x0, rawY - raw.y0, piece.x0, piece.y0,
                                            piece.x1 - piece.x0, piece.y1 - piece.y0);
                    });
                };
                const CanvasRect chunk{cx0, cy0, cx1, cy1};
                copyToTile(workTileTex_, chunk);
                if (srcW > 0 && srcH > 0) {
                    copyToTile(pingPongTex_, CanvasRect{srcX0, srcY0, srcX1, srcY1});
                }
                glBindTexture(GL_TEXTURE_2D, 0);

                // Écriture directe sans mélange sur activeFbo_.
                glBindFramebuffer(GL_FRAMEBUFFER, activeFbo_);
                glViewport(0, 0, canvasW_, canvasH_);
                glDisable(GL_SCISSOR_TEST);
                glDisable(GL_CULL_FACE);
                glDisable(GL_DITHER);
                glDisable(GL_BLEND);
                glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

                glUseProgram(stampDirectProg_);
                glUniform2f(dirCanvasSizeLoc_, fw, fh);
                glUniform2i(dirDstOriginLoc_, cx0, cy0);
                glUniform2i(dirSrcOriginLoc_, srcX0, srcY0);
                glUniform2i(dirSrcSizeLoc_, srcW, srcH);
                glUniform2f(dirDabCenterLoc_, dab.x, dab.y);
                glUniform1f(dirRadiusLoc_, dab.radius);
                glUniform1i(dirTipShapeLoc_, dab.tipShape);
                if (frame.round) {
                    glUniform3f(dirFrameLoc_, 0.0f, 0.0f, 0.0f);
                } else {
                    glUniform3f(dirFrameLoc_, frame.c, frame.s, frame.invAspect);
                }
                glUniform1f(dirHardnessLoc_, style_.hardness);
                glUniform1f(dirFlowLoc_, clampedFlow);
                glUniform1f(dirStrengthLoc_, strength);
                glUniform2f(dirDeltaLoc_, dx, dy);
                bindSelection(dirHasSelLoc_, dirSelTexLoc_);

                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, workTileTex_);
                glUniform1i(dirDstTexLoc_, 0);
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, pingPongTex_);
                glUniform1i(dirSrcTexLoc_, 1);

                glBindVertexArray(vao_);
                forEachWrappedPiece(chunk, [this](const CanvasRect& piece, int rawX, int rawY) {
                    const float w = static_cast<float>(piece.x1 - piece.x0);
                    const float h = static_cast<float>(piece.y1 - piece.y0);
                    glUniform4f(dirDstRectLoc_, static_cast<float>(piece.x0), static_cast<float>(piece.y0), w, h);
                    glUniform4f(dirUvRectLoc_, static_cast<float>(rawX), static_cast<float>(rawY), w, h);
                    glUniform2i(dirWrapShiftLoc_, rawX - piece.x0, rawY - piece.y0);
                    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                });
                glBindVertexArray(0);

                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, 0);
                glActiveTexture(GL_TEXTURE0);
                glBindTexture(GL_TEXTURE_2D, 0);
                unbindSelection();
            }
        }
    }
    checkGlError("stampDirect");
}

bool GlesRenderBackendImpl::liftedBegin(int originX, int originY, int texW, int texH, int texel) {
    if (!ready_ || texW <= 0 || texH <= 0 || texel <= 0) {
        return false;
    }
    GLint maxSize = 2048;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
    if (texW > maxSize || texH > maxSize) {
        return false;
    }
    if (liftTex_ != 0) {
        glDeleteTextures(1, &liftTex_);
        liftTex_ = 0;
    }
    glGenTextures(1, &liftTex_);
    glBindTexture(GL_TEXTURE_2D, liftTex_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, texW, texH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    liftW_ = texW;
    liftH_ = texH;
    liftOriginX_ = originX;
    liftOriginY_ = originY;
    liftTexel_ = texel;
    liftDrawn_ = false;
    const bool ok = (glGetError() == GL_NO_ERROR);
    if (!ok) {
        glDeleteTextures(1, &liftTex_);
        liftTex_ = 0;
    }
    return ok;
}

void GlesRenderBackendImpl::liftedUploadRect(int x, int y, int w, int h, const std::uint8_t* rgba) {
    if (liftTex_ == 0 || rgba == nullptr || w <= 0 || h <= 0 || x < 0 || y < 0 ||
        x + w > liftW_ || y + h > liftH_) {
        return;
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, liftTex_);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glBindTexture(GL_TEXTURE_2D, 0);
    checkGlError("liftedUploadRect");
}

void GlesRenderBackendImpl::liftedSetTransform(const float m[6]) {
    if (liftTex_ == 0 || m == nullptr) {
        return;
    }
    const double a = m[0], b = m[1], c = m[2], d = m[3], tx = m[4], ty = m[5];
    const double det = a * d - b * c;
    if (!std::isfinite(det) || std::abs(det) < 1e-12) {
        liftDrawn_ = false;
        return;
    }
    const double ia = d / det, ib = -b / det, ic = -c / det, id = a / det;
    liftInv_[0] = static_cast<float>(ia);
    liftInv_[1] = static_cast<float>(ib);
    liftInv_[2] = static_cast<float>(ic);
    liftInv_[3] = static_cast<float>(id);
    liftInv_[4] = static_cast<float>(-(ia * tx + ic * ty));
    liftInv_[5] = static_cast<float>(-(ib * tx + id * ty));
    liftDrawn_ = true;
}

void GlesRenderBackendImpl::liftedEnd() {
    if (liftTex_ != 0) {
        glDeleteTextures(1, &liftTex_);
        liftTex_ = 0;
    }
    liftDrawn_ = false;
}

void GlesRenderBackendImpl::setPresentOptions(const PresentOptions& options) {
    options_ = options;
}

void GlesRenderBackendImpl::updateCanvasSamplingFilter(GLint filter) noexcept {
    if (filter == presentFilter_) {
        return;
    }
    presentFilter_ = filter;
    const GLuint texs[6] = {belowTex_, activeTex_, wetTex_, aboveTex_, clipBaseTex_, maskedLayerTex_};
    for (GLuint tex : texs) {
        if (tex == 0) {
            continue;
        }
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    }
    glBindTexture(GL_TEXTURE_2D, 0);
}

void GlesRenderBackendImpl::present(const float view[9], const CanvasRect& dirty,
                                    const Dab* screenOnlyDabs, int nScreenOnly) {
    if (!ready_) {
        return;
    }
    GLint vp[4] = {0, 0, 0, 0};
    glGetIntegerv(GL_VIEWPORT, vp);
    if (vp[2] <= 0 || vp[3] <= 0) {
        return;
    }

    const float identity[9] = {
        1.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 1.0f,
    };
    const float* viewRow = (view != nullptr) ? view : identity;
    float invViewRow[9]{};
    if (!invertMat3f(viewRow, invViewRow)) {
        return;
    }
    // Motif raccordable : la feuille et ses voisines, chacune avec sa propre vue. Sans motif, une seule copie.
    const MosaicCopies mosaic = mosaicCopies(tileMode_, canvasW_, canvasH_);
    std::array<std::array<float, 9>, 9> copyViewCol{};
    std::array<ScreenBox, 9> sheetBox{};
    std::array<ScreenBox, 9> dirtyBox{};  // rectangle sale de chaque copie ; image complète : tout l'écran
    bool anyBox = false;
    for (int i = 0; i < mosaic.count; ++i) {
        const auto k = static_cast<std::size_t>(i);
        const auto [dx, dy] = mosaic.offsets[k];
        float copyView[9]{};
        mosaicView(viewRow, dx, dy, copyView);
        toColMajorMat3(copyView, copyViewCol[k].data());
        sheetBox[k] = screenBox(copyView, 0.0f, 0.0f, static_cast<float>(canvasW_), static_cast<float>(canvasH_),
                                vp[2], vp[3]);
        dirtyBox[k] = dirty.empty()
                          ? ScreenBox{0, 0, vp[2], vp[3]}
                          : screenBox(copyView, static_cast<float>(dirty.x0), static_cast<float>(dirty.y0),
                                      static_cast<float>(dirty.x1), static_cast<float>(dirty.y1), vp[2], vp[3]);
        anyBox = anyBox || !dirtyBox[k].empty();
    }
    if (!anyBox) {
        return;
    }
    const int regions = dirty.empty() ? 1 : mosaic.count;
    const auto scissorTo = [&vp](const ScreenBox& b) {
        glScissor(vp[0] + b.x0, vp[1] + (vp[3] - b.y1), b.x1 - b.x0, b.y1 - b.y0);
    };
    if (!dirty.empty()) {
        glEnable(GL_SCISSOR_TEST);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }

    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_DITHER);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    // 1. Fond espace de travail (#262628 par défaut).
    float wsColor[3]{};
    unpackColorRgb(options_.workspaceColor, wsColor);
    if (options_.grayscale) {
        const float lum = 0.2126f * wsColor[0] + 0.7152f * wsColor[1] + 0.0722f * wsColor[2];
        wsColor[0] = wsColor[1] = wsColor[2] = lum;
    }
    glClearColor(wsColor[0], wsColor[1], wsColor[2], 1.0f);
    // Tous les effacements avant le premier dessin : deux régions voisines peuvent se recouvrir.
    for (int r = 0; r < regions; ++r) {
        const ScreenBox& region = dirtyBox[static_cast<std::size_t>(r)];
        if (region.empty()) {
            continue;
        }
        if (!dirty.empty()) {
            scissorTo(region);
        }
        glClear(GL_COLOR_BUFFER_BIT);
    }

    // 2. Feuille papier + below + active (+ wet, écrêtage) + above (ou above seul en mode final) + grille.
    const float zoom = computeViewZoom(viewRow, canvasW_, canvasH_);
    updateCanvasSamplingFilter((zoom >= 1.0f - 1e-4f) ? GL_NEAREST : GL_LINEAR);

    float paperColor[3]{};
    float strokeColor[3]{};
    float gridColor[4]{};
    unpackColorRgb(options_.paperColor, paperColor);
    unpackColorRgb(style_.rgba, strokeColor);
    unpackColorArgb(options_.gridColor, gridColor);
    const float strokeOpacity = cloneSourceMissing() ? 0.0f : std::clamp(style_.opacity, 0.0f, 1.0f);

    glDisable(GL_BLEND);
    glUseProgram(presentCanvasProg_);
    glUniform2f(presCanCanvasSizeLoc_, static_cast<float>(canvasW_), static_cast<float>(canvasH_));
    glUniform2f(presCanViewportSizeLoc_, static_cast<float>(vp[2]), static_cast<float>(vp[3]));
    glUniform3fv(presCanPaperColorLoc_, 1, paperColor);
    glUniform1f(presCanPaperGrainLoc_, std::max(0.0f, options_.paperGrain));
    glUniform3fv(presCanStrokeColorLoc_, 1, strokeColor);
    glUniform1f(presCanStrokeOpacityLoc_, strokeOpacity);
    glUniform1i(presCanStrokeEraseLoc_, eraseMode());
    glUniform1i(presCanStrokeAlphaLockLoc_, style_.alphaLock ? 1 : 0);
    glUniform1i(presCanStrokePigmentLoc_, pigmentMode());
    glUniform1f(presCanActiveOpacityLoc_, activeOpacity_);
    glUniform1i(presCanActiveClippedLoc_, activeClipped_ ? 1 : 0);
    glUniform1i(presCanHasClipBaseTexLoc_, clipBaseTex_ != 0 ? 1 : 0);
    glUniform1i(presCanFinalModeLoc_, finalMode_ ? 1 : 0);
    glUniform1i(presCanActiveBlendLoc_, static_cast<GLint>(activeBlendMode_));
    const bool presentMaskTarget = maskTargetLive();
    glUniform1i(presCanMaskTargetLoc_, presentMaskTarget ? 1 : 0);
    glUniform1i(presCanMaskedTexLoc_, 9);
    if (presentMaskTarget) {
        glActiveTexture(GL_TEXTURE9);
        glBindTexture(GL_TEXTURE_2D, maskedLayerTex_);
    }
    glUniform1i(presCanGrayscaleLoc_, options_.grayscale ? 1 : 0);
    glUniform1i(presCanNegativeLoc_, options_.negative ? 1 : 0);
    glUniform1i(presCanGridTypeLoc_, static_cast<GLint>(options_.grid));
    glUniform1f(presCanGridSpacingLoc_, options_.gridSpacing);
    glUniform4fv(presCanGridColorLoc_, 1, gridColor);
    glUniform4f(presCanView2x2Loc_, viewRow[0], viewRow[1], viewRow[3], viewRow[4]);
    glUniform4f(presCanInvView2x2Loc_, invViewRow[0], invViewRow[1], invViewRow[3], invViewRow[4]);
    bindSelection(presCanHasSelLoc_, presCanSelTexLoc_);
    bindStrokeSource(presCanStrokeSrc_, 10);

    // Voile hors sélection : mode 1 (zoom >= 1 : couverture au pixel de toile, bord net), 2 (zoom < 1 : bilinéaire,
    // pas de crénelage), 3 (aperçu de transformation affine : bilinéaire après M⁻¹).
    const bool drawVeil = (veilTex_ != 0 && veilAlpha_ > 0.0f);
    glUniform1i(presCanVeilModeLoc_, drawVeil ? (veilXform_ ? 3 : (zoom >= 1.0f - 1e-4f ? 1 : 2)) : 0);
    glUniform1i(presCanVeilTexLoc_, 8);
    if (drawVeil) {
        glUniform1f(presCanVeilAlphaLoc_, veilAlpha_);
        glUniform4f(presCanVeilInvLoc_, veilInv_[0], veilInv_[1], veilInv_[2], veilInv_[3]);
        glUniform2f(presCanVeilInvTLoc_, veilInv_[4], veilInv_[5]);
        glActiveTexture(GL_TEXTURE8);
        glBindTexture(GL_TEXTURE_2D, veilTex_);
        glActiveTexture(GL_TEXTURE0);
    }

    const bool drawLift = (liftTex_ != 0 && liftDrawn_);
    glUniform1i(presCanHasLiftLoc_, drawLift ? 1 : 0);
    if (drawLift) {
        glUniform1i(presCanLiftTexLoc_, 6);
        glUniform2f(presCanLiftTexSizeLoc_, static_cast<float>(liftW_), static_cast<float>(liftH_));
        glUniform2f(presCanLiftOriginLoc_, static_cast<float>(liftOriginX_), static_cast<float>(liftOriginY_));
        glUniform1f(presCanLiftTexelLoc_, static_cast<float>(liftTexel_));
        glUniform4f(presCanLiftInvLoc_, liftInv_[0], liftInv_[1], liftInv_[2], liftInv_[3]);
        glUniform2f(presCanLiftInvTLoc_, liftInv_[4], liftInv_[5]);
        glActiveTexture(GL_TEXTURE6);
        glBindTexture(GL_TEXTURE_2D, liftTex_);
    }

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, belowTex_);
    glUniform1i(presCanBelowTexLoc_, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, activeTex_);
    glUniform1i(presCanActiveTexLoc_, 1);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, wetTex_);
    glUniform1i(presCanWetTexLoc_, 2);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, aboveTex_);
    glUniform1i(presCanAboveTexLoc_, 3);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, paperTex_);
    glUniform1i(presCanPaperTexLoc_, 4);
    glActiveTexture(GL_TEXTURE5);
    glBindTexture(GL_TEXTURE_2D, clipBaseTex_);
    glUniform1i(presCanClipBaseTexLoc_, 5);

    glBindVertexArray(vao_);
    for (int r = 0; r < regions; ++r) {
        const ScreenBox& region = dirtyBox[static_cast<std::size_t>(r)];
        if (region.empty()) {
            continue;
        }
        if (!dirty.empty()) {
            scissorTo(region);
        }
        for (int i = 0; i < mosaic.count; ++i) {
            const auto k = static_cast<std::size_t>(i);
            // Feuille seule : toujours dessinée (le ciseau suffit), comme avant la mosaïque.
            if (mosaic.count > 1 && !region.intersects(sheetBox[k])) {
                continue;
            }
            glUniformMatrix3fv(presCanViewLoc_, 1, GL_FALSE, copyViewCol[k].data());
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }

    // 3. Tampons provisoires/prédits à l'écran uniquement (sans toucher wet ni active).
    const float screenStrokeOpacity = strokeOpacity * activeOpacity_;
    if (screenOnlyDabs != nullptr && nScreenOnly > 0 &&
        pixel_math::floatToByte(screenStrokeOpacity) > 0 &&
        !(style_.erase && style_.alphaLock)) {
        const bool extended = useExtendedPrograms();
        const int instances = uploadDabs(screenOnlyDabs, nScreenOnly, extended, 0u, true);
        const DabsProgram& p = extended ? presentDabsExt_ : presentDabs_;

        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

        glUseProgram(p.prog);
        glUniform2f(p.viewportSize, static_cast<float>(vp[2]), static_cast<float>(vp[3]));
        glUniform1f(p.hardness, style_.hardness);
        const bool lift = style_.erase && style_.grainLift;
        glUniform1f(p.opacity, lift ? strokeOpacity : screenStrokeOpacity);
        glUniform1f(p.grainLift, lift ? activeOpacity_ : -1.0f);
        glUniform3fv(p.baseColour, 1, style_.erase ? paperColor : strokeColor);
        glUniform1i(p.jitterOn, (colourJitter_ && !style_.erase) ? 1 : 0);
        glUniform3fv(p.jitterAmp, 1, jitterAmp_);
        glUniform1f(p.grainStrength, std::max(0.0f, style_.grainStrength));
        glUniform1i(p.paperTex, 4);
        glUniform1i(p.grayscale, options_.grayscale ? 1 : 0);
        glUniform1i(p.negative, options_.negative ? 1 : 0);
        glUniform2f(p.canvasSize, static_cast<float>(canvasW_), static_cast<float>(canvasH_));
        glUniform1i(p.clipBaseTex, 5);
        glUniform1i(p.activeClipped, activeClipped_ ? 1 : 0);
        glUniform1i(p.hasClipBaseTex, clipBaseTex_ != 0 ? 1 : 0);
        bindSelection(p.hasSel, p.selTex);
        glUniform1i(p.clone, cloneStroke_ ? 1 : 0);
        glUniform1i(p.cloneLocs.tex, 10);
        if (cloneStroke_) {
            // Avant le premier tampon posé : décalage du premier tampon provisoire, pour cette image seulement.
            applyClone(p.cloneLocs, 10, cloneOffsetSet_ ? cloneOffsetX_ : cloneSrcX_ - screenOnlyDabs[0].x,
                       cloneOffsetSet_ ? cloneOffsetY_ : cloneSrcY_ - screenOnlyDabs[0].y);
        }
        if (extended) {
            applyDynamics(p.dyn, 11);
        }

        // Une passe par feuille, limitée à sa région : chaque pixel d'une feuille ne les mélange qu'une fois.
        for (int i = 0; i < mosaic.count; ++i) {
            const auto k = static_cast<std::size_t>(i);
            const ScreenBox& region = dirtyBox[k];
            if (region.empty() || (mosaic.count > 1 && !region.intersects(sheetBox[k]))) {
                continue;
            }
            if (!dirty.empty()) {
                scissorTo(region);
            }
            glUniformMatrix3fv(p.view, 1, GL_FALSE, copyViewCol[k].data());
            drawDabs(instances, extended);
        }
        glDisable(GL_BLEND);
    }

    glBindVertexArray(0);
    for (int unit = 11; unit >= 0; --unit) {
        glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glDisable(GL_SCISSOR_TEST);
    checkGlError("present");
}

} // namespace

std::unique_ptr<GlesRenderBackend> createGlesRenderBackend() {
    return std::make_unique<GlesRenderBackendImpl>();
}

} // namespace esquisse
