#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "GlesRenderBackend.hpp"
#include "core/Engine.hpp"
#include "esquisse_engine.h"
#include "tiles/TileConstants.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef EGL_PLATFORM_SURFACELESS_MESA
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif

namespace esquisse {
namespace {

constexpr int kTileSize = static_cast<int>(kTileWidth);

class EglHeadlessContext {
public:
    ~EglHeadlessContext() { destroy(); }

    bool init(std::string& errorOut) {
        auto tryDisplay = [](EGLDisplay dpy) -> bool {
            if (dpy == EGL_NO_DISPLAY) {
                return false;
            }
            EGLint maj = 0, min = 0;
            if (!eglInitialize(dpy, &maj, &min)) {
                return false;
            }
            return true;
        };

        auto getPlatformDpy = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
            eglGetProcAddress("eglGetPlatformDisplayEXT"));
        if (getPlatformDpy != nullptr) {
            display_ = getPlatformDpy(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
            if (!tryDisplay(display_)) {
                display_ = EGL_NO_DISPLAY;
            }
        }
        if (display_ == EGL_NO_DISPLAY) {
            display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            if (!tryDisplay(display_)) {
                display_ = EGL_NO_DISPLAY;
                errorOut = "Impossible d'initialiser EGLDisplay";
                return false;
            }
        }

        if (!eglBindAPI(EGL_OPENGL_ES_API)) {
            errorOut = "eglBindAPI(EGL_OPENGL_ES_API) a échoué";
            destroy();
            return false;
        }

        const EGLint surfacelessAttribs[] = {
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
            EGL_NONE,
        };
        const EGLint pbufferAttribs[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
            EGL_NONE,
        };

        EGLConfig cfg = nullptr;
        EGLint numCfg = 0;
        bool usePbuffer = false;
        if (!eglChooseConfig(display_, surfacelessAttribs, &cfg, 1, &numCfg) || numCfg < 1) {
            if (!eglChooseConfig(display_, pbufferAttribs, &cfg, 1, &numCfg) || numCfg < 1) {
                errorOut = "Aucune configuration EGL GLES 3 disponible";
                destroy();
                return false;
            }
            usePbuffer = true;
        }

        const EGLint ctxAttribs[] = {
            EGL_CONTEXT_CLIENT_VERSION, 3,
            EGL_NONE,
        };
        context_ = eglCreateContext(display_, cfg, EGL_NO_CONTEXT, ctxAttribs);
        if (context_ == EGL_NO_CONTEXT) {
            errorOut = "eglCreateContext GLES 3 a échoué";
            destroy();
            return false;
        }

        if (!usePbuffer) {
            if (!eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, context_)) {
                usePbuffer = true;
            }
        }
        if (usePbuffer) {
            const EGLint pbSize[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
            surface_ = eglCreatePbufferSurface(display_, cfg, pbSize);
            if (surface_ == EGL_NO_SURFACE ||
                !eglMakeCurrent(display_, surface_, surface_, context_)) {
                errorOut = "eglMakeCurrent (surfaceless et pbuffer) a échoué";
                destroy();
                return false;
            }
        }

        GLint glMajor = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &glMajor);
        if (glMajor < 3) {
            errorOut = "Contexte GLES < 3.0";
            destroy();
            return false;
        }
        return true;
    }

    void destroy() {
        if (display_ != EGL_NO_DISPLAY) {
            eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (surface_ != EGL_NO_SURFACE) {
                eglDestroySurface(display_, surface_);
                surface_ = EGL_NO_SURFACE;
            }
            if (context_ != EGL_NO_CONTEXT) {
                eglDestroyContext(display_, context_);
                context_ = EGL_NO_CONTEXT;
            }
            eglTerminate(display_);
            display_ = EGL_NO_DISPLAY;
        }
    }

private:
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLSurface surface_ = EGL_NO_SURFACE;
    EGLContext context_ = EGL_NO_CONTEXT;
};

struct OffscreenTarget {
    GLuint tex = 0;
    GLuint fbo = 0;
    int w = 0;
    int h = 0;

    bool create(int width, int height) {
        w = width;
        h = height;
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindTexture(GL_TEXTURE_2D, 0);

        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
        return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }

    ~OffscreenTarget() {
        if (fbo != 0) {
            glDeleteFramebuffers(1, &fbo);
        }
        if (tex != 0) {
            glDeleteTextures(1, &tex);
        }
    }
};

class TimingBackend final : public RenderBackend {
public:
    RenderBackend* inner = nullptr;

    struct FrameStats {
        double stampWetGpuMs = 0.0;
        int stampWetCalls = 0;
        int stampWetDabs = 0;
        double presentGpuMs = 0.0;
        int presentCalls = 0;
        double strokeAddCpuMs = 0.0;
        double renderFrontCpuMs = 0.0;
    };

    FrameStats curFrame;
    std::vector<FrameStats> frames;
    double commitWetGpuMs = 0.0;
    int commitWetCalls = 0;

    void reset() {
        curFrame = {};
        frames.clear();
        commitWetGpuMs = 0.0;
        commitWetCalls = 0;
    }

    bool init(int canvasW, int canvasH) override {
        return inner ? inner->init(canvasW, canvasH) : false;
    }
    void release() override {
        if (inner) inner->release();
    }
    bool ready() const override {
        return inner ? inner->ready() : false;
    }
    void uploadActiveTile(int tx, int ty, const std::uint8_t* pixels) override {
        if (inner) inner->uploadActiveTile(tx, ty, pixels);
    }
    void beginStroke(const StrokeStyle& style) override {
        if (inner) inner->beginStroke(style);
    }
    void stampWet(const Dab* dabs, int n) override {
        if (!inner) return;
        glFinish();
        const auto t0 = std::chrono::steady_clock::now();
        inner->stampWet(dabs, n);
        glFinish();
        const auto t1 = std::chrono::steady_clock::now();
        curFrame.stampWetGpuMs += std::chrono::duration<double, std::milli>(t1 - t0).count();
        curFrame.stampWetCalls++;
        curFrame.stampWetDabs += n;
    }
    void clearWet(const CanvasRect& r) override {
        if (inner) inner->clearWet(r);
    }
    void commitWet(const CanvasRect& r) override {
        if (!inner) return;
        glFinish();
        const auto t0 = std::chrono::steady_clock::now();
        inner->commitWet(r);
        glFinish();
        const auto t1 = std::chrono::steady_clock::now();
        commitWetGpuMs += std::chrono::duration<double, std::milli>(t1 - t0).count();
        commitWetCalls++;
    }
    ReadbackTicket requestReadback(int tx, int ty) override {
        return inner ? inner->requestReadback(tx, ty) : 0;
    }
    bool pollReadback(ReadbackTicket t, std::uint8_t* out) override {
        return inner ? inner->pollReadback(t, out) : false;
    }
    void flushReadbacks() override {
        if (inner) inner->flushReadbacks();
    }
    void beginComposite(Composite which) override {
        if (inner) inner->beginComposite(which);
    }
    void compositeTile(Composite which, int tx, int ty, const std::uint8_t* pixels,
                       float opacity, BlendMode mode, const std::uint8_t* clipBase) override {
        if (inner) inner->compositeTile(which, tx, ty, pixels, opacity, mode, clipBase);
    }
    void endComposite(Composite which) override {
        if (inner) inner->endComposite(which);
    }
    void setActiveOpacity(float opacity) override {
        if (inner) inner->setActiveOpacity(opacity);
    }

    void setActiveClipped(bool clipped) override {
        if (inner) inner->setActiveClipped(clipped);
    }
    void uploadClipBaseTile(int tx, int ty, const std::uint8_t* pixels) override {
        if (inner) inner->uploadClipBaseTile(tx, ty, pixels);
    }
    void setFinalMode(bool enabled) override {
        if (inner) inner->setFinalMode(enabled);
    }
    void finalTileBegin(int tx, int ty) override {
        if (inner) inner->finalTileBegin(tx, ty);
    }
    void finalTileApply(const std::uint8_t* pixels, float opacity, BlendMode mode,
                        const std::uint8_t* clipBase) override {
        if (inner) inner->finalTileApply(pixels, opacity, mode, clipBase);
    }
    void finalTileEnd() override {
        if (inner) inner->finalTileEnd();
    }
    void stampDirect(const Dab* dabs, int n, const DirectParams& params) override {
        if (inner) inner->stampDirect(dabs, n, params);
    }
    void setSelectionActive(bool active) override {
        if (inner) inner->setSelectionActive(active);
    }
    void setSelectionTile(int tx, int ty, const std::uint8_t* cov) override {
        if (inner) inner->setSelectionTile(tx, ty, cov);
    }
    void setPresentOptions(const PresentOptions& options) override {
        if (inner) inner->setPresentOptions(options);
    }
    void present(const float view[9], const CanvasRect& dirty,
                 const Dab* screenOnlyDabs, int nScreenOnly) override {
        if (!inner) return;
        glFinish();
        const auto t0 = std::chrono::steady_clock::now();
        inner->present(view, dirty, screenOnlyDabs, nScreenOnly);
        glFinish();
        const auto t1 = std::chrono::steady_clock::now();
        curFrame.presentGpuMs += std::chrono::duration<double, std::milli>(t1 - t0).count();
        curFrame.presentCalls++;
    }
};

double getThreadCpuMs() {
    struct timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1000.0 + static_cast<double>(ts.tv_nsec) / 1e6;
}

struct StatSummary {
    double median = 0.0;
    double mean = 0.0;
    double p95 = 0.0;
};

StatSummary computeStats(std::vector<double> vals) {
    if (vals.empty()) return {};
    std::sort(vals.begin(), vals.end());
    double sum = 0.0;
    for (double v : vals) sum += v;
    StatSummary s;
    s.mean = sum / static_cast<double>(vals.size());
    s.median = vals[vals.size() / 2];
    std::size_t idx95 = static_cast<std::size_t>(std::ceil(0.95 * vals.size())) - 1;
    if (idx95 >= vals.size()) idx95 = vals.size() - 1;
    s.p95 = vals[idx95];
    return s;
}

class TempDir {
public:
    TempDir() {
        const char* base = std::getenv("TMPDIR");
        std::string tmpl = std::string((base != nullptr && *base != '\0') ? base : "/tmp") + "/esquisse_perf_XXXXXX";
        char* created = ::mkdtemp(&tmpl[0]);
        if (created == nullptr) {
            throw std::runtime_error("Impossible de créer un dossier temporaire");
        }
        path_ = created;
    }

    ~TempDir() {
        if (!path_.empty()) {
            DIR* dir = ::opendir(path_.c_str());
            if (dir) {
                struct dirent* entry = nullptr;
                while ((entry = ::readdir(dir)) != nullptr) {
                    const std::string name(entry->d_name);
                    if (name != "." && name != "..") {
                        const std::string child = path_ + "/" + name;
                        ::unlink(child.c_str());
                    }
                }
                ::closedir(dir);
            }
            ::rmdir(path_.c_str());
        }
    }

    const std::string& path() const { return path_; }
private:
    std::string path_;
};

} // namespace

TEST(GlesStrokePerfTest, StrokeBenchmark2s) {
    const char* runPerf = std::getenv("ESQUISSE_RUN_PERF");
    if (!runPerf || std::string(runPerf) != "1") {
        GTEST_SKIP() << "Définir ESQUISSE_RUN_PERF=1 pour exécuter le banc de mesure 2s";
    }

    EglHeadlessContext egl;
    std::string err;
    if (!egl.init(err)) {
        GTEST_SKIP() << "EGL non disponible: " << err;
    }

    constexpr int kCanvasW = 1200;
    constexpr int kCanvasH = 1920;
    constexpr int kScreenW = 1200;
    constexpr int kScreenH = 1920;

    auto gles = createGlesRenderBackend();
    ASSERT_NE(gles, nullptr);
    ASSERT_TRUE(gles->init(kCanvasW, kCanvasH));

    OffscreenTarget target;
    ASSERT_TRUE(target.create(kScreenW, kScreenH));
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, kScreenW, kScreenH);

    TimingBackend timing;
    timing.inner = gles.get();

    // Fond de lavis pré-peint sur active (40 tuiles de 256x256).
    std::vector<std::uint8_t> washTile(kTileBytes, 0);
    for (std::size_t i = 0; i < kTileBytes; i += 4) {
        // Lavis semi-transparent prémultiplié RGBA(0x20, 0x40, 0x60, 0x80)
        washTile[i + 0] = 0x20;
        washTile[i + 1] = 0x40;
        washTile[i + 2] = 0x60;
        washTile[i + 3] = 0x80;
    }
    const int txCount = (kCanvasW + kTileWidth - 1) / kTileWidth;
    const int tyCount = (kCanvasH + kTileHeight - 1) / kTileHeight;
    for (int ty = 0; ty < tyCount; ++ty) {
        for (int tx = 0; tx < txCount; ++tx) {
            timing.uploadActiveTile(tx, ty, washTile.data());
        }
    }

    // Vue fitToScreen (zoom = 0.92f)
    const float zoom = 0.92f;
    const float tx = 600.0f * (1.0f - zoom); // 48.0
    const float ty = 960.0f * (1.0f - zoom); // 76.8
    const float viewCanvasToScreen[9] = {
        zoom, 0.0f, tx,
        0.0f, zoom, ty,
        0.0f, 0.0f, 1.0f
    };
    const float invZoom = 1.0f / zoom;
    const float viewScreenToCanvas[9] = {
        invZoom, 0.0f, -tx * invZoom,
        0.0f, invZoom, -ty * invZoom,
        0.0f, 0.0f, 1.0f
    };

    struct BrushConfig {
        const char* name;
        int brush;
        float radius;
    };
    const std::vector<BrushConfig> configs = {
        {"Crayon 16px",     ES_BRUSH_PENCIL,     16.0f},
        {"Crayon 48px",     ES_BRUSH_PENCIL,     48.0f},
        {"Feutre 16px",     ES_BRUSH_MARKER,     16.0f},
        {"Feutre 48px",     ES_BRUSH_MARKER,     48.0f},
        {"Aquarelle 16px",  ES_BRUSH_WATERCOLOR, 16.0f},
        {"Aquarelle 48px",  ES_BRUSH_WATERCOLOR, 48.0f},
    };

    std::cout << "\n========================================================================================\n";
    std::cout << " BANC DE MESURE TRAIT 2s (120 frames @ 60Hz, 240 échantillons, 1200x1920, zoom 0.92)\n";
    std::cout << "========================================================================================\n";

    for (const auto& cfg : configs) {
        timing.reset();

        es_config engineCfg{};
        engineCfg.canvas_w = kCanvasW;
        engineCfg.canvas_h = kCanvasH;
        engineCfg.budget_bytes = 64 * 1024 * 1024;
        engineCfg.dp_per_px = 1.0f;

        Engine engine(engineCfg, &timing);
        TempDir dir;
        ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);

        // Trajectoire sinusoïdale ~720 px parcourus
        constexpr int kTotalFrames = 120;
        constexpr int kSamplesPerFrame = 2;
        constexpr int kTotalSamples = kTotalFrames * kSamplesPerFrame;

        std::vector<es_raw_sample> samples(kTotalSamples);
        for (int i = 0; i < kTotalSamples; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(kTotalSamples - 1);
            const float cx = 240.0f + 720.0f * u;
            const float cy = 960.0f + 100.0f * std::sin(u * 2.0f * 3.1415926535f * 2.0f);
            const float sx = zoom * cx + tx;
            const float sy = zoom * cy + ty;

            samples[i].sx = sx;
            samples[i].sy = sy;
            samples[i].t_ms = u * 2000.0;
            samples[i].pressure = 0.7f;
            samples[i].touch_major = -1.0f;
            samples[i].tilt = 0.0f;
            samples[i].orientation = 0.0f;
        }

        // Début du trait
        const uint32_t strokeColor = 0xFF1B365D; // bleu outremer
        ASSERT_EQ(engine.beginStroke(cfg.brush, cfg.radius, strokeColor, 0.85f, 42ULL,
                                     viewScreenToCanvas, &samples[0]), ES_OK);

        // Boucle des 120 frames
        for (int f = 0; f < kTotalFrames; ++f) {
            timing.curFrame = {};

            const es_raw_sample frameSamples[2] = {
                samples[f * 2 + 0],
                samples[f * 2 + 1]
            };

            const double tCpu0 = getThreadCpuMs();
            engine.addStrokeSamples(frameSamples, 2);
            const double tCpu1 = getThreadCpuMs();
            timing.curFrame.strokeAddCpuMs = tCpu1 - tCpu0;

            const double tCpu2 = getThreadCpuMs();
            const int nextIdx = std::min(f * 2 + 3, kTotalSamples - 1);
            const es_raw_sample predicted[2] = {samples[std::min(f * 2 + 2, kTotalSamples - 1)], samples[nextIdx]};
            engine.renderFront(viewCanvasToScreen, predicted, 2);
            const double tCpu3 = getThreadCpuMs();
            timing.curFrame.renderFrontCpuMs = tCpu3 - tCpu2;

            timing.frames.push_back(timing.curFrame);
        }

        // Fin du trait
        const double tEndCpu0 = getThreadCpuMs();
        engine.endStroke();
        const double tEndCpu1 = getThreadCpuMs();
        const double endStrokeCpuMs = tEndCpu1 - tEndCpu0;

        // Analyse statistique : frames 1..30 (début) vs 91..120 (fin)
        std::vector<double> gpuTotEarly, gpuTotLate;
        std::vector<double> presGpuEarly, presGpuLate;
        std::vector<double> stampGpuEarly, stampGpuLate;
        std::vector<double> cpuTotEarly, cpuTotLate;

        for (int f = 0; f < 30; ++f) {
            const auto& st = timing.frames[f];
            const double gpuTot = st.stampWetGpuMs + st.presentGpuMs;
            const double cpuTot = st.strokeAddCpuMs + st.renderFrontCpuMs;
            gpuTotEarly.push_back(gpuTot);
            presGpuEarly.push_back(st.presentGpuMs);
            stampGpuEarly.push_back(st.stampWetGpuMs);
            cpuTotEarly.push_back(cpuTot);
        }

        for (int f = 90; f < 120; ++f) {
            const auto& st = timing.frames[f];
            const double gpuTot = st.stampWetGpuMs + st.presentGpuMs;
            const double cpuTot = st.strokeAddCpuMs + st.renderFrontCpuMs;
            gpuTotLate.push_back(gpuTot);
            presGpuLate.push_back(st.presentGpuMs);
            stampGpuLate.push_back(st.stampWetGpuMs);
            cpuTotLate.push_back(cpuTot);
        }

        const auto statGpuEarly = computeStats(gpuTotEarly);
        const auto statGpuLate = computeStats(gpuTotLate);
        const auto statPresEarly = computeStats(presGpuEarly);
        const auto statPresLate = computeStats(presGpuLate);
        const auto statStampEarly = computeStats(stampGpuEarly);
        const auto statStampLate = computeStats(stampGpuLate);
        const auto statCpuEarly = computeStats(cpuTotEarly);
        const auto statCpuLate = computeStats(cpuTotLate);

        std::cout << "\n--- Configuration : " << cfg.name << " ---\n";
        std::cout << std::fixed << std::setprecision(2);
        std::cout << "  Frames  1..30 : GPU tot med=" << statGpuEarly.median
                  << " ms (pres=" << statPresEarly.median << ", stamp=" << statStampEarly.median
                  << "), p95=" << statGpuEarly.p95
                  << " ms | CPU med=" << statCpuEarly.median << " ms\n";
        std::cout << "  Frames 91..120: GPU tot med=" << statGpuLate.median
                  << " ms (pres=" << statPresLate.median << ", stamp=" << statStampLate.median
                  << "), p95=" << statGpuLate.p95
                  << " ms | CPU med=" << statCpuLate.median << " ms\n";
        std::cout << "  Croissance GPU (late/early) : "
                  << (statGpuEarly.median > 0.001 ? (statGpuLate.median / statGpuEarly.median) : 1.0) << "x\n";
        {
            double mx = 0.0;
            int presents = 0, adds = 0;
            for (const auto& st : timing.frames) {
                mx = std::max(mx, st.stampWetGpuMs + st.presentGpuMs);
                presents += st.presentCalls;
                adds += st.stampWetCalls;
            }
            std::vector<double> ae, al, re, rl;
            for (int f = 0; f < 30; ++f) { ae.push_back(timing.frames[f].strokeAddCpuMs); re.push_back(timing.frames[f].renderFrontCpuMs); }
            for (int f = 90; f < 120; ++f) { al.push_back(timing.frames[f].strokeAddCpuMs); rl.push_back(timing.frames[f].renderFrontCpuMs); }
            std::cout << "  CPU add 1..30=" << computeStats(ae).median << " 91..120=" << computeStats(al).median
                      << " | CPU renderFront (hors attente GPU) 1..30=" << computeStats(re).median << " 91..120=" << computeStats(rl).median << "\n";
            std::cout << "  max image GPU=" << mx << " ms, present=" << presents << "/120 images, stampWet=" << adds << " appels\n";
        }
        std::cout << "  commitWet GPU: " << timing.commitWetGpuMs << " ms (" << timing.commitWetCalls << " appel), "
                  << "endStroke CPU: " << endStrokeCpuMs << " ms\n";

        engine.closeDocument();
    }
    std::cout << "========================================================================================\n\n";

    gles->release();
}

// Peindre dans la sélection : le coût par image d'un trait avec une sélection active reste dans le budget du trait
// sans sélection (même banc, mêmes mesures). La sélection ne coûte qu'une lecture de texture R8 par pixel dans les
// programmes de fusion et d'affichage, et l'envoi de chaque tuile touchée une seule fois par trait.
TEST(GlesStrokePerfTest, StrokeWithActiveSelectionStaysWithinTheBudgetOfAPlainStroke) {
    EglHeadlessContext egl;
    std::string err;
    if (!egl.init(err)) {
        GTEST_SKIP() << "EGL non disponible: " << err;
    }
    constexpr int kCanvasW = 1200;
    constexpr int kCanvasH = 1920;
    auto gles = createGlesRenderBackend();
    ASSERT_NE(gles, nullptr);
    ASSERT_TRUE(gles->init(kCanvasW, kCanvasH));
    OffscreenTarget target;
    ASSERT_TRUE(target.create(kCanvasW, kCanvasH));
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, kCanvasW, kCanvasH);

    const float zoom = 0.92f;
    const float tx = 600.0f * (1.0f - zoom);
    const float ty = 960.0f * (1.0f - zoom);
    const float viewCanvasToScreen[9] = {zoom, 0.0f, tx, 0.0f, zoom, ty, 0.0f, 0.0f, 1.0f};
    const float invZoom = 1.0f / zoom;
    const float viewScreenToCanvas[9] = {invZoom, 0.0f, -tx * invZoom, 0.0f, invZoom, -ty * invZoom, 0.0f, 0.0f, 1.0f};

    struct Result {
        double gpuMedian = 0.0;
        double cpuMedian = 0.0;
        double endStrokeMs = 0.0;
    };
    auto run = [&](bool withSelection, int brush, float radius) -> Result {
        TimingBackend timing;
        timing.inner = gles.get();
        std::vector<std::uint8_t> wash(kTileBytes, 0);
        for (std::size_t i = 0; i < kTileBytes; i += 4) {
            wash[i + 0] = 0x20; wash[i + 1] = 0x40; wash[i + 2] = 0x60; wash[i + 3] = 0x80;
        }
        for (int j = 0; j < (kCanvasH + 255) / 256; ++j) {
            for (int i = 0; i < (kCanvasW + 255) / 256; ++i) {
                timing.uploadActiveTile(i, j, wash.data());
            }
        }
        es_config cfg{};
        cfg.canvas_w = kCanvasW;
        cfg.canvas_h = kCanvasH;
        cfg.budget_bytes = 64 * 1024 * 1024;
        cfg.dp_per_px = 1.0f;
        Engine engine(cfg, &timing);
        TempDir dir;
        EXPECT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
        if (withSelection) {
            // Rectangle au milieu de la toile, que le trait traverse (bords à demi couverts).
            const float poly[8] = {300.5f, 600.0f, 900.0f, 600.0f, 900.0f, 1300.0f, 300.5f, 1300.0f};
            EXPECT_EQ(engine.selectionLasso(poly, 4, 0), ES_OK);
        }
        constexpr int kFrames = 60;
        std::vector<es_raw_sample> samples(kFrames * 2);
        for (int i = 0; i < kFrames * 2; ++i) {
            const float u = static_cast<float>(i) / static_cast<float>(kFrames * 2 - 1);
            const float cx = 240.0f + 720.0f * u;
            const float cy = 960.0f + 100.0f * std::sin(u * 2.0f * 3.1415926535f * 2.0f);
            samples[i].sx = zoom * cx + tx;
            samples[i].sy = zoom * cy + ty;
            samples[i].t_ms = u * 1000.0;
            samples[i].pressure = 0.7f;
            samples[i].touch_major = -1.0f;
        }
        EXPECT_EQ(engine.beginStroke(brush, radius, 0xFF1B365D, 0.85f, 42ULL, viewScreenToCanvas, &samples[0]), ES_OK);
        std::vector<double> gpu, cpu;
        for (int f = 0; f < kFrames; ++f) {
            timing.curFrame = {};
            const es_raw_sample frameSamples[2] = {samples[f * 2], samples[f * 2 + 1]};
            const double c0 = getThreadCpuMs();
            engine.addStrokeSamples(frameSamples, 2);
            const double c1 = getThreadCpuMs();
            const es_raw_sample predicted[2] = {samples[std::min(f * 2 + 2, kFrames * 2 - 1)],
                                                samples[std::min(f * 2 + 3, kFrames * 2 - 1)]};
            engine.renderFront(viewCanvasToScreen, predicted, 2);
            const double c2 = getThreadCpuMs();
            gpu.push_back(timing.curFrame.stampWetGpuMs + timing.curFrame.presentGpuMs);
            cpu.push_back((c1 - c0) + (c2 - c1));
        }
        const double e0 = getThreadCpuMs();
        engine.endStroke();
        Result r;
        r.endStrokeMs = getThreadCpuMs() - e0;
        r.gpuMedian = computeStats(gpu).median;
        r.cpuMedian = computeStats(cpu).median;
        engine.closeDocument();
        return r;
    };

    const struct { const char* name; int brush; float radius; } cases[] = {
        {"Feutre 16px", ES_BRUSH_MARKER, 16.0f},
        {"Aquarelle 48px", ES_BRUSH_WATERCOLOR, 48.0f},
    };
    for (const auto& c : cases) {
        const Result plain = run(false, c.brush, c.radius);
        const Result masked = run(true, c.brush, c.radius);
        std::cout << std::fixed << std::setprecision(2) << "[Sélection] " << c.name
                  << " : GPU/image sans=" << plain.gpuMedian << " ms, avec=" << masked.gpuMedian
                  << " ms ; CPU/image sans=" << plain.cpuMedian << " ms, avec=" << masked.cpuMedian
                  << " ms ; endStroke sans=" << plain.endStrokeMs << " ms, avec=" << masked.endStrokeMs << " ms\n";
        // Budget : la sélection ne doit pas faire plus que doubler le coût d'une image (marge pour le bruit de Mesa).
        EXPECT_LE(masked.gpuMedian, plain.gpuMedian * 2.0 + 1.0) << c.name;
        EXPECT_LE(masked.cpuMedian, plain.cpuMedian * 2.0 + 1.0) << c.name;
    }
    gles->release();
}

} // namespace esquisse
