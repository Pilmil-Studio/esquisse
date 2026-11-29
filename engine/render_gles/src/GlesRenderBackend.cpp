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
#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {

namespace {

constexpr int kTileSize = static_cast<int>(kTileWidth);
constexpr int kPboRingSize = 8;
constexpr std::size_t kInitialInstanceCapacity = 4096;
constexpr std::uint32_t kDefaultPaperColor = 0xFFF7F4EEu;
constexpr std::uint32_t kDefaultWorkspaceColor = 0xFF262628u;

static_assert(offsetof(Dab, x) == 0, "Dab::x doit être à l'offset 0");
static_assert(offsetof(Dab, y) == sizeof(float), "Dab::y doit suivre Dab::x");
static_assert(offsetof(Dab, radius) == 2 * sizeof(float), "Dab::radius doit suivre Dab::y");
static_assert(offsetof(Dab, flow) == 3 * sizeof(float), "Dab::flow doit suivre Dab::radius");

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

// Hachage déterministe 2D pour le grain de papier périodique 256×256.
float hash2D(int ix, int iy, int period, std::uint32_t seed) noexcept {
    const int wx = ((ix % period) + period) % period;
    const int wy = ((iy % period) + period) % period;
    std::uint32_t h = static_cast<std::uint32_t>(wx) * 374761393u +
                      static_cast<std::uint32_t>(wy) * 668265263u +
                      seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= (h >> 16);
    return static_cast<float>(h & 0xFFFFu) / 65535.0f;
}

float periodicValueNoise(int x, int y, int cellSize, std::uint32_t seed) noexcept {
    const int period = 256 / cellSize;
    const int gx0 = x / cellSize;
    const int gy0 = y / cellSize;
    const int gx1 = gx0 + 1;
    const int gy1 = gy0 + 1;
    const float fx = static_cast<float>(x - gx0 * cellSize) / static_cast<float>(cellSize);
    const float fy = static_cast<float>(y - gy0 * cellSize) / static_cast<float>(cellSize);
    const float sx = fx * fx * (3.0f - 2.0f * fx);
    const float sy = fy * fy * (3.0f - 2.0f * fy);

    const float v00 = hash2D(gx0, gy0, period, seed);
    const float v10 = hash2D(gx1, gy0, period, seed);
    const float v01 = hash2D(gx0, gy1, period, seed);
    const float v11 = hash2D(gx1, gy1, period, seed);
    const float ix0 = v00 + (v10 - v00) * sx;
    const float ix1 = v01 + (v11 - v01) * sx;
    return ix0 + (ix1 - ix0) * sy;
}

std::vector<std::uint8_t> buildPaperGrainTexture() {
    std::vector<std::uint8_t> data(kTilePixels, 128);
    for (int y = 0; y < kTileSize; ++y) {
        for (int x = 0; x < kTileSize; ++x) {
            const float n16 = periodicValueNoise(x, y, 16, 1u);
            const float n8 = periodicValueNoise(x, y, 8, 2u);
            const float n4 = periodicValueNoise(x, y, 4, 3u);
            const float n1 = hash2D(x, y, 256, 4u);
            const float v = 0.20f * n16 + 0.25f * n8 + 0.30f * n4 + 0.25f * n1;
            data[static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)] =
                pixel_math::floatToByte(v);
        }
    }
    return data;
}

GLuint compileShader(GLenum type, const char* source) noexcept {
    const GLuint shader = glCreateShader(type);
    if (shader == 0) {
        return 0;
    }
    glShaderSource(shader, 1, &source, nullptr);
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

GLuint linkProgram(const char* vertSrc, const char* fragSrc) noexcept {
    const GLuint vs = compileShader(GL_VERTEX_SHADER, vertSrc);
    if (vs == 0) {
        return 0;
    }
    const GLuint fs = compileShader(GL_FRAGMENT_SHADER, fragSrc);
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

    void setPaperColor(std::uint32_t rgba) override { paperColor_ = rgba; }
    void setWorkspaceColor(std::uint32_t rgba) override { workspaceColor_ = rgba; }
    GlesCapabilities capabilities() const override { return caps_; }

    bool init(int canvasW, int canvasH) override;
    void release() override;
    bool ready() const override { return ready_; }

    void uploadActiveTile(int tx, int ty, const std::uint8_t* pixels) override;

    void beginStroke(const StrokeStyle& style) override;
    void stampWet(const Dab* dabs, int n) override;
    void clearWet(const CanvasRect& r) override;
    void commitWet(const CanvasRect& r) override;

    ReadbackTicket requestReadback(int tx, int ty) override;
    bool pollReadback(ReadbackTicket t, std::uint8_t* out) override;
    void flushReadbacks() override;

    void beginComposite(Composite which) override;
    void compositeTile(Composite which, int tx, int ty, const std::uint8_t* pixels,
                       float opacity, BlendMode mode) override;
    void endComposite(Composite which) override;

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
        std::vector<std::uint8_t> cpuPixels;
    };

    CanvasRect clipToCanvas(const CanvasRect& r) const noexcept;
    void probeCapabilities(bool& tryHalfFloat) noexcept;
    bool createPrograms() noexcept;
    void destroyPrograms() noexcept;
    bool createGeometry() noexcept;
    bool createTexturesAndFbos() noexcept;
    bool createPboRing() noexcept;
    bool createRenderTarget(GLuint& tex, GLuint& fbo, GLenum internalFmt, GLenum fmt,
                            GLenum type, int w, int h, GLint filter) noexcept;
    void clearFboZero(GLuint fbo) noexcept;
    void updateCanvasSamplingFilter(GLint filter) noexcept;
    void uploadDabInstances(const Dab* dabs, int n) noexcept;
    int acquireFreePboSlot() noexcept;
    void completeEntryToCpu(ReadbackEntry& entry) noexcept;

    int canvasW_ = 0;
    int canvasH_ = 0;
    bool ready_ = false;

    std::uint32_t paperColor_ = kDefaultPaperColor;
    std::uint32_t workspaceColor_ = kDefaultWorkspaceColor;
    GlesCapabilities caps_{};
    StrokeStyle style_{};

    // Textures & FBO pleine toile
    GLuint belowTex_ = 0;
    GLuint belowFbo_ = 0;
    GLuint activeTex_ = 0;
    GLuint activeFbo_ = 0;
    GLuint aboveTex_ = 0;
    GLuint aboveFbo_ = 0;
    GLuint wetTex_ = 0;
    GLuint wetFbo_ = 0;
    GLint presentFilter_ = GL_NEAREST;

    // Tuiles de travail (256×256) et texture de grain papier
    GLuint workTileTex_ = 0;
    GLuint pingPongTex_ = 0;
    GLuint paperTex_ = 0;

    // Géométrie réutilisée (un seul VAO / 2 VBO)
    GLuint vao_ = 0;
    GLuint quadVbo_ = 0;
    GLuint instanceVbo_ = 0;
    std::size_t instanceCapacity_ = 0;

    // Anneau de 8 PBO pour la relecture asynchrone
    std::array<GLuint, kPboRingSize> pbo_{};
    std::array<bool, kPboRingSize> pboInUse_{};
    std::deque<ReadbackTicket> pboQueue_;
    std::unordered_map<ReadbackTicket, ReadbackEntry> readbacks_;
    ReadbackTicket nextTicket_ = 1;

    // Programmes et emplacements d'uniformes
    GLuint stampWetProg_ = 0;
    GLint stampWetCanvasSizeLoc_ = -1;
    GLint stampWetHardnessLoc_ = -1;
    GLint stampWetGrainStrengthLoc_ = -1;
    GLint stampWetPaperTexLoc_ = -1;

    GLuint commitWetProg_ = 0;
    GLint commitWetDstRectLoc_ = -1;
    GLint commitWetCanvasSizeLoc_ = -1;
    GLint commitWetUvRectLoc_ = -1;
    GLint commitWetTexLoc_ = -1;
    GLint commitWetColorLoc_ = -1;
    GLint commitWetOpacityLoc_ = -1;
    GLint commitWetEraseLoc_ = -1;

    GLuint compositeNormalProg_ = 0;
    GLint compNormDstRectLoc_ = -1;
    GLint compNormCanvasSizeLoc_ = -1;
    GLint compNormUvRectLoc_ = -1;
    GLint compNormSrcTexLoc_ = -1;
    GLint compNormOpacityLoc_ = -1;

    GLuint compositeMultiplyProg_ = 0;
    GLint compMulDstRectLoc_ = -1;
    GLint compMulCanvasSizeLoc_ = -1;
    GLint compMulUvRectLoc_ = -1;
    GLint compMulSrcTexLoc_ = -1;
    GLint compMulDstTexLoc_ = -1;
    GLint compMulOpacityLoc_ = -1;

    GLuint presentCanvasProg_ = 0;
    GLint presCanViewLoc_ = -1;
    GLint presCanCanvasSizeLoc_ = -1;
    GLint presCanViewportSizeLoc_ = -1;
    GLint presCanBelowTexLoc_ = -1;
    GLint presCanActiveTexLoc_ = -1;
    GLint presCanWetTexLoc_ = -1;
    GLint presCanAboveTexLoc_ = -1;
    GLint presCanPaperTexLoc_ = -1;
    GLint presCanPaperColorLoc_ = -1;
    GLint presCanStrokeColorLoc_ = -1;
    GLint presCanStrokeOpacityLoc_ = -1;
    GLint presCanStrokeEraseLoc_ = -1;

    GLuint presentDabsProg_ = 0;
    GLint presDabsViewLoc_ = -1;
    GLint presDabsViewportSizeLoc_ = -1;
    GLint presDabsHardnessLoc_ = -1;
    GLint presDabsOpacityLoc_ = -1;
    GLint presDabsColorLoc_ = -1;
    GLint presDabsGrainStrengthLoc_ = -1;
    GLint presDabsPaperTexLoc_ = -1;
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

bool GlesRenderBackendImpl::createPrograms() noexcept {
    stampWetProg_ = linkProgram(gles_shaders::kStampWetVert, gles_shaders::kStampWetFrag);
    commitWetProg_ = linkProgram(gles_shaders::kCanvasRectVert, gles_shaders::kCommitWetFrag);
    compositeNormalProg_ = linkProgram(gles_shaders::kCanvasRectVert, gles_shaders::kCompositeNormalFrag);
    compositeMultiplyProg_ = linkProgram(gles_shaders::kCanvasRectVert, gles_shaders::kCompositeMultiplyFrag);
    presentCanvasProg_ = linkProgram(gles_shaders::kPresentCanvasVert, gles_shaders::kPresentCanvasFrag);
    presentDabsProg_ = linkProgram(gles_shaders::kPresentDabsVert, gles_shaders::kPresentDabsFrag);

    if (!stampWetProg_ || !commitWetProg_ || !compositeNormalProg_ ||
        !compositeMultiplyProg_ || !presentCanvasProg_ || !presentDabsProg_) {
        return false;
    }

    stampWetCanvasSizeLoc_ = glGetUniformLocation(stampWetProg_, "uCanvasSize");
    stampWetHardnessLoc_ = glGetUniformLocation(stampWetProg_, "uHardness");
    stampWetGrainStrengthLoc_ = glGetUniformLocation(stampWetProg_, "uGrainStrength");
    stampWetPaperTexLoc_ = glGetUniformLocation(stampWetProg_, "uPaperTex");

    commitWetDstRectLoc_ = glGetUniformLocation(commitWetProg_, "uDstRect");
    commitWetCanvasSizeLoc_ = glGetUniformLocation(commitWetProg_, "uCanvasSize");
    commitWetUvRectLoc_ = glGetUniformLocation(commitWetProg_, "uUvRect");
    commitWetTexLoc_ = glGetUniformLocation(commitWetProg_, "uWetTex");
    commitWetColorLoc_ = glGetUniformLocation(commitWetProg_, "uColor");
    commitWetOpacityLoc_ = glGetUniformLocation(commitWetProg_, "uOpacity");
    commitWetEraseLoc_ = glGetUniformLocation(commitWetProg_, "uErase");

    compNormDstRectLoc_ = glGetUniformLocation(compositeNormalProg_, "uDstRect");
    compNormCanvasSizeLoc_ = glGetUniformLocation(compositeNormalProg_, "uCanvasSize");
    compNormUvRectLoc_ = glGetUniformLocation(compositeNormalProg_, "uUvRect");
    compNormSrcTexLoc_ = glGetUniformLocation(compositeNormalProg_, "uSrcTex");
    compNormOpacityLoc_ = glGetUniformLocation(compositeNormalProg_, "uOpacity");

    compMulDstRectLoc_ = glGetUniformLocation(compositeMultiplyProg_, "uDstRect");
    compMulCanvasSizeLoc_ = glGetUniformLocation(compositeMultiplyProg_, "uCanvasSize");
    compMulUvRectLoc_ = glGetUniformLocation(compositeMultiplyProg_, "uUvRect");
    compMulSrcTexLoc_ = glGetUniformLocation(compositeMultiplyProg_, "uSrcTex");
    compMulDstTexLoc_ = glGetUniformLocation(compositeMultiplyProg_, "uDstTex");
    compMulOpacityLoc_ = glGetUniformLocation(compositeMultiplyProg_, "uOpacity");

    presCanViewLoc_ = glGetUniformLocation(presentCanvasProg_, "uView");
    presCanCanvasSizeLoc_ = glGetUniformLocation(presentCanvasProg_, "uCanvasSize");
    presCanViewportSizeLoc_ = glGetUniformLocation(presentCanvasProg_, "uViewportSize");
    presCanBelowTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uBelowTex");
    presCanActiveTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uActiveTex");
    presCanWetTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uWetTex");
    presCanAboveTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uAboveTex");
    presCanPaperTexLoc_ = glGetUniformLocation(presentCanvasProg_, "uPaperTex");
    presCanPaperColorLoc_ = glGetUniformLocation(presentCanvasProg_, "uPaperColor");
    presCanStrokeColorLoc_ = glGetUniformLocation(presentCanvasProg_, "uStrokeColor");
    presCanStrokeOpacityLoc_ = glGetUniformLocation(presentCanvasProg_, "uStrokeOpacity");
    presCanStrokeEraseLoc_ = glGetUniformLocation(presentCanvasProg_, "uStrokeErase");

    presDabsViewLoc_ = glGetUniformLocation(presentDabsProg_, "uView");
    presDabsViewportSizeLoc_ = glGetUniformLocation(presentDabsProg_, "uViewportSize");
    presDabsHardnessLoc_ = glGetUniformLocation(presentDabsProg_, "uHardness");
    presDabsOpacityLoc_ = glGetUniformLocation(presentDabsProg_, "uOpacity");
    presDabsColorLoc_ = glGetUniformLocation(presentDabsProg_, "uColor");
    presDabsGrainStrengthLoc_ = glGetUniformLocation(presentDabsProg_, "uGrainStrength");
    presDabsPaperTexLoc_ = glGetUniformLocation(presentDabsProg_, "uPaperTex");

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
    delProg(stampWetProg_);
    delProg(commitWetProg_);
    delProg(compositeNormalProg_);
    delProg(compositeMultiplyProg_);
    delProg(presentCanvasProg_);
    delProg(presentDabsProg_);
}

bool GlesRenderBackendImpl::createGeometry() noexcept {
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &quadVbo_);
    glGenBuffers(1, &instanceVbo_);
    if (!vao_ || !quadVbo_ || !instanceVbo_) {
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

    const std::vector<std::uint8_t> grain = buildPaperGrainTexture();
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

bool GlesRenderBackendImpl::createPboRing() noexcept {
    glGenBuffers(kPboRingSize, pbo_.data());
    for (int i = 0; i < kPboRingSize; ++i) {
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

    if (!createTexturesAndFbos() || !createPrograms() || !createGeometry() || !createPboRing()) {
        release();
        return false;
    }

    style_ = StrokeStyle{};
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
    for (int i = 0; i < kPboRingSize; ++i) {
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
    delFbo(aboveFbo_);
    delFbo(wetFbo_);

    delTex(belowTex_);
    delTex(activeTex_);
    delTex(aboveTex_);
    delTex(wetTex_);
    delTex(workTileTex_);
    delTex(pingPongTex_);
    delTex(paperTex_);

    if (instanceVbo_ != 0) {
        glDeleteBuffers(1, &instanceVbo_);
        instanceVbo_ = 0;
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
    ready_ = false;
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

    const int copyW = clipped.x1 - clipped.x0;
    const int copyH = clipped.y1 - clipped.y0;
    const int localX = clipped.x0 - baseX;
    const int localY = clipped.y0 - baseY;

    if (pixels == nullptr) {
        ScopedFboViewport scoped;
        glBindFramebuffer(GL_FRAMEBUFFER, activeFbo_);
        glEnable(GL_SCISSOR_TEST);
        glScissor(clipped.x0, clipped.y0, copyW, copyH);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
    } else {
        glBindTexture(GL_TEXTURE_2D, activeTex_);
        const bool needSubrect = (localX != 0 || localY != 0 || copyW != kTileSize);
        if (needSubrect) {
            glPixelStorei(GL_UNPACK_ROW_LENGTH, kTileSize);
            glPixelStorei(GL_UNPACK_SKIP_PIXELS, localX);
            glPixelStorei(GL_UNPACK_SKIP_ROWS, localY);
        }
        glTexSubImage2D(GL_TEXTURE_2D, 0, clipped.x0, clipped.y0, copyW, copyH,
                        GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        if (needSubrect) {
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
            glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
        }
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    checkGlError("uploadActiveTile");
}

void GlesRenderBackendImpl::beginStroke(const StrokeStyle& style) {
    style_ = style;
    if (!ready_) {
        return;
    }
    ScopedFboViewport scoped;
    clearFboZero(wetFbo_);
    checkGlError("beginStroke");
}

void GlesRenderBackendImpl::uploadDabInstances(const Dab* dabs, int n) noexcept {
    const std::size_t count = static_cast<std::size_t>(n);
    glBindBuffer(GL_ARRAY_BUFFER, instanceVbo_);
    if (count > instanceCapacity_) {
        instanceCapacity_ = count;
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(instanceCapacity_ * sizeof(Dab)),
                     dabs, GL_DYNAMIC_DRAW);
    } else {
        glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(count * sizeof(Dab)), dabs);
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void GlesRenderBackendImpl::stampWet(const Dab* dabs, int n) {
    if (!ready_ || dabs == nullptr || n <= 0) {
        return;
    }
    ScopedFboViewport scoped;

    uploadDabInstances(dabs, n);

    glBindFramebuffer(GL_FRAMEBUFFER, wetFbo_);
    glViewport(0, 0, canvasW_, canvasH_);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER);
    glColorMask(GL_TRUE, GL_FALSE, GL_FALSE, GL_FALSE);

    glEnable(GL_BLEND);
    glBlendEquation(GL_FUNC_ADD);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);

    glUseProgram(stampWetProg_);
    glUniform2f(stampWetCanvasSizeLoc_, static_cast<float>(canvasW_), static_cast<float>(canvasH_));
    glUniform1f(stampWetHardnessLoc_, style_.hardness);
    glUniform1f(stampWetGrainStrengthLoc_, std::max(0.0f, style_.grainStrength));

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, paperTex_);
    glUniform1i(stampWetPaperTexLoc_, 0);

    glBindVertexArray(vao_);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, n);
    glBindVertexArray(0);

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
    const int rw = clipped.x1 - clipped.x0;
    const int rh = clipped.y1 - clipped.y0;
    const float fw = static_cast<float>(canvasW_);
    const float fh = static_cast<float>(canvasH_);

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

        float color[3]{};
        unpackColorRgb(style_.rgba, color);
        glUniform3fv(commitWetColorLoc_, 1, color);
        glUniform1f(commitWetOpacityLoc_, std::clamp(style_.opacity, 0.0f, 1.0f));
        glUniform1i(commitWetEraseLoc_, style_.erase ? 1 : 0);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, wetTex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glUniform1i(commitWetTexLoc_, 0);

        glBindVertexArray(vao_);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glBindVertexArray(0);

        glBindTexture(GL_TEXTURE_2D, 0);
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

int GlesRenderBackendImpl::acquireFreePboSlot() noexcept {
    for (int i = 0; i < kPboRingSize; ++i) {
        if (!pboInUse_[static_cast<std::size_t>(i)]) {
            return i;
        }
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
    if (clipped.empty()) {
        entry.readyInCpu = true;
        readbacks_.emplace(ticket, std::move(entry));
        return ticket;
    }

    const int slot = acquireFreePboSlot();
    if (slot < 0) {
        return 0;
    }

    entry.pboSlot = slot;
    entry.copyW = clipped.x1 - clipped.x0;
    entry.copyH = clipped.y1 - clipped.y0;
    entry.localX = clipped.x0 - baseX;
    entry.localY = clipped.y0 - baseY;
    entry.readBytes = static_cast<std::size_t>(entry.copyW) *
                      static_cast<std::size_t>(entry.copyH) * kTileChannels;

    ScopedFboViewport scoped;
    glBindFramebuffer(GL_READ_FRAMEBUFFER, activeFbo_);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, pbo_[static_cast<std::size_t>(slot)]);
    glReadPixels(clipped.x0, clipped.y0, entry.copyW, entry.copyH,
                 GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);

    entry.fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    pboInUse_[static_cast<std::size_t>(slot)] = true;
    pboQueue_.push_back(ticket);
    readbacks_.emplace(ticket, std::move(entry));

    checkGlError("requestReadback");
    return ticket;
}

bool GlesRenderBackendImpl::pollReadback(ReadbackTicket t, std::uint8_t* out) {
    if (!ready_ || out == nullptr) {
        return false;
    }
    auto it = readbacks_.find(t);
    if (it == readbacks_.end()) {
        return false;
    }
    ReadbackEntry& entry = it->second;
    if (entry.readyInCpu) {
        if (entry.cpuPixels.size() == kTileBytes) {
            std::memcpy(out, entry.cpuPixels.data(), kTileBytes);
        } else {
            std::memset(out, 0, kTileBytes);
        }
        readbacks_.erase(it);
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
    checkGlError("pollReadback");
    return true;
}

void GlesRenderBackendImpl::flushReadbacks() {
    if (!ready_) {
        return;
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

void GlesRenderBackendImpl::compositeTile(Composite which, int tx, int ty, const std::uint8_t* pixels,
                                          float opacity, BlendMode mode) {
    if (!ready_ || pixels == nullptr) {
        return;
    }
    const float clampedOpacity = std::clamp(opacity, 0.0f, 1.0f);
    if (pixel_math::floatToByte(clampedOpacity) == 0) {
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
    const GLuint targetFbo = (which == Composite::Below) ? belowFbo_ : aboveFbo_;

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

    ScopedFboViewport scoped;
    const float fw = static_cast<float>(canvasW_);
    const float fh = static_cast<float>(canvasH_);
    const float tileW = static_cast<float>(kTileSize);
    const float du = static_cast<float>(copyW) / tileW;
    const float dv = static_cast<float>(copyH) / tileW;

    if (mode == BlendMode::Multiply) {
        // Ping-pong : copier la zone du composite courant dans pingPongTex_, puis fusion sans blend GL.
        glBindFramebuffer(GL_READ_FRAMEBUFFER, targetFbo);
        glBindTexture(GL_TEXTURE_2D, pingPongTex_);
        glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, clipped.x0, clipped.y0, copyW, copyH);
        glBindTexture(GL_TEXTURE_2D, 0);

        glBindFramebuffer(GL_FRAMEBUFFER, targetFbo);
        glViewport(0, 0, canvasW_, canvasH_);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_DITHER);
        glDisable(GL_BLEND);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

        glUseProgram(compositeMultiplyProg_);
        glUniform4f(compMulDstRectLoc_, static_cast<float>(clipped.x0),
                    static_cast<float>(clipped.y0), static_cast<float>(copyW), static_cast<float>(copyH));
        glUniform2f(compMulCanvasSizeLoc_, fw, fh);
        glUniform4f(compMulUvRectLoc_, 0.0f, 0.0f, du, dv);
        glUniform1f(compMulOpacityLoc_, clampedOpacity);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, workTileTex_);
        glUniform1i(compMulSrcTexLoc_, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, pingPongTex_);
        glUniform1i(compMulDstTexLoc_, 1);

        glBindVertexArray(vao_);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glBindVertexArray(0);

        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, 0);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, 0);
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, targetFbo);
        glViewport(0, 0, canvasW_, canvasH_);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_DITHER);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

        glUseProgram(compositeNormalProg_);
        glUniform4f(compNormDstRectLoc_, static_cast<float>(clipped.x0),
                    static_cast<float>(clipped.y0), static_cast<float>(copyW), static_cast<float>(copyH));
        glUniform2f(compNormCanvasSizeLoc_, fw, fh);
        glUniform4f(compNormUvRectLoc_, 0.0f, 0.0f, du, dv);
        glUniform1f(compNormOpacityLoc_, clampedOpacity);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, workTileTex_);
        glUniform1i(compNormSrcTexLoc_, 0);

        glBindVertexArray(vao_);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glBindVertexArray(0);

        glBindTexture(GL_TEXTURE_2D, 0);
        glDisable(GL_BLEND);
    }
    checkGlError("compositeTile");
}

void GlesRenderBackendImpl::endComposite(Composite which) {
    (void)which;
}

void GlesRenderBackendImpl::updateCanvasSamplingFilter(GLint filter) noexcept {
    if (filter == presentFilter_) {
        return;
    }
    presentFilter_ = filter;
    const GLuint texs[4] = {belowTex_, activeTex_, wetTex_, aboveTex_};
    for (GLuint tex : texs) {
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
    float viewCol[9]{};
    toColMajorMat3(viewRow, viewCol);

    if (!dirty.empty()) {
        const float xs[2] = {static_cast<float>(dirty.x0), static_cast<float>(dirty.x1)};
        const float ys[2] = {static_cast<float>(dirty.y0), static_cast<float>(dirty.y1)};
        float minX = 0.0f, maxX = 0.0f, minY = 0.0f, maxY = 0.0f;
        for (int iy = 0; iy < 2; ++iy) {
            for (int ix = 0; ix < 2; ++ix) {
                float px = 0.0f, py = 0.0f;
                transformPoint2D(viewRow, xs[ix], ys[iy], px, py);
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
        const int sx0 = std::max(0, static_cast<int>(std::floor(minX)));
        const int sy0 = std::max(0, static_cast<int>(std::floor(minY)));
        const int sx1 = std::min(vp[2], static_cast<int>(std::ceil(maxX)));
        const int sy1 = std::min(vp[3], static_cast<int>(std::ceil(maxY)));
        if (sx0 >= sx1 || sy0 >= sy1) {
            return;
        }
        glEnable(GL_SCISSOR_TEST);
        glScissor(vp[0] + sx0, vp[1] + (vp[3] - sy1), sx1 - sx0, sy1 - sy0);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }

    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_DITHER);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    // 1. Fond espace de travail (#262628 par défaut).
    float wsColor[3]{};
    unpackColorRgb(workspaceColor_, wsColor);
    glClearColor(wsColor[0], wsColor[1], wsColor[2], 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    // 2. Feuille papier + below + active (+ wet) + above en une passe.
    const float zoom = computeViewZoom(viewRow, canvasW_, canvasH_);
    updateCanvasSamplingFilter((zoom >= 1.0f - 1e-4f) ? GL_NEAREST : GL_LINEAR);

    float paperColor[3]{};
    float strokeColor[3]{};
    unpackColorRgb(paperColor_, paperColor);
    unpackColorRgb(style_.rgba, strokeColor);
    const float strokeOpacity = std::clamp(style_.opacity, 0.0f, 1.0f);

    glDisable(GL_BLEND);
    glUseProgram(presentCanvasProg_);
    glUniformMatrix3fv(presCanViewLoc_, 1, GL_FALSE, viewCol);
    glUniform2f(presCanCanvasSizeLoc_, static_cast<float>(canvasW_), static_cast<float>(canvasH_));
    glUniform2f(presCanViewportSizeLoc_, static_cast<float>(vp[2]), static_cast<float>(vp[3]));
    glUniform3fv(presCanPaperColorLoc_, 1, paperColor);
    glUniform3fv(presCanStrokeColorLoc_, 1, strokeColor);
    glUniform1f(presCanStrokeOpacityLoc_, strokeOpacity);
    glUniform1i(presCanStrokeEraseLoc_, style_.erase ? 1 : 0);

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

    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

    // 3. Tampons provisoires/prédits à l'écran uniquement (sans toucher wet ni active).
    if (screenOnlyDabs != nullptr && nScreenOnly > 0 &&
        pixel_math::floatToByte(strokeOpacity) > 0) {
        uploadDabInstances(screenOnlyDabs, nScreenOnly);

        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);

        glUseProgram(presentDabsProg_);
        glUniformMatrix3fv(presDabsViewLoc_, 1, GL_FALSE, viewCol);
        glUniform2f(presDabsViewportSizeLoc_, static_cast<float>(vp[2]), static_cast<float>(vp[3]));
        glUniform1f(presDabsHardnessLoc_, style_.hardness);
        glUniform1f(presDabsOpacityLoc_, strokeOpacity);
        glUniform3fv(presDabsColorLoc_, 1, style_.erase ? paperColor : strokeColor);
        glUniform1f(presDabsGrainStrengthLoc_, std::max(0.0f, style_.grainStrength));
        glUniform1i(presDabsPaperTexLoc_, 4);

        glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, nScreenOnly);
        glDisable(GL_BLEND);
    }

    glBindVertexArray(0);
    for (int unit = 4; unit >= 0; --unit) {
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
