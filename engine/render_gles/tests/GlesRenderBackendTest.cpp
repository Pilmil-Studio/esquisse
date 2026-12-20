#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "GlesRenderBackend.hpp"
#include "../../tests/doc/test_temp_dir.hpp"
#include "core/Engine.hpp"
#include "render_cpu/CpuRenderBackend.hpp"
#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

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

        // 1. Priorité : EGL_PLATFORM_SURFACELESS_MESA.
        auto getPlatformDpy = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
            eglGetProcAddress("eglGetPlatformDisplayEXT"));
        if (getPlatformDpy != nullptr) {
            display_ = getPlatformDpy(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
            if (!tryDisplay(display_)) {
                display_ = EGL_NO_DISPLAY;
            }
        }
        // 2. Repli : eglGetDisplay standard.
        if (display_ == EGL_NO_DISPLAY) {
            display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            if (!tryDisplay(display_)) {
                display_ = EGL_NO_DISPLAY;
                errorOut = "Impossible d'initialiser un EGLDisplay (surfaceless ou défaut)";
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
            EGL_RED_SIZE, 8,
            EGL_GREEN_SIZE, 8,
            EGL_BLUE_SIZE, 8,
            EGL_ALPHA_SIZE, 8,
            EGL_NONE,
        };
        const EGLint pbufferAttribs[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
            EGL_RED_SIZE, 8,
            EGL_GREEN_SIZE, 8,
            EGL_BLUE_SIZE, 8,
            EGL_ALPHA_SIZE, 8,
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

class GlesRenderBackendTest : public ::testing::Test {
protected:
    void SetUp() override {
        std::string err;
        if (!egl_.init(err)) {
            GTEST_SKIP() << err;
        }
        gles_ = createGlesRenderBackend();
        ASSERT_NE(gles_, nullptr);
        EXPECT_FALSE(gles_->ready());
    }

    void TearDown() override {
        if (gles_) {
            gles_->release();
            gles_.reset();
        }
        egl_.destroy();
    }

    std::vector<std::uint8_t> readTileBlocking(int tx, int ty) {
        const ReadbackTicket ticket = gles_->requestReadback(tx, ty);
        EXPECT_NE(ticket, 0u);
        gles_->flushReadbacks();
        std::vector<std::uint8_t> out(kTileBytes, 0);
        EXPECT_TRUE(gles_->pollReadback(ticket, out.data()));
        return out;
    }

    EglHeadlessContext egl_;
    std::unique_ptr<GlesRenderBackend> gles_;
};

std::vector<std::uint8_t> extractCpuTile(const CpuRenderBackend& cpu, int tx, int ty) {
    std::vector<std::uint8_t> tile(kTileBytes, 0);
    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    const int x0 = std::max(0, baseX);
    const int y0 = std::max(0, baseY);
    const int x1 = std::min(cpu.canvasWidth(), baseX + kTileSize);
    const int y1 = std::min(cpu.canvasHeight(), baseY + kTileSize);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            const std::size_t srcIdx =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(cpu.canvasWidth()) +
                 static_cast<std::size_t>(x)) * 4u;
            const std::size_t dstIdx =
                (static_cast<std::size_t>(y - baseY) * kTileWidth +
                 static_cast<std::size_t>(x - baseX)) * 4u;
            for (std::size_t c = 0; c < 4u; ++c) {
                tile[dstIdx + c] = cpu.active()[srcIdx + c];
            }
        }
    }
    return tile;
}

void expectTilesNear(const std::vector<std::uint8_t>& actual,
                     const std::vector<std::uint8_t>& expected,
                     int tolerance,
                     const char* label) {
    ASSERT_FALSE(actual.empty());
    ASSERT_EQ(actual.size(), expected.size());
    int maxDiff = 0;
    int mismatchCount = 0;
    std::size_t firstBadIdx = 0;
    for (std::size_t i = 0; i < actual.size(); ++i) {
        const int diff = std::abs(static_cast<int>(actual[i]) - static_cast<int>(expected[i]));
        if (diff > maxDiff) {
            maxDiff = diff;
        }
        if (diff > tolerance) {
            if (mismatchCount == 0) {
                firstBadIdx = i;
            }
            ++mismatchCount;
        }
    }
    EXPECT_EQ(mismatchCount, 0)
        << label << " : maxDiff=" << maxDiff << " (tolérance=" << tolerance
        << "), premier écart à l'octet " << firstBadIdx
        << " (gles=" << static_cast<int>(actual[firstBadIdx])
        << ", cpu=" << static_cast<int>(expected[firstBadIdx]) << ")";
}

// Crée un FBO hors écran pour tester present() et lit ses pixels en origine haut-gauche.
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

    std::vector<std::uint8_t> readTopDown() const {
        std::vector<std::uint8_t> raw(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
        std::vector<std::uint8_t> topDown(raw.size());
        const std::size_t rowBytes = static_cast<std::size_t>(w) * 4u;
        for (int y = 0; y < h; ++y) {
            const std::size_t srcRow = static_cast<std::size_t>(h - 1 - y) * rowBytes;
            const std::size_t dstRow = static_cast<std::size_t>(y) * rowBytes;
            std::copy_n(raw.data() + srcRow, rowBytes, topDown.data() + dstRow);
        }
        return topDown;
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

TEST_F(GlesRenderBackendTest, MatchesCpuReferenceAcrossDabsStrokeClearAndErase) {
    constexpr int kW = 256;
    constexpr int kH = 256;
    ASSERT_TRUE(gles_->init(kW, kH));
    EXPECT_TRUE(gles_->ready());
    const GlesCapabilities caps = gles_->capabilities();
    EXPECT_TRUE(caps.halfFloatRenderable)
        << "Mesa GLES 3.2 devrait supporter R16F pour le masque humide";
    EXPECT_GE(caps.maxTextureSize, kW);

    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));

    // 1. Un tampon isolé.
    StrokeStyle sSingle{};
    sSingle.rgba = 0xFFCC4422u;
    sSingle.opacity = 0.8f;
    sSingle.hardness = 0.5f;
    sSingle.grainStrength = 0.0f;
    gles_->beginStroke(sSingle);
    cpu.beginStroke(sSingle);

    const Dab singleDab{40.5f, 40.5f, 12.0f, 0.7f, 0.0f};
    gles_->stampWet(&singleDab, 1);
    cpu.stampWet(&singleDab, 1);
    gles_->commitWet(CanvasRect{0, 0, kW, kH});
    cpu.commitWet(CanvasRect{0, 0, kW, kH});
    expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 1, "Un tampon");

    // 2. Trait de 200 tampons.
    StrokeStyle sStroke{};
    sStroke.rgba = 0xFFAA5511u;
    sStroke.opacity = 0.75f;
    sStroke.hardness = 0.4f;
    gles_->beginStroke(sStroke);
    cpu.beginStroke(sStroke);

    std::vector<Dab> stroke200;
    stroke200.reserve(200);
    for (int i = 0; i < 200; ++i) {
        const float t = static_cast<float>(i) / 199.0f;
        const float x = 20.0f + t * 210.0f;
        const float y = 130.0f + 25.0f * std::sin(t * 6.28318f);
        const float r = 4.0f + 5.0f * (1.0f - std::abs(2.0f * t - 1.0f));
        const float flow = 0.25f + 0.5f * t;
        stroke200.push_back(Dab{x, y, r, flow, 0.0f});
    }
    gles_->stampWet(stroke200.data(), static_cast<int>(stroke200.size()));
    cpu.stampWet(stroke200.data(), static_cast<int>(stroke200.size()));
    gles_->commitWet(CanvasRect{0, 90, kW, 180});
    cpu.commitWet(CanvasRect{0, 90, kW, 180});
    expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 1, "Trait 200 tampons");

    // 3. Annulation via clearWet ne modifie pas active.
    gles_->beginStroke(sSingle);
    cpu.beginStroke(sSingle);
    const Dab cancelDab{200.0f, 200.0f, 15.0f, 1.0f, 0.0f};
    gles_->stampWet(&cancelDab, 1);
    cpu.stampWet(&cancelDab, 1);
    gles_->clearWet(CanvasRect{180, 180, 220, 220});
    cpu.clearWet(CanvasRect{180, 180, 220, 220});
    gles_->commitWet(CanvasRect{180, 180, 220, 220});
    cpu.commitWet(CanvasRect{180, 180, 220, 220});
    expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 1, "clearWet sans commit");

    // 4. Gomme à couverture pleine puis gomme progressive sur le trait.
    StrokeStyle sEraseFull{};
    sEraseFull.opacity = 1.0f;
    sEraseFull.erase = true;
    sEraseFull.hardness = 1.0f;
    gles_->beginStroke(sEraseFull);
    cpu.beginStroke(sEraseFull);
    const Dab eraseCircle{40.5f, 40.5f, 14.0f, 1.0f, 0.0f};
    gles_->stampWet(&eraseCircle, 1);
    cpu.stampWet(&eraseCircle, 1);
    gles_->commitWet(CanvasRect{20, 20, 64, 64});
    cpu.commitWet(CanvasRect{20, 20, 64, 64});
    expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 1, "Gomme pleine");

    // 5. Gomme progressive sur la tuile déjà peinte (écart composé max ±2 : ±1 trait + ±1 gomme).
    StrokeStyle sEraseSoft{};
    sEraseSoft.opacity = 0.85f;
    sEraseSoft.erase = true;
    sEraseSoft.hardness = 0.6f;
    gles_->beginStroke(sEraseSoft);
    cpu.beginStroke(sEraseSoft);
    std::vector<Dab> eraseDabs;
    for (int i = 0; i < 20; ++i) {
        eraseDabs.push_back(Dab{40.0f + static_cast<float>(i) * 8.0f, 130.0f, 9.0f, 0.6f, 0.0f});
    }
    gles_->stampWet(eraseDabs.data(), static_cast<int>(eraseDabs.size()));
    cpu.stampWet(eraseDabs.data(), static_cast<int>(eraseDabs.size()));
    gles_->commitWet(CanvasRect{20, 110, 220, 160});
    cpu.commitWet(CanvasRect{20, 110, 220, 160});
    expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 2, "Gomme progressive sur trait");

    // 6. Gomme progressive sur une tuile identique téléversée (écart ±1).
    std::vector<std::uint8_t> solidTile(kTileBytes, 0);
    for (std::size_t p = 0; p < kTilePixels; ++p) {
        solidTile[p * 4u + 0] = 160;
        solidTile[p * 4u + 1] = 100;
        solidTile[p * 4u + 2] = 60;
        solidTile[p * 4u + 3] = 200;
    }
    gles_->uploadActiveTile(0, 0, solidTile.data());
    cpu.uploadActiveTile(0, 0, solidTile.data());
    gles_->beginStroke(sEraseSoft);
    cpu.beginStroke(sEraseSoft);
    gles_->stampWet(eraseDabs.data(), static_cast<int>(eraseDabs.size()));
    cpu.stampWet(eraseDabs.data(), static_cast<int>(eraseDabs.size()));
    gles_->commitWet(CanvasRect{20, 110, 220, 160});
    cpu.commitWet(CanvasRect{20, 110, 220, 160});
    expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 1, "Gomme progressive sur tuile");
}

// Tampons elliptiques (mode ombrage) : le shader tourne dans le repère du grand axe comme le rendu CPU.
TEST_F(GlesRenderBackendTest, EllipticalDabsMatchCpuReference) {
    constexpr int kW = 256;
    constexpr int kH = 256;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));

    StrokeStyle style{};
    style.rgba = 0xFF334455u;
    style.opacity = 0.9f;
    style.hardness = 0.5f;
    style.grainStrength = 0.0f;
    gles_->beginStroke(style);
    cpu.beginStroke(style);

    std::vector<Dab> dabs;
    dabs.push_back(Dab{60.5f, 60.5f, 24.0f, 0.8f, 0.0f, 0.4f});
    dabs.push_back(Dab{150.3f, 70.7f, 28.0f, 0.7f, 0.6f, 0.5f});
    dabs.push_back(Dab{70.0f, 170.0f, 26.0f, 0.9f, 1.5707963f, 0.35f});
    dabs.push_back(Dab{180.0f, 180.0f, 22.0f, 0.6f, 2.4f, 0.6f});
    dabs.push_back(Dab{128.0f, 128.0f, 12.0f, 0.8f, 1.0f, 1.0f}); // rond : l'angle ne change rien
    gles_->stampWet(dabs.data(), static_cast<int>(dabs.size()));
    cpu.stampWet(dabs.data(), static_cast<int>(dabs.size()));
    gles_->commitWet(CanvasRect{0, 0, kW, kH});
    cpu.commitWet(CanvasRect{0, 0, kW, kH});
    expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 2, "Tampons elliptiques");
}

TEST_F(GlesRenderBackendTest, DryBrushDabsMatchCpuReference) {
    ASSERT_TRUE(gles_->init(256, 256));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(256, 256));

    StrokeStyle style{};
    style.rgba = 0xFF334455u;
    style.hardness = 0.55f;
    gles_->beginStroke(style);
    cpu.beginStroke(style);

    const auto dry = static_cast<std::uint8_t>(TipShape::DryBrush);
    const Dab dabs[] = {
        {60.5f, 60.5f, 24.0f, 0.8f, 0.0f, 1.0f, dry},
        {150.3f, 70.7f, 28.0f, 0.7f, 0.6f, 0.5f, dry},
    };
    gles_->stampWet(dabs, 2);
    cpu.stampWet(dabs, 2);
    gles_->commitWet(CanvasRect{0, 0, 256, 256});
    cpu.commitWet(CanvasRect{0, 0, 256, 256});
    expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 2, "Pointe sèche");
}

TEST_F(GlesRenderBackendTest, AngledCornerDabsMatchCpuAcrossTileBoundary) {
    constexpr int width = 300;
    constexpr int height = 256;
    ASSERT_TRUE(gles_->init(width, height));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(width, height));
    cpu.setScreenSize(width, height);

    StrokeStyle style{};
    style.rgba = 0xFF334455u;
    style.hardness = 0.9f;
    gles_->beginStroke(style);
    cpu.beginStroke(style);

    const Dab dabs[] = {
        {232.5f, 60.5f, 22.0f, 0.8f, 0.785398f, 1.0f, static_cast<std::uint8_t>(TipShape::SquarePastel)},
        {232.5f, 170.5f, 22.0f, 0.8f, 0.785398f, 1.0f, static_cast<std::uint8_t>(TipShape::FlatBristles)},
    };

    OffscreenTarget target;
    ASSERT_TRUE(target.create(width, height));
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, width, height);
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    gles_->present(identity, CanvasRect{}, dabs, 2);
    cpu.present(identity, CanvasRect{}, dabs, 2);
    expectTilesNear(target.readTopDown(), cpu.screen(), 4, "Aperçu des pointes angulaires");

    gles_->stampWet(dabs, 2);
    cpu.stampWet(dabs, 2);
    gles_->commitWet(CanvasRect{0, 0, width, height});
    cpu.commitWet(CanvasRect{0, 0, width, height});
    expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 2, "Pointes angulaires");
    const auto right = readTileBlocking(1, 0);
    expectTilesNear(right, extractCpuTile(cpu, 1, 0), 2, "Coins dans la tuile voisine");
    EXPECT_GT(right[(60 * kTileWidth + 2) * 4 + 3], 0);
    bool flatCornerCrossesBoundary = false;
    for (int y = 160; y < 181; ++y) {
        flatCornerCrossesBoundary |= right[(y * kTileWidth) * 4 + 3] != 0;
    }
    EXPECT_TRUE(flatCornerCrossesBoundary);
}

TEST_F(GlesRenderBackendTest, Stacked500DabsAtSameSpotFlow03And005) {
    constexpr int kW = 256;
    constexpr int kH = 256;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));

    // 500 tampons au même endroit à flow 0,3 (opacité 0,6).
    StrokeStyle sHigh{};
    sHigh.rgba = 0xFF2288AAu;
    sHigh.opacity = 0.6f;
    sHigh.hardness = 0.7f;
    gles_->beginStroke(sHigh);
    cpu.beginStroke(sHigh);

    const Dab d3{64.5f, 64.5f, 10.0f, 0.3f, 0.0f};
    std::vector<Dab> dabs500(500, d3);
    gles_->stampWet(dabs500.data(), static_cast<int>(dabs500.size()));
    cpu.stampWet(dabs500.data(), static_cast<int>(dabs500.size()));
    gles_->commitWet(CanvasRect{48, 48, 80, 80});
    cpu.commitWet(CanvasRect{48, 48, 80, 80});

    // 500 tampons au même endroit à flow 0,05 (opacité 1,0).
    StrokeStyle sLow{};
    sLow.rgba = 0xFF113399u;
    sLow.opacity = 1.0f;
    sLow.hardness = 0.7f;
    gles_->beginStroke(sLow);
    cpu.beginStroke(sLow);

    const Dab d05{150.5f, 64.5f, 10.0f, 0.05f, 0.0f};
    std::vector<Dab> dabsLow(500, d05);
    gles_->stampWet(dabsLow.data(), static_cast<int>(dabsLow.size()));
    cpu.stampWet(dabsLow.data(), static_cast<int>(dabsLow.size()));
    gles_->commitWet(CanvasRect{134, 48, 166, 80});
    cpu.commitWet(CanvasRect{134, 48, 166, 80});

    const auto gt = readTileBlocking(0, 0);
    const auto ct = extractCpuTile(cpu, 0, 0);

    // Au cœur (couverture = 1) : flow 0.3 correspond à ±1, flow 0.05 atteint >= 253/255 en R16F
    // (sur R16F fp16, la troncature ROP sous 2^-11 plafonne vers 253 au lieu de 255 en uint16 CPU).
    const std::size_t c3 = (64u * kTileWidth + 64u) * 4u;
    for (int c = 0; c < 4; ++c) {
        EXPECT_NEAR(gt[c3 + c], ct[c3 + c], 1) << "Centre flow 0.3 canal " << c;
    }
    const std::size_t c05 = (64u * kTileWidth + 150u) * 4u;
    EXPECT_GE(gt[c05 + 3], 252);
    for (int c = 0; c < 4; ++c) {
        EXPECT_NEAR(gt[c05 + c], ct[c05 + c], 2) << "Centre flow 0.05 canal " << c;
    }

    // Sans tamponnement hors des deux disques : strictement transparent.
    const std::size_t outside = (10u * kTileWidth + 10u) * 4u;
    EXPECT_EQ(gt[outside + 3], 0);
}

TEST_F(GlesRenderBackendTest, PaperGrainModulatesStampWhenEnabled) {
    constexpr int kW = 256;
    constexpr int kH = 256;
    ASSERT_TRUE(gles_->init(kW, kH));

    StrokeStyle sNoGrain{};
    sNoGrain.rgba = 0xFF000000u;
    sNoGrain.opacity = 1.0f;
    sNoGrain.hardness = 1.0f;
    sNoGrain.grainStrength = 0.0f;
    gles_->beginStroke(sNoGrain);
    const Dab dab{64.0f, 64.0f, 24.0f, 0.8f, 0.0f};
    gles_->stampWet(&dab, 1);
    gles_->commitWet(CanvasRect{0, 0, kW, kH});
    const auto flat = readTileBlocking(0, 0);

    gles_->uploadActiveTile(0, 0, nullptr);

    StrokeStyle sGrain = sNoGrain;
    sGrain.grainStrength = 0.8f;
    gles_->beginStroke(sGrain);
    gles_->stampWet(&dab, 1);
    gles_->commitWet(CanvasRect{0, 0, kW, kH});
    const auto grained = readTileBlocking(0, 0);

    bool anyDifference = false;
    for (int y = 50; y < 78; ++y) {
        for (int x = 50; x < 78; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            EXPECT_LE(grained[idx + 3], flat[idx + 3]);
            if (grained[idx + 3] < flat[idx + 3]) {
                anyDifference = true;
            }
        }
    }
    EXPECT_TRUE(anyDifference) << "grainStrength > 0 doit moduler la couverture par le grain papier";
}

TEST_F(GlesRenderBackendTest, CompositesNormalAndMultiplyMatchCpu) {
    constexpr int kW = 512;
    constexpr int kH = 512;
    ASSERT_TRUE(gles_->init(kW, kH));

    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));
    cpu.setScreenSize(kW, kH);

    auto makeTile = [](std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a, int x0, int y0) {
        std::vector<std::uint8_t> tile(kTileBytes, 0);
        for (int y = y0; y < std::min(kTileSize, y0 + 120); ++y) {
            for (int x = x0; x < std::min(kTileSize, x0 + 120); ++x) {
                const std::size_t idx =
                    (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
                tile[idx + 0] = r;
                tile[idx + 1] = g;
                tile[idx + 2] = b;
                tile[idx + 3] = a;
            }
        }
        return tile;
    };

    // 3 calques pour Below (tuiles (0,0), (1,0), (0,1)) en Normal puis Multiply.
    const auto l0t0 = makeTile(200, 120, 60, 220, 10, 10);
    const auto l0t1 = makeTile(80, 180, 140, 200, 5, 20);
    const auto l1t0 = makeTile(40, 100, 200, 200, 40, 40);
    const auto l1t2 = makeTile(180, 40, 90, 190, 30, 15);
    const auto l2t0 = makeTile(160, 210, 90, 210, 20, 30);
    const auto l2t1 = makeTile(220, 180, 60, 220, 15, 25);

    auto runComposite = [&](RenderBackend& rb) {
        rb.beginComposite(RenderBackend::Composite::Below);
        rb.compositeTile(RenderBackend::Composite::Below, 0, 0, l0t0.data(), 1.0f, BlendMode::Normal, nullptr);
        rb.compositeTile(RenderBackend::Composite::Below, 1, 0, l0t1.data(), 0.9f, BlendMode::Normal, nullptr);
        rb.compositeTile(RenderBackend::Composite::Below, 0, 0, l1t0.data(), 0.65f, BlendMode::Normal, nullptr);
        rb.compositeTile(RenderBackend::Composite::Below, 0, 1, l1t2.data(), 0.8f, BlendMode::Normal, nullptr);
        rb.compositeTile(RenderBackend::Composite::Below, 0, 0, l2t0.data(), 0.75f, BlendMode::Multiply, nullptr);
        rb.compositeTile(RenderBackend::Composite::Below, 1, 0, l2t1.data(), 0.55f, BlendMode::Multiply, nullptr);
        rb.endComposite(RenderBackend::Composite::Below);

        rb.beginComposite(RenderBackend::Composite::Above);
        rb.compositeTile(RenderBackend::Composite::Above, 0, 0, l1t0.data(), 0.5f, BlendMode::Normal, nullptr);
        rb.compositeTile(RenderBackend::Composite::Above, 0, 0, l2t0.data(), 0.8f, BlendMode::Multiply, nullptr);
        rb.endComposite(RenderBackend::Composite::Above);
    };

    runComposite(*gles_);
    runComposite(cpu);

    OffscreenTarget target;
    ASSERT_TRUE(target.create(kW, kH));
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, kW, kH);

    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    gles_->present(identity, CanvasRect{}, nullptr, 0);
    cpu.present(identity, CanvasRect{}, nullptr, 0);

    const std::vector<std::uint8_t> glScreen = target.readTopDown();
    const std::vector<std::uint8_t>& cpuScreen = cpu.screen();
    ASSERT_EQ(glScreen.size(), cpuScreen.size());

    // Hors grain papier (±1..2), les composites Normal + Multiply sur 3 calques doivent correspondre à ±2.
    int maxDiff = 0;
    int mismatches = 0;
    for (std::size_t i = 0; i < glScreen.size(); ++i) {
        const int diff = std::abs(static_cast<int>(glScreen[i]) - static_cast<int>(cpuScreen[i]));
        maxDiff = std::max(maxDiff, diff);
        if (diff > 2) {
            ++mismatches;
        }
    }
    EXPECT_EQ(mismatches, 0) << "Composites Normal/Multiply : maxDiff=" << maxDiff;
}

TEST_F(GlesRenderBackendTest, PresentIdentityAndRotatedZoomedMatchesCpu) {
    constexpr int kCanvasW = 64;
    constexpr int kCanvasH = 64;
    constexpr int kScreenW = 128;
    constexpr int kScreenH = 128;

    ASSERT_TRUE(gles_->init(kCanvasW, kCanvasH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kCanvasW, kCanvasH));
    cpu.setScreenSize(kScreenW, kScreenH);

    // Remplir une zone connue sur below, active (+ wet), above et screenOnlyDabs.
    std::vector<std::uint8_t> tile(kTileBytes, 0);
    for (int y = 8; y < 32; ++y) {
        for (int x = 8; x < 32; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            tile[i + 0] = 200;
            tile[i + 1] = 40;
            tile[i + 2] = 40;
            tile[i + 3] = 255;
        }
    }
    gles_->uploadActiveTile(0, 0, tile.data());
    cpu.uploadActiveTile(0, 0, tile.data());

    StrokeStyle style{};
    style.rgba = 0xFF208040u;
    style.opacity = 0.8f;
    style.hardness = 1.0f;
    gles_->beginStroke(style);
    cpu.beginStroke(style);
    const Dab wetDab{44.0f, 20.0f, 6.0f, 1.0f, 0.0f};
    gles_->stampWet(&wetDab, 1);
    cpu.stampWet(&wetDab, 1);
    const Dab screenOnly{20.0f, 48.0f, 5.0f, 1.0f, 0.0f};

    OffscreenTarget target;
    ASSERT_TRUE(target.create(kScreenW, kScreenH));

    // 1. Vue identité : vérifier la feuille [0, 64) x [0, 64) vs CPU et le fond workspace #262628 autour.
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, kScreenW, kScreenH);
    gles_->present(identity, CanvasRect{}, &screenOnly, 1);
    cpu.present(identity, CanvasRect{}, &screenOnly, 1);

    std::vector<std::uint8_t> glPixels = target.readTopDown();
    for (int y = 1; y < kCanvasH - 1; ++y) {
        for (int x = 1; x < kCanvasW - 1; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kScreenW + static_cast<std::size_t>(x)) * 4u;
            for (int c = 0; c < 4; ++c) {
                EXPECT_NEAR(glPixels[idx + c], cpu.screen()[idx + c], 2)
                    << "Identité à (" << x << ", " << y << ") canal " << c;
            }
        }
    }
    // Hors feuille : espace de travail #262628.
    const std::size_t wsIdx = (100u * kScreenW + 100u) * 4u;
    EXPECT_EQ(glPixels[wsIdx + 0], 0x26u);
    EXPECT_EQ(glPixels[wsIdx + 1], 0x26u);
    EXPECT_EQ(glPixels[wsIdx + 2], 0x28u);
    EXPECT_EQ(glPixels[wsIdx + 3], 0xFFu);

    // 2. Rotation 90° + zoom ×2 : sx = -2*cy + 128, sy = 2*cx.
    // La toile [0, 64) x [0, 64) couvre exactement tout l'écran [0, 128) x [0, 128).
    const float rot90Zoom2[9] = {
        0.0f, -2.0f, 128.0f,
        2.0f,  0.0f,   0.0f,
        0.0f,  0.0f,   1.0f,
    };
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, kScreenW, kScreenH);
    gles_->present(rot90Zoom2, CanvasRect{}, &screenOnly, 1);
    cpu.present(rot90Zoom2, CanvasRect{}, &screenOnly, 1);

    glPixels = target.readTopDown();
    for (int y = 2; y < kScreenH - 2; ++y) {
        for (int x = 2; x < kScreenW - 2; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kScreenW + static_cast<std::size_t>(x)) * 4u;
            for (int c = 0; c < 4; ++c) {
                EXPECT_NEAR(glPixels[idx + c], cpu.screen()[idx + c], 2)
                    << "Rot90+Zoom2 à (" << x << ", " << y << ") canal " << c;
            }
        }
    }

    // 3. Test dirty rect : ne modifie pas les pixels hors dirty.
    PresentOptions dirtyOpts{};
    dirtyOpts.workspaceColor = 0xFF101010u;
    gles_->setPresentOptions(dirtyOpts);
    gles_->present(identity, CanvasRect{8, 8, 24, 24}, nullptr, 0);
    glPixels = target.readTopDown();
    // (100, 100) hors dirty garde l'ancienne couleur (issue du rot90Zoom2 = papier #F7F4EE + grain).
    EXPECT_NEAR(glPixels[wsIdx + 0], cpu.screen()[wsIdx + 0], 2);

    // 4. Test zoom < 1 (GL_LINEAR) : un damier 1x1 réduit à 0.5x se moyenne autour de 128.
    gles_->setPresentOptions(PresentOptions{});
    std::vector<std::uint8_t> checkerTile(kTileBytes, 0);
    for (int y = 0; y < kCanvasH; ++y) {
        for (int x = 0; x < kCanvasW; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            const std::uint8_t v = ((x + y) & 1) ? 255 : 0;
            checkerTile[idx + 0] = v;
            checkerTile[idx + 1] = v;
            checkerTile[idx + 2] = v;
            checkerTile[idx + 3] = 255;
        }
    }
    gles_->uploadActiveTile(0, 0, checkerTile.data());
    gles_->clearWet(CanvasRect{0, 0, kCanvasW, kCanvasH});
    const float zoomHalf[9] = {0.5f, 0.0f, 0.0f, 0.0f, 0.5f, 0.0f, 0.0f, 0.0f, 1.0f};
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, kScreenW, kScreenH);
    gles_->present(zoomHalf, CanvasRect{}, nullptr, 0);
    glPixels = target.readTopDown();
    const std::size_t midIdx = (16u * kScreenW + 16u) * 4u;
    EXPECT_GT(glPixels[midIdx + 0], 60);
    EXPECT_LT(glPixels[midIdx + 0], 200);
}

TEST_F(GlesRenderBackendTest, EdgeTilesNonMultipleOf256UploadReadbackAndComposite) {
    constexpr int kW = 300;
    constexpr int kH = 200;
    ASSERT_TRUE(gles_->init(kW, kH));

    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));
    cpu.setScreenSize(kW, kH);

    // Tuile de bord (1, 0) couvrant x=[256..300), y=[0..200).
    std::vector<std::uint8_t> edgeTile(kTileBytes, 0);
    for (int y = 0; y < kTileSize; ++y) {
        for (int x = 0; x < kTileSize; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            edgeTile[idx + 0] = static_cast<std::uint8_t>((x * 3) & 0xFF);
            edgeTile[idx + 1] = static_cast<std::uint8_t>((y * 5) & 0xFF);
            edgeTile[idx + 2] = 180;
            edgeTile[idx + 3] = 220;
        }
    }

    gles_->uploadActiveTile(1, 0, edgeTile.data());
    cpu.uploadActiveTile(1, 0, edgeTile.data());
    expectTilesNear(readTileBlocking(1, 0), extractCpuTile(cpu, 1, 0), 0, "Relecture tuile de bord (1,0)");

    // Effacement via uploadActiveTile(1, 0, nullptr).
    gles_->uploadActiveTile(1, 0, nullptr);
    cpu.uploadActiveTile(1, 0, nullptr);
    expectTilesNear(readTileBlocking(1, 0), extractCpuTile(cpu, 1, 0), 0, "Effacement tuile de bord (1,0)");

    // Composite Normal + Multiply sur la tuile de bord (1, 0).
    gles_->beginComposite(RenderBackend::Composite::Below);
    cpu.beginComposite(RenderBackend::Composite::Below);
    gles_->compositeTile(RenderBackend::Composite::Below, 1, 0, edgeTile.data(), 0.7f, BlendMode::Normal, nullptr);
    cpu.compositeTile(RenderBackend::Composite::Below, 1, 0, edgeTile.data(), 0.7f, BlendMode::Normal, nullptr);
    gles_->compositeTile(RenderBackend::Composite::Below, 1, 0, edgeTile.data(), 0.6f, BlendMode::Multiply, nullptr);
    cpu.compositeTile(RenderBackend::Composite::Below, 1, 0, edgeTile.data(), 0.6f, BlendMode::Multiply, nullptr);
    gles_->endComposite(RenderBackend::Composite::Below);
    cpu.endComposite(RenderBackend::Composite::Below);

    OffscreenTarget target;
    ASSERT_TRUE(target.create(kW, kH));
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, kW, kH);
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    gles_->present(identity, CanvasRect{}, nullptr, 0);
    cpu.present(identity, CanvasRect{}, nullptr, 0);

    const auto glScreen = target.readTopDown();
    for (int y = 0; y < kH; ++y) {
        for (int x = 256; x < kW; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kW + static_cast<std::size_t>(x)) * 4u;
            for (int c = 0; c < 4; ++c) {
                EXPECT_NEAR(glScreen[idx + c], cpu.screen()[idx + c], 2)
                    << "Tuile de bord à (" << x << ", " << y << ") canal " << c;
            }
        }
    }
}

TEST_F(GlesRenderBackendTest, ReadbackRing20RequestsInOrderAndExact) {
    constexpr int kW = 512;
    constexpr int kH = 512;
    ASSERT_TRUE(gles_->init(kW, kH));

    struct RequestData {
        ReadbackTicket ticket = 0;
        std::vector<std::uint8_t> expected;
    };

    std::vector<RequestData> requests;
    requests.reserve(20);

    for (int i = 0; i < 20; ++i) {
        const int tx = i % 2;
        const int ty = (i / 2) % 2;
        std::vector<std::uint8_t> tile(kTileBytes, 0);
        const std::uint8_t r = static_cast<std::uint8_t>(10 + i * 11);
        const std::uint8_t g = static_cast<std::uint8_t>(20 + i * 7);
        const std::uint8_t b = static_cast<std::uint8_t>(240 - i * 9);
        const std::uint8_t a = 255;
        for (std::size_t p = 0; p < kTilePixels; ++p) {
            tile[p * 4u + 0] = r;
            tile[p * 4u + 1] = g;
            tile[p * 4u + 2] = b;
            tile[p * 4u + 3] = a;
        }
        gles_->uploadActiveTile(tx, ty, tile.data());
        const ReadbackTicket ticket = gles_->requestReadback(tx, ty);
        ASSERT_NE(ticket, 0u);
        requests.push_back(RequestData{ticket, std::move(tile)});
    }

    gles_->flushReadbacks();

    std::vector<std::uint8_t> actual(kTileBytes, 0);
    for (int i = 0; i < 20; ++i) {
        ASSERT_TRUE(gles_->pollReadback(requests[static_cast<std::size_t>(i)].ticket, actual.data()))
            << "Ticket " << i << " non disponible après flushReadbacks";
        EXPECT_EQ(actual, requests[static_cast<std::size_t>(i)].expected)
            << "Contenu relu incorrect pour la demande " << i;
        // Usage unique vérifié.
        EXPECT_FALSE(gles_->pollReadback(requests[static_cast<std::size_t>(i)].ticket, actual.data()));
    }
}

TEST_F(GlesRenderBackendTest, DeferredReadbacksDrainViaPollWithoutFlush) {
    ASSERT_TRUE(gles_->init(1024, 1024));

    struct RequestData {
        ReadbackTicket ticket;
        std::vector<std::uint8_t> expected;
    };
    std::vector<RequestData> requests;
    requests.reserve(16);

    for (int i = 0; i < 16; ++i) {
        const int tx = i % 4;
        const int ty = i / 4;
        std::vector<std::uint8_t> tile(kTileBytes, 0);
        const std::uint8_t r = static_cast<std::uint8_t>(15 + i * 13);
        const std::uint8_t g = static_cast<std::uint8_t>(30 + i * 9);
        const std::uint8_t b = static_cast<std::uint8_t>(235 - i * 11);
        for (std::size_t p = 0; p < kTilePixels; ++p) {
            tile[p * 4u + 0] = r;
            tile[p * 4u + 1] = g;
            tile[p * 4u + 2] = b;
            tile[p * 4u + 3] = 255;
        }
        gles_->uploadActiveTile(tx, ty, tile.data());
        const ReadbackTicket ticket = gles_->requestReadback(tx, ty);
        ASSERT_NE(ticket, 0u);
        requests.push_back(RequestData{ticket, std::move(tile)});
    }

    std::vector<std::uint8_t> actual(kTileBytes, 0);
    for (int i = 0; i < 16; ++i) {
        bool got = false;
        for (int attempt = 0; attempt < 256; ++attempt) {
            glFinish();
            if (gles_->pollReadback(requests[static_cast<std::size_t>(i)].ticket, actual.data())) {
                got = true;
                break;
            }
        }
        ASSERT_TRUE(got) << "Ticket différé " << i << " non reçu via pollReadback sans flushReadbacks";
        EXPECT_EQ(actual, requests[static_cast<std::size_t>(i)].expected)
            << "Contenu relu incorrect pour la demande différée " << i;
    }
}

TEST_F(GlesRenderBackendTest, OverlapFlushKeepsTicketOrderSoFifoPollingNeverStalls) {
    // 8 × 4 tuiles. Rangée 0 : relectures émises (anneau de 8 plein) ; rangées 1 et 2 : différées.
    ASSERT_TRUE(gles_->init(2048, 1024));
    auto makeSolidTile = [](std::uint8_t r, std::uint8_t g, std::uint8_t b) {
        std::vector<std::uint8_t> tile(kTileBytes, 0);
        for (std::size_t p = 0; p < kTilePixels; ++p) {
            tile[p * 4u + 0] = r;
            tile[p * 4u + 1] = g;
            tile[p * 4u + 2] = b;
            tile[p * 4u + 3] = 255;
        }
        return tile;
    };
    std::vector<ReadbackTicket> tickets;
    std::vector<std::vector<std::uint8_t>> expected;
    for (int i = 0; i < 24; ++i) {
        auto tile = makeSolidTile(static_cast<std::uint8_t>(10 + i * 9), static_cast<std::uint8_t>(200 - i * 5), 90);
        gles_->uploadActiveTile(i % 8, i / 8, tile.data());
        expected.push_back(std::move(tile));
    }
    for (int i = 0; i < 24; ++i) {
        const ReadbackTicket t = gles_->requestReadback(i % 8, i / 8);
        ASSERT_NE(t, 0u);
        tickets.push_back(t);
    }

    // Écriture sur toute la rangée 2 (8 tuiles différées, les plus récentes) : avant correction, elles prenaient
    // les 8 emplacements et la tête de file (rangée 1, différée) ne pouvait plus partir sans flushReadbacks.
    StrokeStyle style{};
    style.rgba = 0xFF0000FFu;
    style.opacity = 1.0f;
    style.hardness = 1.0f;
    gles_->beginStroke(style);
    std::vector<Dab> dabs;
    for (int x = 0; x < 8; ++x) {
        dabs.push_back(Dab{static_cast<float>(x * 256 + 128), 640.0f, 100.0f, 1.0f, 0.0f});
    }
    gles_->stampWet(dabs.data(), static_cast<int>(dabs.size()));
    gles_->commitWet(CanvasRect{0, 512, 2048, 768});

    std::vector<std::uint8_t> actual(kTileBytes, 0);
    for (int i = 0; i < 24; ++i) {
        bool got = false;
        for (int attempt = 0; attempt < 64 && !got; ++attempt) {
            glFinish();
            gles_->pumpReadbacks();
            got = gles_->pollReadback(tickets[static_cast<std::size_t>(i)], actual.data());
        }
        ASSERT_TRUE(got) << "File bloquée sur le ticket " << i << " (sans flushReadbacks)";
        EXPECT_EQ(actual, expected[static_cast<std::size_t>(i)]) << "Contenu d'avant l'écriture attendu, tuile " << i;
    }
}

// Profil d'appareil : un anneau de 4 comme de 32 emplacements relit correctement 100 tuiles, dans l'ordre.
TEST_F(GlesRenderBackendTest, ReadbackRingOf4And32ReadsHundredTiles) {
    for (const int ring : {4, 32}) {
        gles_->release();
        gles_->setReadbackRingSize(ring);
        ASSERT_TRUE(gles_->init(2560, 2560)) << "anneau " << ring;   // 10 × 10 tuiles
        std::vector<ReadbackTicket> tickets;
        std::vector<std::vector<std::uint8_t>> expected;
        for (int i = 0; i < 100; ++i) {
            std::vector<std::uint8_t> tile(kTileBytes, 0);
            for (std::size_t p = 0; p < kTilePixels; ++p) {
                tile[p * 4u + 0] = static_cast<std::uint8_t>(i * 2);
                tile[p * 4u + 1] = static_cast<std::uint8_t>(255 - i);
                tile[p * 4u + 2] = static_cast<std::uint8_t>((p >> 8) & 0xFFu);
                tile[p * 4u + 3] = 255;
            }
            gles_->uploadActiveTile(i % 10, i / 10, tile.data());
            expected.push_back(std::move(tile));
        }
        for (int i = 0; i < 100; ++i) {
            const ReadbackTicket t = gles_->requestReadback(i % 10, i / 10);
            ASSERT_NE(t, 0u);
            tickets.push_back(t);
        }
        std::vector<std::uint8_t> actual(kTileBytes, 0);
        for (int i = 0; i < 100; ++i) {
            bool got = false;
            for (int attempt = 0; attempt < 64 && !got; ++attempt) {
                glFinish();
                gles_->pumpReadbacks();
                got = gles_->pollReadback(tickets[static_cast<std::size_t>(i)], actual.data());
            }
            ASSERT_TRUE(got) << "anneau " << ring << ", ticket " << i;
            EXPECT_EQ(actual, expected[static_cast<std::size_t>(i)]) << "anneau " << ring << ", tuile " << i;
        }
    }
}

// Historique GPU (évolution 17, phase 4) : copie, échange et relecture (immédiate et différée) des emplacements,
// y compris pour une tuile coupée au bord de la toile.
TEST_F(GlesRenderBackendTest, GpuSnapshotAtlasCopySwapAndReadback) {
    gles_->release();
    gles_->setGpuSnapshotCapacity(8);
    ASSERT_TRUE(gles_->init(640, 384));   // 3 × 2 tuiles, la colonne 2 et la rangée 1 coupées à 128 px
    ASSERT_EQ(gles_->gpuSnapshotCapacity(), 8);

    auto makeTile = [](std::uint8_t seed) {
        std::vector<std::uint8_t> tile(kTileBytes, 0);
        for (std::size_t p = 0; p < kTilePixels; ++p) {
            tile[p * 4u + 0] = static_cast<std::uint8_t>(seed + (p & 0x3Fu));
            tile[p * 4u + 1] = static_cast<std::uint8_t>(seed * 3u);
            tile[p * 4u + 2] = static_cast<std::uint8_t>((p >> 8) & 0xFFu);
            tile[p * 4u + 3] = 255;
        }
        return tile;
    };
    // Ce que la toile garde d'une tuile coupée : rien hors de [0, w) × [0, h).
    auto clipTile = [](std::vector<std::uint8_t> tile, int w, int h) {
        for (int y = 0; y < kTileSize; ++y) {
            for (int x = 0; x < kTileSize; ++x) {
                if (x >= w || y >= h) {
                    std::memset(tile.data() + (static_cast<std::size_t>(y) * kTileSize + x) * 4u, 0, 4);
                }
            }
        }
        return tile;
    };
    auto readActive = [&](int tx, int ty) {
        const ReadbackTicket t = gles_->requestReadback(tx, ty);
        gles_->flushReadbacks();
        std::vector<std::uint8_t> out(kTileBytes, 0);
        EXPECT_TRUE(gles_->pollReadback(t, out.data()));
        return out;
    };
    auto readSlot = [&](int slot, int tx, int ty) {
        std::vector<std::uint8_t> out(kTileBytes, 0);
        EXPECT_TRUE(gles_->readGpuSnapshotNow(slot, tx, ty, out.data()));
        return out;
    };

    for (const auto [tx, ty, w, h] : {std::array<int, 4>{1, 0, 256, 256}, std::array<int, 4>{2, 1, 128, 128}}) {
        const auto a = clipTile(makeTile(static_cast<std::uint8_t>(10 + tx)), w, h);
        const auto b = clipTile(makeTile(static_cast<std::uint8_t>(90 + tx)), w, h);
        const int slot = 3 + tx;

        gles_->uploadActiveTile(tx, ty, a.data());
        gles_->gpuSnapshotTile(slot, tx, ty);
        gles_->uploadActiveTile(tx, ty, b.data());
        EXPECT_EQ(readSlot(slot, tx, ty), a) << "copie, tuile " << tx << "," << ty;

        gles_->gpuSwapTile(slot, tx, ty);
        EXPECT_EQ(readActive(tx, ty), a) << "échange (actif), tuile " << tx << "," << ty;
        EXPECT_EQ(readSlot(slot, tx, ty), b) << "échange (emplacement), tuile " << tx << "," << ty;

        // Relecture différée : elle rend le contenu au moment de la demande, même si l'emplacement est réécrit.
        const ReadbackTicket t = gles_->requestGpuSnapshotReadback(slot, tx, ty);
        ASSERT_NE(t, 0u);
        gles_->gpuSnapshotTile(slot, tx, ty);   // l'emplacement reçoit maintenant a
        gles_->flushReadbacks();
        std::vector<std::uint8_t> out(kTileBytes, 0);
        ASSERT_TRUE(gles_->pollReadback(t, out.data()));
        EXPECT_EQ(out, b) << "relecture différée, tuile " << tx << "," << ty;
        EXPECT_EQ(readSlot(slot, tx, ty), a);
    }
}

TEST_F(GlesRenderBackendTest, DeferredReadbackPreservesPreWritePixelsOnOverwrite) {
    ASSERT_TRUE(gles_->init(1024, 1024));

    auto makeSolidTile = [](std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
        std::vector<std::uint8_t> tile(kTileBytes, 0);
        for (std::size_t p = 0; p < kTilePixels; ++p) {
            tile[p * 4u + 0] = r;
            tile[p * 4u + 1] = g;
            tile[p * 4u + 2] = b;
            tile[p * 4u + 3] = a;
        }
        return tile;
    };

    // Saturer l'anneau de 8 PBO.
    for (int i = 0; i < 8; ++i) {
        const int tx = i % 4;
        const int ty = i / 4;
        auto fill = makeSolidTile(static_cast<std::uint8_t>(20 + i), 40, 60, 255);
        gles_->uploadActiveTile(tx, ty, fill.data());
        ASSERT_NE(gles_->requestReadback(tx, ty), 0u);
    }

    // 9e et 10e requêtes -> différées dans deferred_.
    const auto origTile9 = makeSolidTile(11, 22, 33, 255);
    const auto origTile10 = makeSolidTile(44, 55, 66, 255);
    gles_->uploadActiveTile(0, 2, origTile9.data());
    gles_->uploadActiveTile(1, 2, origTile10.data());
    const ReadbackTicket t9 = gles_->requestReadback(0, 2);
    const ReadbackTicket t10 = gles_->requestReadback(1, 2);
    ASSERT_NE(t9, 0u);
    ASSERT_NE(t10, 0u);

    // Écraser (0, 2) par uploadActiveTile et (1, 2) par beginStroke + stampWet + commitWet.
    const auto newTile9 = makeSolidTile(200, 210, 220, 255);
    gles_->uploadActiveTile(0, 2, newTile9.data());

    StrokeStyle style{};
    style.rgba = 0xFFFF0000u;
    style.opacity = 1.0f;
    style.hardness = 1.0f;
    gles_->beginStroke(style);
    const Dab dab{256.0f + 128.0f, 512.0f + 128.0f, 64.0f, 1.0f, 0.0f};
    gles_->stampWet(&dab, 1);
    gles_->commitWet(CanvasRect{256, 512, 512, 768});

    gles_->flushReadbacks();

    std::vector<std::uint8_t> actual(kTileBytes, 0);
    ASSERT_TRUE(gles_->pollReadback(t9, actual.data()));
    EXPECT_EQ(actual, origTile9);
    ASSERT_TRUE(gles_->pollReadback(t10, actual.data()));
    EXPECT_EQ(actual, origTile10);

    // Une nouvelle relecture après écriture voit bien les nouveaux pixels.
    const ReadbackTicket t9After = gles_->requestReadback(0, 2);
    const ReadbackTicket t10After = gles_->requestReadback(1, 2);
    gles_->flushReadbacks();
    ASSERT_TRUE(gles_->pollReadback(t9After, actual.data()));
    EXPECT_EQ(actual, newTile9);
    ASSERT_TRUE(gles_->pollReadback(t10After, actual.data()));
    EXPECT_NE(actual, origTile10);
}

TEST_F(GlesRenderBackendTest, ReleaseThenReinitLeaksNoGlObjects) {
    struct LiveObjectCounts {
        int textures = 0;
        int framebuffers = 0;
        int buffers = 0;
        int vertexArrays = 0;
        int programs = 0;
        int shaders = 0;
    };

    auto countLiveObjects = []() -> LiveObjectCounts {
        LiveObjectCounts c;
        for (GLuint id = 1; id <= 512; ++id) {
            if (glIsTexture(id) == GL_TRUE) ++c.textures;
            if (glIsFramebuffer(id) == GL_TRUE) ++c.framebuffers;
            if (glIsBuffer(id) == GL_TRUE) ++c.buffers;
            if (glIsVertexArray(id) == GL_TRUE) ++c.vertexArrays;
            if (glIsProgram(id) == GL_TRUE) ++c.programs;
            if (glIsShader(id) == GL_TRUE) ++c.shaders;
        }
        return c;
    };

    const LiveObjectCounts baseline = countLiveObjects();

    ASSERT_TRUE(gles_->init(256, 256));
    const LiveObjectCounts duringFirst = countLiveObjects();
    EXPECT_GT(duringFirst.textures, baseline.textures);
    EXPECT_GT(duringFirst.framebuffers, baseline.framebuffers);
    EXPECT_GT(duringFirst.buffers, baseline.buffers);
    EXPECT_GT(duringFirst.vertexArrays, baseline.vertexArrays);
    EXPECT_GT(duringFirst.programs, baseline.programs);
    EXPECT_EQ(duringFirst.shaders, baseline.shaders);

    gles_->release();
    EXPECT_FALSE(gles_->ready());
    const LiveObjectCounts afterFirstRelease = countLiveObjects();
    EXPECT_EQ(afterFirstRelease.textures, baseline.textures);
    EXPECT_EQ(afterFirstRelease.framebuffers, baseline.framebuffers);
    EXPECT_EQ(afterFirstRelease.buffers, baseline.buffers);
    EXPECT_EQ(afterFirstRelease.vertexArrays, baseline.vertexArrays);
    EXPECT_EQ(afterFirstRelease.programs, baseline.programs);
    EXPECT_EQ(afterFirstRelease.shaders, baseline.shaders);

    // Deuxième init -> travail (y compris ressources paresseuses) -> release.
    ASSERT_TRUE(gles_->init(256, 256));
    StrokeStyle style{};
    gles_->beginStroke(style);
    const Dab dab{32.0f, 32.0f, 8.0f, 0.5f, 0.0f};
    gles_->stampWet(&dab, 1);
    std::vector<std::uint8_t> clipTile(kTileBytes, 128);
    gles_->uploadClipBaseTile(0, 0, clipTile.data());
    gles_->setFinalMode(true);
    gles_->finalTileBegin(0, 0);
    gles_->finalTileApply(clipTile.data(), 0.5f, BlendMode::Normal, clipTile.data());
    gles_->finalTileEnd();
    const ReadbackTicket t = gles_->requestReadback(0, 0);
    EXPECT_NE(t, 0u);
    gles_->release();
    EXPECT_FALSE(gles_->ready());

    const LiveObjectCounts afterSecondRelease = countLiveObjects();
    EXPECT_EQ(afterSecondRelease.textures, baseline.textures);
    EXPECT_EQ(afterSecondRelease.framebuffers, baseline.framebuffers);
    EXPECT_EQ(afterSecondRelease.buffers, baseline.buffers);
    EXPECT_EQ(afterSecondRelease.vertexArrays, baseline.vertexArrays);
    EXPECT_EQ(afterSecondRelease.programs, baseline.programs);
    EXPECT_EQ(afterSecondRelease.shaders, baseline.shaders);
}

TEST_F(GlesRenderBackendTest, BlendModesScreenOverlayDarkenLightenAndClipBaseMatchCpu) {
    constexpr int kW = 128;
    constexpr int kH = 128;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));
    cpu.setScreenSize(kW, kH);

    std::vector<std::uint8_t> baseTile(kTileBytes, 0);
    std::vector<std::uint8_t> topTile(kTileBytes, 0);
    std::vector<std::uint8_t> clipTile(kTileBytes, 0);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            baseTile[idx + 0] = static_cast<std::uint8_t>((x * 2) & 0xFF);
            baseTile[idx + 1] = 180;
            baseTile[idx + 2] = 70;
            baseTile[idx + 3] = 220;

            topTile[idx + 0] = 190;
            topTile[idx + 1] = static_cast<std::uint8_t>((y * 2) & 0xFF);
            topTile[idx + 2] = 110;
            topTile[idx + 3] = 200;

            if (x < 96 && y < 96) {
                clipTile[idx + 3] = (x < 48) ? 255 : 128;
            }
        }
    }

    const BlendMode modes[5] = {
        BlendMode::Multiply,
        BlendMode::Screen,
        BlendMode::Overlay,
        BlendMode::Darken,
        BlendMode::Lighten,
    };

    OffscreenTarget target;
    ASSERT_TRUE(target.create(kW, kH));
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

    for (int useClip = 0; useClip < 2; ++useClip) {
        const std::uint8_t* clipPtr = (useClip == 1) ? clipTile.data() : nullptr;
        for (BlendMode mode : modes) {
            gles_->beginComposite(RenderBackend::Composite::Below);
            cpu.beginComposite(RenderBackend::Composite::Below);
            gles_->compositeTile(RenderBackend::Composite::Below, 0, 0, baseTile.data(), 1.0f, BlendMode::Normal, nullptr);
            cpu.compositeTile(RenderBackend::Composite::Below, 0, 0, baseTile.data(), 1.0f, BlendMode::Normal, nullptr);
            gles_->compositeTile(RenderBackend::Composite::Below, 0, 0, topTile.data(), 0.85f, mode, clipPtr);
            cpu.compositeTile(RenderBackend::Composite::Below, 0, 0, topTile.data(), 0.85f, mode, clipPtr);
            gles_->endComposite(RenderBackend::Composite::Below);
            cpu.endComposite(RenderBackend::Composite::Below);

            glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
            glViewport(0, 0, kW, kH);
            gles_->present(identity, CanvasRect{}, nullptr, 0);
            cpu.present(identity, CanvasRect{}, nullptr, 0);

            const auto glScreen = target.readTopDown();
            for (std::size_t i = 0; i < glScreen.size(); ++i) {
                EXPECT_NEAR(glScreen[i], cpu.screen()[i], 2)
                    << "mode=" << static_cast<int>(mode) << " clip=" << useClip << " octet=" << i;
            }
        }
    }
}

// Évolution 19, étape 1 : modes 6 à 16 (Densité couleur -, Addition, Lumière douce, Teinte, Couleur et les six modes
// W3C ajoutés) sur une grille (Cb, Cs, alpha_b, alpha_s) : dessous et source de 60 combinaisons chacun, 2×2 pixels par
// couple, opacité 1 et sans écrêtage (aucune quantification intermédiaire côté CPU : les deux moteurs lisent les mêmes
// octets). Tolérance identique à celle des autres tests de modes de ce fichier. compositeTile puis finalTileApply.
TEST_F(GlesRenderBackendTest, BlendModesSixToSixteenOnGridMatchCpu) {
    constexpr int kW = 128;
    constexpr int kH = 128;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));
    cpu.setScreenSize(kW, kH);

    const int palette[12][3] = {{0, 0, 0},     {255, 255, 255}, {255, 0, 0},   {0, 255, 0},
                                {0, 0, 255},   {128, 128, 128}, {127, 127, 127}, {200, 60, 30},
                                {30, 160, 220}, {255, 128, 0},   {10, 10, 10},   {90, 200, 140}};
    const int alphas[5] = {0, 1, 96, 200, 255};
    auto premul = [](int v, int a) { return static_cast<std::uint8_t>((v * a + 127) / 255); };

    // x : (couleur de la source, alpha de la source) ; y : (couleur du dessous, alpha du dessous).
    std::vector<std::uint8_t> baseTile(kTileBytes, 0);
    std::vector<std::uint8_t> topTile(kTileBytes, 0);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const int gx = x / 2;
            const int gy = y / 2;
            if (gx >= 60 || gy >= 60) {
                continue;
            }
            const std::size_t idx = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            const int* cs = palette[gx / 5];
            const int as = alphas[gx % 5];
            const int* cb = palette[gy / 5];
            const int ab = alphas[gy % 5];
            topTile[idx + 0] = premul(cs[0], as);
            topTile[idx + 1] = premul(cs[1], as);
            topTile[idx + 2] = premul(cs[2], as);
            topTile[idx + 3] = static_cast<std::uint8_t>(as);
            baseTile[idx + 0] = premul(cb[0], ab);
            baseTile[idx + 1] = premul(cb[1], ab);
            baseTile[idx + 2] = premul(cb[2], ab);
            baseTile[idx + 3] = static_cast<std::uint8_t>(ab);
        }
    }

    OffscreenTarget target;
    ASSERT_TRUE(target.create(kW, kH));
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

    for (int m = static_cast<int>(BlendMode::ColorDodge); m <= static_cast<int>(BlendMode::Luminosity); ++m) {
        const BlendMode mode = static_cast<BlendMode>(m);
        for (int useFinal = 0; useFinal < 2; ++useFinal) {
            // Le mode final du cas précédent a écrit dans Above.
            gles_->beginComposite(RenderBackend::Composite::Above);
            gles_->endComposite(RenderBackend::Composite::Above);
            cpu.beginComposite(RenderBackend::Composite::Above);
            cpu.endComposite(RenderBackend::Composite::Above);
            gles_->beginComposite(RenderBackend::Composite::Below);
            cpu.beginComposite(RenderBackend::Composite::Below);
            if (useFinal == 0) {
                gles_->compositeTile(RenderBackend::Composite::Below, 0, 0, baseTile.data(), 1.0f, BlendMode::Normal, nullptr);
                cpu.compositeTile(RenderBackend::Composite::Below, 0, 0, baseTile.data(), 1.0f, BlendMode::Normal, nullptr);
                gles_->compositeTile(RenderBackend::Composite::Below, 0, 0, topTile.data(), 1.0f, mode, nullptr);
                cpu.compositeTile(RenderBackend::Composite::Below, 0, 0, topTile.data(), 1.0f, mode, nullptr);
                gles_->endComposite(RenderBackend::Composite::Below);
                cpu.endComposite(RenderBackend::Composite::Below);
            } else {
                gles_->compositeTile(RenderBackend::Composite::Below, 0, 0, baseTile.data(), 1.0f, BlendMode::Normal, nullptr);
                cpu.compositeTile(RenderBackend::Composite::Below, 0, 0, baseTile.data(), 1.0f, BlendMode::Normal, nullptr);
                gles_->endComposite(RenderBackend::Composite::Below);
                cpu.endComposite(RenderBackend::Composite::Below);
                gles_->setFinalMode(true);
                cpu.setFinalMode(true);
                gles_->finalTileBegin(0, 0);
                cpu.finalTileBegin(0, 0);
                gles_->finalTileApply(topTile.data(), 1.0f, mode, nullptr);
                cpu.finalTileApply(topTile.data(), 1.0f, mode, nullptr);
                gles_->finalTileEnd();
                cpu.finalTileEnd();
            }

            glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
            glViewport(0, 0, kW, kH);
            gles_->present(identity, CanvasRect{}, nullptr, 0);
            cpu.present(identity, CanvasRect{}, nullptr, 0);

            const auto glScreen = target.readTopDown();
            int worst = 0;
            std::size_t worstAt = 0;
            for (std::size_t i = 0; i < glScreen.size(); ++i) {
                const int diff = std::abs(static_cast<int>(glScreen[i]) - static_cast<int>(cpu.screen()[i]));
                if (diff > worst) {
                    worst = diff;
                    worstAt = i;
                }
            }
            EXPECT_LE(worst, 2) << "mode=" << m << " final=" << useFinal << " octet=" << worstAt;

            if (useFinal == 1) {
                gles_->setFinalMode(false);
                cpu.setFinalMode(false);
            }
        }
    }
}

// Liseré aquarelle : un trait de couleur unie qui repasse sur lui-même ne doit pas changer la teinte des
// pixels de bord. Tolérance = demi-pas de quantification du prémultiplié ramené en non-prémultiplié (255 / alpha).
// Renvoie le pire dépassement (en octets) sur les pixels d'alpha > 0,02 ; <= 0 si tout est dans la tolérance.
double worstHueExcess(const std::uint8_t* rgba, int w, int h, std::uint32_t colorRgba, int stride, int* outPixels) {
    const int cr = static_cast<int>((colorRgba >> 16) & 0xFFu);
    const int cg = static_cast<int>((colorRgba >> 8) & 0xFFu);
    const int cb = static_cast<int>(colorRgba & 0xFFu);
    const int want[3] = {cr, cg, cb};
    double worst = -1e9;
    int n = 0;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const std::uint8_t* p = rgba + (static_cast<std::size_t>(y) * static_cast<std::size_t>(stride) + static_cast<std::size_t>(x)) * 4u;
            if (p[3] <= 5) {
                continue;
            }
            ++n;
            for (int c = 0; c < 3; ++c) {
                const double un = static_cast<double>(p[c]) * 255.0 / static_cast<double>(p[3]);
                const double tol = 0.75 * 255.0 / static_cast<double>(p[3]) + 1.5;
                worst = std::max(worst, std::fabs(un - static_cast<double>(want[c])) - tol);
            }
        }
    }
    if (outPixels != nullptr) {
        *outPixels = n;
    }
    return worst;
}

TEST_F(GlesRenderBackendTest, AlphaLockAndPigmentMatchCpu) {
    constexpr int kW = 256;
    constexpr int kH = 256;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));

    // Base : moitié gauche bleu pigmentaire opaque, bande centrale semi-transparente, droite transparente.
    std::vector<std::uint8_t> initTile(kTileBytes, 0);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < 180; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            if (x < 100) {
                initTile[idx + 0] = 0x10;
                initTile[idx + 1] = 0x50;
                initTile[idx + 2] = 0xD0;
                initTile[idx + 3] = 0xFF;
            } else {
                initTile[idx + 0] = 0x08;
                initTile[idx + 1] = 0x28;
                initTile[idx + 2] = 0x68;
                initTile[idx + 3] = 0x80;
            }
        }
    }
    gles_->uploadActiveTile(0, 0, initTile.data());
    cpu.uploadActiveTile(0, 0, initTile.data());

    // 1. Verrou alpha Normal.
    StrokeStyle lockNormal{};
    lockNormal.rgba = 0xFF20C040u;
    lockNormal.opacity = 0.6f;
    lockNormal.hardness = 0.7f;
    lockNormal.alphaLock = true;
    gles_->beginStroke(lockNormal);
    cpu.beginStroke(lockNormal);
    const Dab dab1{160.0f, 80.0f, 40.0f, 0.8f, 0.0f};
    gles_->stampWet(&dab1, 1);
    cpu.stampWet(&dab1, 1);
    gles_->commitWet(CanvasRect{100, 20, 220, 140});
    cpu.commitWet(CanvasRect{100, 20, 220, 140});
    expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 1, "AlphaLock Normal");

    // 2. Gomme verrouillée en alpha : sans effet.
    StrokeStyle lockErase{};
    lockErase.opacity = 1.0f;
    lockErase.erase = true;
    lockErase.hardness = 1.0f;
    lockErase.alphaLock = true;
    gles_->beginStroke(lockErase);
    cpu.beginStroke(lockErase);
    gles_->stampWet(&dab1, 1);
    cpu.stampWet(&dab1, 1);
    gles_->commitWet(CanvasRect{100, 20, 220, 140});
    cpu.commitWet(CanvasRect{100, 20, 220, 140});
    expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 1, "AlphaLock Erase sans effet");

    // 3. Mélange pigmentaire (bleu + jaune -> vert) sur zone opaque, semi-transparente et vide.
    StrokeStyle pigment{};
    pigment.rgba = 0xFFF0D010u;
    pigment.opacity = 0.55f;
    pigment.hardness = 0.8f;
    pigment.pigment = true;
    gles_->beginStroke(pigment);
    cpu.beginStroke(pigment);
    const Dab dab2{120.0f, 160.0f, 90.0f, 0.9f, 0.0f};
    gles_->stampWet(&dab2, 1);
    cpu.stampWet(&dab2, 1);
    gles_->commitWet(CanvasRect{0, 60, 256, 256});
    cpu.commitWet(CanvasRect{0, 60, 256, 256});

    const auto gt = readTileBlocking(0, 0);
    const auto ct = extractCpuTile(cpu, 0, 0);
    expectTilesNear(gt, ct, 2, "Mélange pigmentaire Kubelka-Munk");
    const std::size_t greenIdx = (160u * kTileWidth + 60u) * 4u;
    EXPECT_GT(gt[greenIdx + 1], gt[greenIdx + 0]);
    EXPECT_GT(gt[greenIdx + 1], gt[greenIdx + 2]);
}

// Gigue de couleur par tampon : mêmes tampons et mêmes octets de gigue des deux côtés. Écart toléré : 2 niveaux
// sur 255 (écart mesuré : 2). Le CPU arrondit la couleur du tampon à l'octet puis la mélange par part de dépôt en
// octets (un arrondi par recouvrement) ; le GPU garde la couleur cumulée en demi-flottants et la divise par la
// couverture au commit.
TEST_F(GlesRenderBackendTest, ColourJitterMatchesCpuOnTwentyDabs) {
    constexpr int kW = 256;
    constexpr int kH = 256;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));

    BrushParams params{};
    params.hueJitter = 0.5f;
    params.satJitter = 0.4f;
    params.lightJitter = 0.3f;

    std::uint32_t lcg = 12345u;
    const auto nextByte = [&lcg]() {
        lcg = lcg * 1664525u + 1013904223u;
        return static_cast<std::uint8_t>(static_cast<std::int8_t>(static_cast<int>((lcg >> 16) % 255u) - 127));
    };
    std::vector<Dab> dabs;
    for (int i = 0; i < 20; ++i) {
        Dab d{20.0f + 10.5f * static_cast<float>(i), 100.0f + 12.0f * std::sin(0.6f * static_cast<float>(i)),
              14.0f, 0.6f, 0.0f};
        d.colourJitter[0] = nextByte();
        d.colourJitter[1] = nextByte();
        d.colourJitter[2] = nextByte();
        dabs.push_back(d);
    }

    for (const bool pigment : {false, true}) {
        StrokeStyle style{};
        style.rgba = 0xFFCC4422u;
        style.opacity = 0.9f;
        style.hardness = 0.5f;
        style.pigment = pigment;
        gles_->setExtendedBrushDynamics(params, 7u);
        cpu.setExtendedBrushDynamics(params, 7u);
        gles_->beginStroke(style);
        cpu.beginStroke(style);
        gles_->stampWet(dabs.data(), static_cast<int>(dabs.size()));
        cpu.stampWet(dabs.data(), static_cast<int>(dabs.size()));
        gles_->commitWet(CanvasRect{0, 0, kW, kH});
        cpu.commitWet(CanvasRect{0, 0, kW, kH});
        expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 2,
                        pigment ? "Gigue de couleur, pigment" : "Gigue de couleur");
    }

    // Gigue coupée : retour à la couleur unie, texture de couleur libérée.
    gles_->setExtendedBrushDynamics(BrushParams{}, 8u);
    cpu.setExtendedBrushDynamics(BrushParams{}, 8u);
    StrokeStyle plain{};
    plain.rgba = 0xFF2288CCu;
    plain.opacity = 0.7f;
    plain.hardness = 0.6f;
    gles_->beginStroke(plain);
    cpu.beginStroke(plain);
    gles_->stampWet(dabs.data(), static_cast<int>(dabs.size()));
    cpu.stampWet(dabs.data(), static_cast<int>(dabs.size()));
    gles_->commitWet(CanvasRect{0, 0, kW, kH});
    cpu.commitWet(CanvasRect{0, 0, kW, kH});
    expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 2, "Sans gigue");
}

// Clonage : décalage fixé au premier tampon, instantané pris au début du trait, 0 hors toile. Tolérance de 1 niveau
// comme les autres commits (le CPU multiplie des octets, le GPU des flottants).
TEST_F(GlesRenderBackendTest, CloneStrokeMatchesCpuAlignedAndNotAligned) {
    constexpr int kW = 256;
    constexpr int kH = 256;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));

    std::vector<std::uint8_t> initTile(kTileBytes, 0);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            const std::uint8_t a = static_cast<std::uint8_t>(96 + (x * 3 + y) % 160);
            initTile[idx + 0] = static_cast<std::uint8_t>(x * a / 255);
            initTile[idx + 1] = static_cast<std::uint8_t>(y * a / 255);
            initTile[idx + 2] = static_cast<std::uint8_t>(((x ^ y) & 0xFF) * a / 255);
            initTile[idx + 3] = a;
        }
    }
    gles_->uploadActiveTile(0, 0, initTile.data());
    cpu.uploadActiveTile(0, 0, initTile.data());

    const auto stroke = [&](const char* label, float x0, float y0) {
        StrokeStyle style{};
        style.rgba = 0xFF000000u;
        style.opacity = 0.85f;
        style.hardness = 0.5f;
        gles_->beginStroke(style);
        cpu.beginStroke(style);
        // Les tampons se recouvrent : l'instantané doit rester celui du début du trait.
        Dab dabs[6];
        for (int i = 0; i < 6; ++i) {
            dabs[i] = Dab{x0 + 9.0f * static_cast<float>(i), y0 + 4.0f * static_cast<float>(i), 16.0f, 0.8f, 0.0f};
        }
        gles_->stampWet(dabs, 6);
        cpu.stampWet(dabs, 6);
        gles_->commitWet(CanvasRect{0, 0, kW, kH});
        cpu.commitWet(CanvasRect{0, 0, kW, kH});
        expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 1, label);
    };

    // Décalage non entier, source en partie hors toile (x < 0 côté gauche).
    gles_->setCloneSource(14.25f, 60.5f, 0, false);
    cpu.setCloneSource(14.25f, 60.5f, 0, false);
    EXPECT_TRUE(gles_->hasCloneSource());
    stroke("Clonage non aligné, trait 1", 120.0f, 150.0f);
    stroke("Clonage non aligné, trait 2 (décalage recalculé)", 60.0f, 200.0f);

    // Aligné : le décalage du premier trait est conservé au trait suivant.
    gles_->setCloneSource(30.0f, 40.0f, 0, true);
    cpu.setCloneSource(30.0f, 40.0f, 0, true);
    stroke("Clonage aligné, trait 1", 170.0f, 120.0f);
    float gx = 0.0f, gy = 0.0f, cx = 0.0f, cy = 0.0f;
    ASSERT_TRUE(gles_->cloneOffset(gx, gy));
    ASSERT_TRUE(cpu.cloneOffset(cx, cy));
    EXPECT_FLOAT_EQ(gx, cx);
    EXPECT_FLOAT_EQ(gy, cy);
    stroke("Clonage aligné, trait 2 (décalage conservé)", 90.0f, 90.0f);
    ASSERT_TRUE(gles_->cloneOffset(gx, gy));
    EXPECT_FLOAT_EQ(gx, cx);
    EXPECT_FLOAT_EQ(gy, cy);

    // Source effacée : trait ordinaire, instantané libéré.
    gles_->clearCloneSource();
    cpu.clearCloneSource();
    EXPECT_FALSE(gles_->hasCloneSource());
    stroke("Sans clonage", 200.0f, 30.0f);
}

TEST_F(GlesRenderBackendTest, WatercolorSelfOverlapKeepsHueAndMatchesCpu) {
    ASSERT_TRUE(gles_->init(256, 256));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(256, 256));

    // Trait A horizontal, trait B vertical qui le recoupe, trait C qui repasse exactement sur A : même couleur.
    StrokeStyle st{};
    st.rgba = 0xFF1B365Du; // bleu outremer (ARGB : R=0x1B, G=0x36, B=0x5D)
    st.opacity = 0.8f;
    st.hardness = 0.2f;
    st.pigment = true;
    const CanvasRect all{0, 0, 256, 256};
    auto pass = [&](bool horizontal) {
        gles_->beginStroke(st);
        cpu.beginStroke(st);
        for (int i = 0; i <= 40; ++i) {
            const float u = static_cast<float>(i) / 40.0f;
            const Dab d = horizontal ? Dab{40.0f + 160.0f * u, 100.0f, 14.0f, 0.7f, 0.0f}
                                     : Dab{120.0f, 40.0f + 120.0f * u, 14.0f, 0.7f, 0.0f};
            gles_->stampWet(&d, 1);
            cpu.stampWet(&d, 1);
        }
        gles_->commitWet(all);
        cpu.commitWet(all);
    };
    pass(true);
    pass(false);
    pass(true);
    pass(false);
    const auto gt = readTileBlocking(0, 0);
    // Image de contrôle (PPM, composée sur blanc, zoom x4 sur le croisement) si ESQUISSE_AQ2_DUMP=<fichier>.
    if (const char* dump = std::getenv("ESQUISSE_AQ2_DUMP")) {
        if (FILE* f = std::fopen(dump, "wb")) {
            constexpr int kX0 = 90, kY0 = 70, kSpan = 64, kZoom = 8;
            std::fprintf(f, "P6\n%d %d\n255\n", kSpan * kZoom, kSpan * kZoom);
            for (int y = 0; y < kSpan * kZoom; ++y) {
                for (int x = 0; x < kSpan * kZoom; ++x) {
                    const std::uint8_t* p = &gt[(static_cast<std::size_t>(kY0 + y / kZoom) * kTileWidth +
                                                  static_cast<std::size_t>(kX0 + x / kZoom)) * 4u];
                    for (int c = 0; c < 3; ++c) {
                        std::fputc(std::min(255, p[c] + 255 - p[3]), f);
                    }
                }
            }
            std::fclose(f);
        }
    }
    int n = 0;
    const double excess = worstHueExcess(gt.data(), 256, 256, st.rgba, static_cast<int>(kTileWidth), &n);
    EXPECT_GT(n, 1000);
    EXPECT_LE(excess, 0.0) << "GLES : pixel de bord dont la teinte dérive de la couleur choisie";
    expectTilesNear(gt, extractCpuTile(cpu, 0, 0), 2, "Aquarelle qui repasse sur elle-même");
}

TEST_F(GlesRenderBackendTest, WatercolorTwoColorsOverlapStaysPlausible) {
    ASSERT_TRUE(gles_->init(256, 256));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(256, 256));
    auto pass = [&](std::uint32_t rgba, bool horizontal) {
        StrokeStyle st{};
        st.rgba = rgba;
        st.opacity = 0.7f;
        st.hardness = 0.2f;
        st.pigment = true;
        gles_->beginStroke(st);
        cpu.beginStroke(st);
        for (int i = 0; i <= 40; ++i) {
            const float u = static_cast<float>(i) / 40.0f;
            const Dab d = horizontal ? Dab{40.0f + 160.0f * u, 100.0f, 14.0f, 0.7f, 0.0f}
                                     : Dab{120.0f, 40.0f + 120.0f * u, 14.0f, 0.7f, 0.0f};
            gles_->stampWet(&d, 1);
            cpu.stampWet(&d, 1);
        }
        gles_->commitWet(CanvasRect{0, 0, 256, 256});
        cpu.commitWet(CanvasRect{0, 0, 256, 256});
    };
    pass(0xFFD05010u, true);  // rouge-orangé
    pass(0xFF10D0F0u, false); // cyan
    const auto gt = readTileBlocking(0, 0);
    // Tolérance 4 (valeur d avant correction identique) : sur 40 000 px, quelques pixels de bord arrondissent différemment (pow/sqrt GPU vs CPU).
    expectTilesNear(gt, extractCpuTile(cpu, 0, 0), 4, "Deux couleurs qui se recoupent");
    // Le mélange Kubelka-Munk de deux complémentaires assombrit franchement (canal à réflectance 0,001 -> K/S très
    // grand), y compris sur des bords à faible alpha : c'est le modèle, pas un artefact. On vérifie seulement que
    // les pixels bien couverts ne tombent pas vers le noir.
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            const std::uint8_t* p = &gt[(static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u];
            if (p[3] < 200) {
                continue;
            }
            const double lum = (0.2126 * p[0] + 0.7152 * p[1] + 0.0722 * p[2]) * 255.0 / p[3];
            ASSERT_GE(lum, 25.0) << "x=" << x << " y=" << y;
        }
    }
}

TEST_F(GlesRenderBackendTest, PigmentCommitAcrossLargeChunksMatchesCpu) {
    // Zone de commit plus large que le bloc de 1024 px : deux blocs, jonction vers x = 1024 + origine.
    constexpr int kW = 1400;
    constexpr int kH = 300;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));
    std::vector<std::uint8_t> base(kTileBytes, 0);
    for (std::size_t i = 0; i < kTileBytes; i += 4) {
        base[i + 0] = 0x10;
        base[i + 1] = 0x50;
        base[i + 2] = 0xD0;
        base[i + 3] = 0xFF;
    }
    const int tilesX = (kW + kTileSize - 1) / kTileSize;
    const int tilesY = (kH + kTileSize - 1) / kTileSize;
    for (int ty = 0; ty < tilesY; ++ty) {
        for (int tx = 0; tx < tilesX; ++tx) {
            gles_->uploadActiveTile(tx, ty, base.data());
            cpu.uploadActiveTile(tx, ty, base.data());
        }
    }
    StrokeStyle st{};
    st.rgba = 0xFFF0D010u;
    st.opacity = 0.6f;
    st.hardness = 0.5f;
    st.pigment = true;
    gles_->beginStroke(st);
    cpu.beginStroke(st);
    for (int i = 0; i <= 60; ++i) {
        const Dab d{100.0f + 20.0f * static_cast<float>(i), 150.0f, 40.0f, 0.8f, 0.0f};
        gles_->stampWet(&d, 1);
        cpu.stampWet(&d, 1);
    }
    gles_->commitWet(CanvasRect{50, 90, 1350, 210});
    cpu.commitWet(CanvasRect{50, 90, 1350, 210});
    for (int ty = 0; ty < tilesY; ++ty) {
        for (int tx = 0; tx < tilesX; ++tx) {
            expectTilesNear(readTileBlocking(tx, ty), extractCpuTile(cpu, tx, ty), 2, "Commit pigmentaire en gros blocs");
        }
    }
}

TEST_F(GlesRenderBackendTest, ActiveClippedAndFinalModeMatchCpu) {
    constexpr int kW = 128;
    constexpr int kH = 128;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));
    cpu.setScreenSize(kW, kH);

    // Compter les textures avant d'activer l'écrêtage : clipBaseTex_ ne doit pas être allouée avant besoin.
    auto countTextures = []() {
        int n = 0;
        for (GLuint id = 1; id <= 512; ++id) {
            if (glIsTexture(id) == GL_TRUE) ++n;
        }
        return n;
    };
    const int texBeforeClip = countTextures();

    gles_->setActiveClipped(true);
    cpu.setActiveClipped(true);
    EXPECT_EQ(countTextures(), texBeforeClip);

    std::vector<std::uint8_t> belowTile(kTileBytes, 0);
    std::vector<std::uint8_t> clipTile(kTileBytes, 0);
    std::vector<std::uint8_t> topTile(kTileBytes, 0);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            belowTile[idx + 1] = 160;
            belowTile[idx + 3] = 220;
            if (x >= 20 && x < 100 && y >= 20 && y < 100) {
                clipTile[idx + 3] = (x < 60) ? 255 : 128;
            }
            topTile[idx + 0] = 200;
            topTile[idx + 1] = 140;
            topTile[idx + 2] = 60;
            topTile[idx + 3] = 240;
        }
    }

    gles_->beginComposite(RenderBackend::Composite::Below);
    cpu.beginComposite(RenderBackend::Composite::Below);
    gles_->compositeTile(RenderBackend::Composite::Below, 0, 0, belowTile.data(), 1.0f, BlendMode::Normal, nullptr);
    cpu.compositeTile(RenderBackend::Composite::Below, 0, 0, belowTile.data(), 1.0f, BlendMode::Normal, nullptr);
    gles_->endComposite(RenderBackend::Composite::Below);
    cpu.endComposite(RenderBackend::Composite::Below);

    gles_->uploadClipBaseTile(0, 0, clipTile.data());
    cpu.uploadClipBaseTile(0, 0, clipTile.data());
    EXPECT_GT(countTextures(), texBeforeClip);

    StrokeStyle style{};
    style.rgba = 0xFFDD2211u;
    style.opacity = 0.8f;
    style.hardness = 0.8f;
    gles_->beginStroke(style);
    cpu.beginStroke(style);
    const Dab dab{64.0f, 64.0f, 45.0f, 0.9f, 0.0f};
    gles_->stampWet(&dab, 1);
    cpu.stampWet(&dab, 1);

    OffscreenTarget target;
    ASSERT_TRUE(target.create(kW, kH));
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

    // 1. Affichage avec calque actif à 10 %, écrêtage et masque humide.
    cpu.setActiveOpacity(0.1f);
    gles_->setActiveOpacity(0.1f);
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, kW, kH);
    gles_->present(identity, CanvasRect{}, nullptr, 0);
    cpu.present(identity, CanvasRect{}, nullptr, 0);
    auto glScreen = target.readTopDown();
    for (std::size_t i = 0; i < glScreen.size(); ++i) {
        EXPECT_NEAR(glScreen[i], cpu.screen()[i], 2) << "Écrêtage octet " << i;
    }

    // 2. Mode final avec un calque Screen + clipBase au-dessus.
    gles_->setFinalMode(true);
    cpu.setFinalMode(true);
    gles_->finalTileBegin(0, 0);
    cpu.finalTileBegin(0, 0);
    gles_->finalTileApply(topTile.data(), 0.7f, BlendMode::Screen, clipTile.data());
    cpu.finalTileApply(topTile.data(), 0.7f, BlendMode::Screen, clipTile.data());
    gles_->finalTileEnd();
    cpu.finalTileEnd();

    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, kW, kH);
    gles_->present(identity, CanvasRect{}, nullptr, 0);
    cpu.present(identity, CanvasRect{}, nullptr, 0);
    glScreen = target.readTopDown();
    for (std::size_t i = 0; i < glScreen.size(); ++i) {
        EXPECT_NEAR(glScreen[i], cpu.screen()[i], 2) << "Mode final octet " << i;
    }
}

TEST_F(GlesRenderBackendTest, StampDirectSmudgeMatchesCpu) {
    constexpr int kW = 256;
    constexpr int kH = 256;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));

    std::vector<std::uint8_t> tile(kTileBytes, 0);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            if (x < 128) {
                tile[idx + 0] = 220;
                tile[idx + 1] = 40;
                tile[idx + 2] = 30;
                tile[idx + 3] = 255;
            } else if (y < 200) {
                tile[idx + 0] = 30;
                tile[idx + 1] = 80;
                tile[idx + 2] = 230;
                tile[idx + 3] = 255;
            }
        }
    }
    gles_->uploadActiveTile(0, 0, tile.data());
    cpu.uploadActiveTile(0, 0, tile.data());

    StrokeStyle style{};
    style.hardness = 0.5f;
    gles_->beginStroke(style);
    cpu.beginStroke(style);

    std::vector<Dab> dabs;
    for (int i = 0; i < 12; ++i) {
        dabs.push_back(Dab{118.0f + static_cast<float>(i) * 3.7f,
                           100.0f + static_cast<float>(i) * 1.4f,
                           18.0f, 0.85f, 0.0f});
    }
    const DirectParams params{0.75f};
    gles_->stampDirect(dabs.data(), static_cast<int>(dabs.size()), params);
    cpu.stampDirect(dabs.data(), static_cast<int>(dabs.size()), params);

    expectTilesNear(readTileBlocking(0, 0), extractCpuTile(cpu, 0, 0), 2, "Estompe stampDirect");
}

TEST_F(GlesRenderBackendTest, RasterLayerMaskWithOpacityAndClippingMatchesCpu) {
    constexpr int size = 256;
    es_config cfg{};
    cfg.canvas_w = size;
    cfg.canvas_h = size;
    cfg.budget_bytes = 24u * 1024u * 1024u;
    CpuRenderBackend cpu;
    test::TempDir cpuDir;
    test::TempDir gpuDir;
    Engine cpuEngine(cfg, &cpu);
    Engine gpuEngine(cfg, gles_.get());
    const float lasso[] = {20, 20, 100, 20, 100, 120, 20, 120};
    const auto prepare = [&](Engine& engine, const test::TempDir& dir) {
        ASSERT_EQ(engine.glInit(), ES_OK);
        ASSERT_EQ(engine.openDocument(dir.path().c_str()), ES_OK);
        ASSERT_EQ(engine.setPresentOptions(0xFFF7F4EEu, 0.f, false, ES_GRID_NONE, 0.f, 0), ES_OK);
        ASSERT_EQ(engine.fill(50, 50, 0xFF224466u, 0.f, 0, false), ES_OK);
        ASSERT_EQ(engine.selectionLasso(lasso, 4, 0), ES_OK);
        ASSERT_EQ(engine.selectionFeather(8.f), ES_OK);
        ASSERT_EQ(engine.setLayerMask(1, true), ES_OK);
        ASSERT_EQ(engine.selectionClear(), ES_OK);
        ASSERT_EQ(engine.setLayerProps(1, 0.6f, ES_BLEND_NORMAL, true, false, false), ES_OK);
        const int upper = engine.addLayer(1);
        ASSERT_GT(upper, 1);
        ASSERT_EQ(engine.setActiveLayer(upper), ES_OK);
        ASSERT_EQ(engine.fill(50, 50, 0xFFCC2200u, 0.f, 0, false), ES_OK);
        ASSERT_EQ(engine.setLayerProps(upper, 0.4f, ES_BLEND_NORMAL, true, false, true), ES_OK);
    };
    prepare(cpuEngine, cpuDir);
    prepare(gpuEngine, gpuDir);
    cpu.setScreenSize(size, size);

    OffscreenTarget target;
    ASSERT_TRUE(target.create(size, size));
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, size, size);
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    for (const int active : {1, 2}) {
        ASSERT_EQ(cpuEngine.setActiveLayer(active), ES_OK);
        ASSERT_EQ(gpuEngine.setActiveLayer(active), ES_OK);
        cpuEngine.renderFull(identity);
        gpuEngine.renderFull(identity);
        expectTilesNear(target.readTopDown(), cpu.screen(), 3, "Masque de fusion et écrêtage");
    }
}

TEST_F(GlesRenderBackendTest, PresentOptionsGrayscalePaperAndGridsMatchCpu) {
    constexpr int kCanvasW = 96;
    constexpr int kCanvasH = 96;
    constexpr int kScreenW = 128;
    constexpr int kScreenH = 128;
    ASSERT_TRUE(gles_->init(kCanvasW, kCanvasH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kCanvasW, kCanvasH));
    cpu.setScreenSize(kScreenW, kScreenH);

    std::vector<std::uint8_t> tile(kTileBytes, 0);
    for (int y = 16; y < 64; ++y) {
        for (int x = 16; x < 64; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            tile[idx + 0] = 240;
            tile[idx + 1] = 60;
            tile[idx + 2] = 40;
            tile[idx + 3] = 255;
        }
    }
    gles_->uploadActiveTile(0, 0, tile.data());
    cpu.uploadActiveTile(0, 0, tile.data());

    OffscreenTarget target;
    ASSERT_TRUE(target.create(kScreenW, kScreenH));

    const float rotZoom[9] = {
        std::cos(0.35f) * 1.25f, -std::sin(0.35f) * 1.25f, 24.0f,
        std::sin(0.35f) * 1.25f,  std::cos(0.35f) * 1.25f, -4.0f,
        0.0f,                     0.0f,                    1.0f,
    };

    const GridType grids[5] = {
        GridType::None, GridType::Dots, GridType::Squares, GridType::Isometric, GridType::Thirds
    };
    for (int gi = 0; gi < 5; ++gi) {
        PresentOptions opts{};
        opts.paperColor = 0xFFE8E2D0u;
        opts.paperGrain = (gi == 0) ? 0.12f : 0.0f;
        opts.workspaceColor = 0xFF1E2228u;
        opts.grayscale = (gi % 2 == 0);
        opts.grid = grids[gi];
        opts.gridSpacing = 24.0f;
        opts.gridColor = 0x80104080u;
        gles_->setPresentOptions(opts);
        cpu.setPresentOptions(opts);

        glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
        glViewport(0, 0, kScreenW, kScreenH);
        gles_->present(rotZoom, CanvasRect{}, nullptr, 0);
        cpu.present(rotZoom, CanvasRect{}, nullptr, 0);

        const auto glScreen = target.readTopDown();
        int mismatches = 0;
        for (int y = 0; y < kScreenH; ++y) {
            for (int x = 0; x < kScreenW; ++x) {
                const std::size_t idx = (static_cast<std::size_t>(y) * kScreenW + static_cast<std::size_t>(x)) * 4u;
                for (int c = 0; c < 4; ++c) {
                    if (std::abs(static_cast<int>(glScreen[idx + c]) - static_cast<int>(cpu.screen()[idx + c])) > 2) {
                        ++mismatches;
                    }
                }
            }
        }
        // Tolérance d'échantillonnage sur les bords obliques du quadrilatère sous rotation.
        EXPECT_LE(mismatches, 60) << "PresentOptions gi=" << gi;
    }
}

// Aperçu de transformation (v3) : le contenu soulevé affiché par le rendu GLES correspond au rendu CPU de référence,
// en mode normal puis en mode final, avec une texture réduite (texel = 2) et sans.
TEST_F(GlesRenderBackendTest, LiftedTransformPreviewMatchesCpu) {
    constexpr int kW = 128;
    constexpr int kH = 128;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));
    cpu.setScreenSize(kW, kH);

    std::vector<std::uint8_t> active(kTileBytes, 0);
    std::vector<std::uint8_t> lifted(40 * 40 * 4, 0);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            active[i + 0] = static_cast<std::uint8_t>(x * 2);
            active[i + 1] = static_cast<std::uint8_t>(y * 2);
            active[i + 2] = 90;
            active[i + 3] = 255;
        }
    }
    for (int y = 0; y < 40; ++y) {
        for (int x = 0; x < 40; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * 40 + static_cast<std::size_t>(x)) * 4u;
            const std::uint8_t a = static_cast<std::uint8_t>(60 + (x * 5 + y * 3) % 190);
            lifted[i + 0] = static_cast<std::uint8_t>(a * (x % 7) / 7);
            lifted[i + 1] = static_cast<std::uint8_t>(a * (y % 5) / 5);
            lifted[i + 2] = static_cast<std::uint8_t>(a / 2);
            lifted[i + 3] = a;
        }
    }
    gles_->uploadActiveTile(0, 0, active.data());
    cpu.uploadActiveTile(0, 0, active.data());

    // Texture de 40×40 texels couvrant la boîte de toile (20, 30) - (100, 110) : un texel = 2 px.
    ASSERT_TRUE(gles_->liftedBegin(20, 30, 40, 40, 2));
    ASSERT_TRUE(cpu.liftedBegin(20, 30, 40, 40, 2));
    gles_->liftedUploadRect(0, 0, 40, 40, lifted.data());
    cpu.liftedUploadRect(0, 0, 40, 40, lifted.data());
    const float m[6] = {0.9f, 0.35f, -0.35f, 0.9f, 25.0f, -8.0f};
    gles_->liftedSetTransform(m);
    cpu.liftedSetTransform(m);

    OffscreenTarget target;
    ASSERT_TRUE(target.create(kW, kH));
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

    auto compare = [&](const char* label) {
        glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
        glViewport(0, 0, kW, kH);
        gles_->present(identity, CanvasRect{}, nullptr, 0);
        cpu.present(identity, CanvasRect{}, nullptr, 0);
        const auto glScreen = target.readTopDown();
        int bad = 0;
        for (std::size_t i = 0; i < glScreen.size(); ++i) {
            if (std::abs(static_cast<int>(glScreen[i]) - static_cast<int>(cpu.screen()[i])) > 3) {
                ++bad;
            }
        }
        EXPECT_EQ(bad, 0) << label;
    };
    compare("aperçu normal");

    // Le contenu soulevé est bien visible : l'image diffère de celle sans aperçu.
    cpu.liftedEnd();
    gles_->liftedEnd();
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, kW, kH);
    gles_->present(identity, CanvasRect{}, nullptr, 0);
    const auto without = target.readTopDown();
    cpu.present(identity, CanvasRect{}, nullptr, 0);
    int bad = 0;
    for (std::size_t i = 0; i < without.size(); ++i) {
        if (std::abs(static_cast<int>(without[i]) - static_cast<int>(cpu.screen()[i])) > 3) {
            ++bad;
        }
    }
    EXPECT_EQ(bad, 0) << "sans aperçu";

    // Mode final : le contenu soulevé est dessiné après `above`.
    ASSERT_TRUE(gles_->liftedBegin(20, 30, 80, 80, 1));
    ASSERT_TRUE(cpu.liftedBegin(20, 30, 80, 80, 1));
    std::vector<std::uint8_t> big(80 * 80 * 4, 0);
    for (std::size_t i = 0; i < big.size(); i += 4) {
        big[i + 0] = 200;
        big[i + 1] = static_cast<std::uint8_t>((i / 4) % 200);
        big[i + 3] = 220;
    }
    gles_->liftedUploadRect(0, 0, 80, 80, big.data());
    cpu.liftedUploadRect(0, 0, 80, 80, big.data());
    const float shift[6] = {1.0f, 0.0f, 0.0f, 1.0f, 7.0f, 5.0f};
    gles_->liftedSetTransform(shift);
    cpu.liftedSetTransform(shift);
    gles_->setFinalMode(true);
    cpu.setFinalMode(true);
    gles_->finalTileBegin(0, 0);
    cpu.finalTileBegin(0, 0);
    gles_->finalTileEnd();
    cpu.finalTileEnd();
    compare("mode final");
}

// --- Peindre dans la sélection (v3, partie C) : GLES ≈ CPU ---------------------------------------------------------

// Couverture d'essai d'une tuile : dégradés, plages nulles et pleines, pour exercer toutes les valeurs.
std::vector<std::uint8_t> selectionTestTile(int tx, int ty) {
    std::vector<std::uint8_t> m(kTileBytes / 4u, 0);
    for (int y = 0; y < kTileSize; ++y) {
        for (int x = 0; x < kTileSize; ++x) {
            const int gx = tx * kTileSize + x;
            const int gy = ty * kTileSize + y;
            int v = (gx * 3 + gy * 2) % 300 - 20;   // rampe de -20 à 279
            v = std::clamp(v, 0, 255);
            if ((gx / 40 + gy / 40) % 5 == 0) v = 0;
            if ((gx / 40 + gy / 40) % 5 == 1) v = 255;
            m[static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)] = static_cast<std::uint8_t>(v);
        }
    }
    return m;
}

void provideSelection(RenderBackend& b, bool withLastTile) {
    b.setSelectionActive(true);
    for (int ty = 0; ty < 2; ++ty) {
        for (int tx = 0; tx < 2; ++tx) {
            if (tx == 1 && ty == 1 && !withLastTile) {
                continue;   // jamais fournie : couverture 0
            }
            const auto m = selectionTestTile(tx, ty);
            b.setSelectionTile(tx, ty, m.data());
        }
    }
}

TEST_F(GlesRenderBackendTest, SelectionMaskedCommitMatchesCpuForNormalEraseAndPigment) {
    constexpr int kW = 300;
    constexpr int kH = 300;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));

    // Calque actif de départ : aplat bleu semi-opaque sur les quatre tuiles.
    std::vector<std::uint8_t> base(kTileBytes, 0);
    for (std::size_t i = 0; i < kTileBytes; i += 4) {
        base[i + 0] = 10; base[i + 1] = 30; base[i + 2] = 120; base[i + 3] = 160;
    }
    for (int ty = 0; ty < 2; ++ty) {
        for (int tx = 0; tx < 2; ++tx) {
            gles_->uploadActiveTile(tx, ty, base.data());
            cpu.uploadActiveTile(tx, ty, base.data());
        }
    }
    provideSelection(*gles_, false);
    provideSelection(cpu, false);

    std::vector<Dab> dabs;
    for (int i = 0; i < 40; ++i) {
        dabs.push_back(Dab{30.0f + static_cast<float>(i) * 6.0f, 40.0f + static_cast<float>(i) * 6.0f,
                           26.0f, 0.8f, 0.0f});
    }
    struct Case { const char* name; bool erase; bool pigment; };
    const Case cases[] = {{"normal", false, false}, {"gomme", true, false}, {"pigment", false, true}};
    for (const Case& c : cases) {
        StrokeStyle st{};
        st.rgba = 0xFFD04010u;
        st.opacity = 0.9f;
        st.hardness = 0.6f;
        st.erase = c.erase;
        st.pigment = c.pigment;
        gles_->beginStroke(st);
        cpu.beginStroke(st);
        gles_->stampWet(dabs.data(), static_cast<int>(dabs.size()));
        cpu.stampWet(dabs.data(), static_cast<int>(dabs.size()));
        gles_->commitWet(CanvasRect{0, 0, kW, kH});
        cpu.commitWet(CanvasRect{0, 0, kW, kH});
        for (int ty = 0; ty < 2; ++ty) {
            for (int tx = 0; tx < 2; ++tx) {
                expectTilesNear(readTileBlocking(tx, ty), extractCpuTile(cpu, tx, ty), 4, c.name);
            }
        }
    }
}

TEST_F(GlesRenderBackendTest, SelectionMaskedPresentWetAndProvisionalDabsMatchCpu) {
    constexpr int kW = 300;
    constexpr int kH = 300;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));
    cpu.setScreenSize(kW, kH);

    provideSelection(*gles_, true);
    provideSelection(cpu, true);
    StrokeStyle st{};
    st.rgba = 0xFF208040u;
    st.opacity = 0.85f;
    st.hardness = 0.7f;
    gles_->beginStroke(st);
    cpu.beginStroke(st);
    std::vector<Dab> dabs;
    for (int i = 0; i < 30; ++i) {
        dabs.push_back(Dab{20.0f + static_cast<float>(i) * 9.0f, 150.0f + 40.0f * std::sin(static_cast<float>(i) * 0.4f),
                           22.0f, 0.7f, 0.0f});
    }
    gles_->stampWet(dabs.data(), static_cast<int>(dabs.size()));
    cpu.stampWet(dabs.data(), static_cast<int>(dabs.size()));
    const Dab provisional[2] = {{120.0f, 220.0f, 18.0f, 1.0f, 0.0f}, {160.0f, 230.0f, 18.0f, 1.0f, 0.0f}};

    OffscreenTarget target;
    ASSERT_TRUE(target.create(kW, kH));
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, kW, kH);
    gles_->present(identity, CanvasRect{}, provisional, 2);
    cpu.present(identity, CanvasRect{}, provisional, 2);
    const std::vector<std::uint8_t> glPixels = target.readTopDown();
    int bad = 0;
    for (int y = 1; y < kH - 1; ++y) {
        for (int x = 1; x < kW - 1; ++x) {
            const std::size_t idx = (static_cast<std::size_t>(y) * kW + static_cast<std::size_t>(x)) * 4u;
            for (int c = 0; c < 3; ++c) {
                if (std::abs(static_cast<int>(glPixels[idx + c]) - static_cast<int>(cpu.screen()[idx + c])) > 4) {
                    ++bad;
                }
            }
        }
    }
    EXPECT_EQ(bad, 0);
}

TEST_F(GlesRenderBackendTest, SelectionMaskedSmudgeMatchesCpuAndInactiveLeavesTheOriginalBehaviour) {
    constexpr int kW = 300;
    constexpr int kH = 300;
    ASSERT_TRUE(gles_->init(kW, kH));
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));
    std::vector<std::uint8_t> tile(kTileBytes, 0);
    for (int y = 0; y < kTileSize; ++y) {
        for (int x = 0; x < kTileSize; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            const std::uint8_t v = ((x / 6) % 2 == 0) ? 230 : 20;
            tile[i + 0] = v; tile[i + 1] = static_cast<std::uint8_t>(255 - v); tile[i + 2] = 90; tile[i + 3] = 255;
        }
    }
    for (int ty = 0; ty < 2; ++ty) {
        for (int tx = 0; tx < 2; ++tx) {
            gles_->uploadActiveTile(tx, ty, tile.data());
            cpu.uploadActiveTile(tx, ty, tile.data());
        }
    }
    provideSelection(*gles_, true);
    provideSelection(cpu, true);
    StrokeStyle st{};
    st.hardness = 0.5f;
    gles_->beginStroke(st);
    cpu.beginStroke(st);
    std::vector<Dab> dabs;
    for (int i = 0; i < 20; ++i) {
        dabs.push_back(Dab{60.0f + static_cast<float>(i) * 8.0f, 90.0f + static_cast<float>(i) * 5.0f, 24.0f, 0.9f, 0.0f});
    }
    const DirectParams params{0.7f};
    gles_->stampDirect(dabs.data(), static_cast<int>(dabs.size()), params);
    cpu.stampDirect(dabs.data(), static_cast<int>(dabs.size()), params);
    for (int ty = 0; ty < 2; ++ty) {
        for (int tx = 0; tx < 2; ++tx) {
            expectTilesNear(readTileBlocking(tx, ty), extractCpuTile(cpu, tx, ty), 3, "Estompe sous sélection");
        }
    }

    // Désactivée : retour exact au comportement d'origine (la texture reste allouée mais n'est plus lue).
    gles_->setSelectionActive(false);
    cpu.setSelectionActive(false);
    gles_->beginStroke(st);
    cpu.beginStroke(st);
    gles_->stampDirect(dabs.data(), static_cast<int>(dabs.size()), params);
    cpu.stampDirect(dabs.data(), static_cast<int>(dabs.size()), params);
    for (int ty = 0; ty < 2; ++ty) {
        for (int tx = 0; tx < 2; ++tx) {
            expectTilesNear(readTileBlocking(tx, ty), extractCpuTile(cpu, tx, ty), 3, "Estompe sans sélection");
        }
    }
}

// --- Mode final de groupe et cible Masque (évolution 19) ---------------------------------------------------------
// Le CpuRenderBackend ne connaît pas encore finalGroup* : la référence est écrite ici avec pixel_math, en suivant le
// contrat (RenderBackend §3.3) : masque, puis écrêtage, puis opacité, puis mode ; Transmettre : S + (acc − S) × k.

std::vector<std::uint8_t> groupTestTile(int w, int h, int seed, bool holes) {
    std::vector<std::uint8_t> tile(kTileBytes, 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            if (holes && ((x / 24 + y / 24 + seed) % 5 == 0)) {
                continue;   // zones transparentes
            }
            const std::size_t i = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
            const int a = 60 + ((x * 3 + y * 5 + seed * 29) % 190);
            const int r = (x * 7 + seed * 31) % 256;
            const int g = (y * 5 + seed * 53) % 256;
            const int b = ((x + y) * 3 + seed * 71) % 256;
            tile[i + 0] = pixel_math::mul255(static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(a));
            tile[i + 1] = pixel_math::mul255(static_cast<std::uint8_t>(g), static_cast<std::uint8_t>(a));
            tile[i + 2] = pixel_math::mul255(static_cast<std::uint8_t>(b), static_cast<std::uint8_t>(a));
            tile[i + 3] = static_cast<std::uint8_t>(a);
        }
    }
    return tile;
}

std::vector<std::uint8_t> groupTestMask(int seed) {
    std::vector<std::uint8_t> mask(static_cast<std::size_t>(kTileSize) * kTileSize, 0);
    for (int y = 0; y < kTileSize; ++y) {
        for (int x = 0; x < kTileSize; ++x) {
            std::uint8_t v = static_cast<std::uint8_t>((x * 2 + y + seed * 40) % 256);
            if (x < 40) v = 0;
            if (x >= 40 && x < 80) v = 255;
            mask[static_cast<std::size_t>(y) * kTileSize + static_cast<std::size_t>(x)] = v;
        }
    }
    return mask;
}

// Référence CPU d'une tuile : pile de tampons, mêmes arrondis (mul255) que CpuRenderBackend::finalTileApply.
class GroupRef {
public:
    GroupRef(int w, int h) : w_(w), h_(h) {}

    void begin(const std::vector<std::uint8_t>& below) {
        base_ = below;
        stack_.clear();
    }
    void apply(const std::vector<std::uint8_t>& px, float opacity, BlendMode mode,
               const std::vector<std::uint8_t>* clip) {
        blend(cur(), px.data(), opacity, mode, clip != nullptr ? clip->data() : nullptr, nullptr);
    }
    void push() { stack_.push_back({false, std::vector<std::uint8_t>(kTileBytes, 0)}); }
    void pushPass() { stack_.push_back({true, cur()}); }
    void pop(float opacity, BlendMode mode, const std::vector<std::uint8_t>* clip,
             const std::vector<std::uint8_t>* mask) {
        Entry e = std::move(stack_.back());
        stack_.pop_back();
        blend(cur(), e.buf.data(), opacity, mode, clip != nullptr ? clip->data() : nullptr,
              mask != nullptr ? mask->data() : nullptr);
    }
    void popPass(float opacity, const std::vector<std::uint8_t>* mask) {
        Entry e = std::move(stack_.back());
        stack_.pop_back();
        std::vector<std::uint8_t>& acc = cur();
        const std::uint8_t op = pixel_math::floatToByte(opacity);
        for (int y = 0; y < h_; ++y) {
            for (int x = 0; x < w_; ++x) {
                const std::size_t pi = static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x);
                const std::uint8_t k = mask != nullptr ? pixel_math::mul255(op, (*mask)[pi]) : op;
                for (std::size_t c = 0; c < 4u; ++c) {
                    const unsigned v = pixel_math::mul255(acc[pi * 4u + c], k) +
                                       pixel_math::mul255(e.buf[pi * 4u + c], static_cast<std::uint8_t>(255u - k));
                    acc[pi * 4u + c] = static_cast<std::uint8_t>(std::min(v, 255u));
                }
            }
        }
    }
    const std::vector<std::uint8_t>& result() const { return base_; }

private:
    struct Entry {
        bool pass;
        std::vector<std::uint8_t> buf;
    };
    std::vector<std::uint8_t>& cur() {
        for (auto it = stack_.rbegin(); it != stack_.rend(); ++it) {
            if (!it->pass) return it->buf;
        }
        return base_;
    }
    void blend(std::vector<std::uint8_t>& dst, const std::uint8_t* src, float opacity, BlendMode mode,
               const std::uint8_t* clip, const std::uint8_t* mask) const {
        const std::uint8_t op = pixel_math::floatToByte(opacity);
        if (op == 0) return;
        for (int y = 0; y < h_; ++y) {
            for (int x = 0; x < w_; ++x) {
                const std::size_t pi = static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x);
                std::uint8_t s[4] = {src[pi * 4u], src[pi * 4u + 1], src[pi * 4u + 2], src[pi * 4u + 3]};
                if (mask != nullptr) {
                    for (auto& ch : s) ch = pixel_math::mul255(ch, mask[pi]);
                }
                if (clip != nullptr) {
                    const std::uint8_t baseA = clip[pi * 4u + 3];
                    if (baseA == 0) continue;
                    if (baseA < 255u) {
                        for (auto& ch : s) ch = pixel_math::mul255(ch, baseA);
                    }
                }
                if (op < 255u) {
                    for (auto& ch : s) ch = pixel_math::mul255(ch, op);
                }
                if (s[0] == 0 && s[1] == 0 && s[2] == 0 && s[3] == 0) continue;
                pixel_math::blendMode(mode, dst.data() + pi * 4u, s[0], s[1], s[2], s[3]);
            }
        }
    }

    int w_;
    int h_;
    std::vector<std::uint8_t> base_;
    std::vector<Entry> stack_;
};

class GroupedFinalTest : public GlesRenderBackendTest {
protected:
    static constexpr int kW = 200;   // tuile de bord : seul le rectangle découpé à la toile compte
    static constexpr int kH = 150;

    // false : test à abandonner (échec d'init, ou programmes de groupe indisponibles = repli sans isolation).
    bool initCanvas() {
        if (!gles_->init(kW, kH)) {
            ADD_FAILURE() << "init du rendu GLES impossible";
            return false;
        }
        if (!gles_->capabilities().groupedFinalReady) {
            return false;
        }
        below_ = groupTestTile(kW, kH, 1, false);
        gles_->beginComposite(RenderBackend::Composite::Below);
        gles_->compositeTile(RenderBackend::Composite::Below, 0, 0, below_.data(), 1.0f, BlendMode::Normal, nullptr);
        gles_->endComposite(RenderBackend::Composite::Below);
        gles_->setFinalMode(true);
        return true;
    }

    void uploadActive(int seed, float opacity) {
        active_ = groupTestTile(kW, kH, seed, true);
        gles_->uploadActiveTile(0, 0, active_.data());
        gles_->setActiveOpacity(opacity);
        activeOpacityByte_ = pixel_math::floatToByte(opacity);
    }

    // Affiche `above` de GLES et la référence (injectée dans un CpuRenderBackend en mode final) puis compare.
    void expectMatchesReference(const std::vector<std::uint8_t>& refAbove, int tolerance, const char* label) {
        CpuRenderBackend cpu;
        ASSERT_TRUE(cpu.init(kW, kH));
        cpu.setScreenSize(kW, kH);
        cpu.beginComposite(RenderBackend::Composite::Above);
        cpu.compositeTile(RenderBackend::Composite::Above, 0, 0, refAbove.data(), 1.0f, BlendMode::Normal, nullptr);
        cpu.endComposite(RenderBackend::Composite::Above);
        cpu.setFinalMode(true);

        OffscreenTarget target;
        ASSERT_TRUE(target.create(kW, kH));
        const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
        glViewport(0, 0, kW, kH);
        gles_->present(identity, CanvasRect{}, nullptr, 0);
        cpu.present(identity, CanvasRect{}, nullptr, 0);
        const auto glScreen = target.readTopDown();
        int worst = 0;
        std::size_t bad = 0;
        for (std::size_t i = 0; i < glScreen.size(); ++i) {
            worst = std::max(worst, std::abs(static_cast<int>(glScreen[i]) - static_cast<int>(cpu.screen()[i])));
            if (std::abs(static_cast<int>(glScreen[i]) - static_cast<int>(cpu.screen()[i])) > tolerance) ++bad;
        }
        EXPECT_EQ(bad, 0u) << label << " : écart max " << worst << " (tolérance " << tolerance << ")";
    }

    // Applique le calque actif à la référence : même ordre que finalApplyActive (opacité active, puis mode).
    void refApplyActive(GroupRef& ref, BlendMode mode) {
        ref.apply(active_, static_cast<float>(activeOpacityByte_) / 255.0f, mode, nullptr);
    }

    std::vector<std::uint8_t> below_;
    std::vector<std::uint8_t> active_;
    std::uint8_t activeOpacityByte_ = 255;
};

TEST_F(GroupedFinalTest, WithoutGroupsMatchesLegacyFinalTileBegin) {
    if (!initCanvas()) {
        if (gles_->ready()) {
            GTEST_SKIP() << "programmes de groupe indisponibles : repli sans isolation";
        }
        return;
    }
    uploadActive(2, 0.8f);
    GroupRef ref(kW, kH);
    ref.begin(below_);
    refApplyActive(ref, BlendMode::Normal);

    ASSERT_TRUE(gles_->finalTileBeginGrouped(0, 0));
    gles_->finalApplyActive();
    gles_->finalTileEnd();
    expectMatchesReference(ref.result(), 2, "Sans groupe : finalTileBeginGrouped + finalApplyActive");

    // Chemin historique : doit rester identique à la référence (aucun groupe, aucune régression).
    gles_->finalTileBegin(0, 0);
    gles_->finalTileEnd();
    expectMatchesReference(ref.result(), 3, "Sans groupe : finalTileBegin historique");
    EXPECT_EQ(gles_->finalGroupPush() ? 1 : 0, 0) << "hors tuile groupée, aucun tampon ne s'empile";
}

TEST_F(GroupedFinalTest, IsolatedGroupDoesNotSeeBelowAndMatchesReference) {
    if (!initCanvas()) {
        if (gles_->ready()) {
            GTEST_SKIP() << "programmes de groupe indisponibles : repli sans isolation";
        }
        return;
    }
    uploadActive(3, 1.0f);
    const auto childA = groupTestTile(kW, kH, 4, true);
    const auto childB = groupTestTile(kW, kH, 5, true);
    const auto clip = groupTestTile(kW, kH, 6, true);
    GroupRef ref(kW, kH);
    ref.begin(below_);

    ASSERT_TRUE(gles_->finalTileBeginGrouped(0, 0));
    ASSERT_TRUE(gles_->finalGroupPush());
    ref.push();
    gles_->finalTileApply(childA.data(), 1.0f, BlendMode::Multiply, nullptr);   // se fond contre B transparent
    ref.apply(childA, 1.0f, BlendMode::Multiply, nullptr);
    gles_->finalApplyActive();
    refApplyActive(ref, BlendMode::Normal);
    gles_->finalTileApply(childB.data(), 0.6f, BlendMode::Overlay, clip.data());
    ref.apply(childB, 0.6f, BlendMode::Overlay, &clip);
    gles_->finalGroupPop(0.75f, BlendMode::Normal, nullptr, nullptr);
    ref.pop(0.75f, BlendMode::Normal, nullptr, nullptr);
    gles_->finalTileEnd();
    expectMatchesReference(ref.result(), 3, "Groupe isolé Normal 75 %");

    // Mode Produit sur le groupe, avec écrêtage et masque.
    const auto mask = groupTestMask(1);
    ASSERT_TRUE(gles_->finalTileBeginGrouped(0, 0));
    ref.begin(below_);
    ASSERT_TRUE(gles_->finalGroupPush());
    ref.push();
    gles_->finalTileApply(childA.data(), 1.0f, BlendMode::Normal, nullptr);
    ref.apply(childA, 1.0f, BlendMode::Normal, nullptr);
    gles_->finalGroupPop(0.9f, BlendMode::Multiply, clip.data(), mask.data());
    ref.pop(0.9f, BlendMode::Multiply, &clip, &mask);
    gles_->finalApplyActive();
    refApplyActive(ref, BlendMode::Normal);
    gles_->finalTileEnd();
    expectMatchesReference(ref.result(), 3, "Groupe isolé Produit, écrêté, masqué");
}

TEST_F(GroupedFinalTest, PartialPassThroughGroupMatchesReferenceWithAndWithoutMask) {
    if (!initCanvas()) {
        if (gles_->ready()) {
            GTEST_SKIP() << "programmes de groupe indisponibles : repli sans isolation";
        }
        return;
    }
    uploadActive(7, 0.9f);
    const auto child = groupTestTile(kW, kH, 8, true);
    const auto mask = groupTestMask(2);
    for (int withMask = 0; withMask < 2; ++withMask) {
        GroupRef ref(kW, kH);
        ref.begin(below_);
        ASSERT_TRUE(gles_->finalTileBeginGrouped(0, 0));
        ASSERT_TRUE(gles_->finalGroupPushPassThrough());
        ref.pushPass();
        gles_->finalTileApply(child.data(), 1.0f, BlendMode::Multiply, nullptr);   // voit le dessous : Transmettre
        ref.apply(child, 1.0f, BlendMode::Multiply, nullptr);
        gles_->finalApplyActive();
        refApplyActive(ref, BlendMode::Normal);
        gles_->finalGroupPopPassThrough(0.5f, withMask != 0 ? mask.data() : nullptr);
        ref.popPass(0.5f, withMask != 0 ? &mask : nullptr);
        gles_->finalTileEnd();
        expectMatchesReference(ref.result(), 2, withMask != 0 ? "Transmettre 50 % masqué" : "Transmettre 50 %");
    }
}

TEST_F(GroupedFinalTest, NestedThreeLevelsWithActiveInsideAndMasksMatchesReference) {
    if (!initCanvas()) {
        if (gles_->ready()) {
            GTEST_SKIP() << "programmes de groupe indisponibles : repli sans isolation";
        }
        return;
    }
    gles_->setMaxGroupDepth(4);
    uploadActive(9, 1.0f);
    gles_->setActiveBlendMode(BlendMode::Screen);
    const auto c1 = groupTestTile(kW, kH, 10, true);
    const auto c2 = groupTestTile(kW, kH, 11, true);
    const auto c3 = groupTestTile(kW, kH, 12, true);
    const auto clip = groupTestTile(kW, kH, 13, true);
    const auto maskMid = groupTestMask(3);
    const auto maskTop = groupTestMask(4);

    GroupRef ref(kW, kH);
    ref.begin(below_);
    ASSERT_TRUE(gles_->finalTileBeginGrouped(0, 0));
    // Niveau 1 : Transmettre 70 % masqué.
    ASSERT_TRUE(gles_->finalGroupPushPassThrough());
    ref.pushPass();
    gles_->finalTileApply(c1.data(), 1.0f, BlendMode::Difference, nullptr);
    ref.apply(c1, 1.0f, BlendMode::Difference, nullptr);
    // Niveau 2 : isolé Produit.
    ASSERT_TRUE(gles_->finalGroupPush());
    ref.push();
    gles_->finalTileApply(c2.data(), 1.0f, BlendMode::Normal, nullptr);
    ref.apply(c2, 1.0f, BlendMode::Normal, nullptr);
    // Niveau 3 : isolé Normal 50 % masqué, contient le calque actif (mode Superposition).
    ASSERT_TRUE(gles_->finalGroupPush());
    ref.push();
    gles_->finalApplyActive();
    refApplyActive(ref, BlendMode::Screen);
    gles_->finalTileApply(c3.data(), 0.8f, BlendMode::HardLight, clip.data());
    ref.apply(c3, 0.8f, BlendMode::HardLight, &clip);
    gles_->finalGroupPop(0.5f, BlendMode::Normal, nullptr, maskMid.data());
    ref.pop(0.5f, BlendMode::Normal, nullptr, &maskMid);
    gles_->finalGroupPop(1.0f, BlendMode::Multiply, nullptr, nullptr);
    ref.pop(1.0f, BlendMode::Multiply, nullptr, nullptr);
    gles_->finalGroupPopPassThrough(0.7f, maskTop.data());
    ref.popPass(0.7f, &maskTop);
    gles_->finalTileEnd();
    expectMatchesReference(ref.result(), 3, "3 niveaux : Transmettre > Produit > Normal 50 % + actif");
}

TEST_F(GroupedFinalTest, EngineComposesAnActiveLayerInsideAMaskedIsolatedGroup) {
    constexpr int size = 128;
    es_config cfg{};
    cfg.canvas_w = size;
    cfg.canvas_h = size;
    cfg.budget_bytes = 24u * 1024u * 1024u;
    test::TempDir doc;
    Engine engine(cfg, gles_.get());
    ASSERT_EQ(engine.glInit(), ES_OK);
    ASSERT_EQ(engine.openDocument(doc.path().c_str()), ES_OK);
    ASSERT_TRUE(gles_->supportsGroupedFinal());
    ASSERT_EQ(engine.setPresentOptions(0xFFF7F4EEu, 0.f, false, ES_GRID_NONE, 0.f, 0), ES_OK);
    ASSERT_EQ(engine.fill(50, 50, 0xFF2266CCu, 0.f, 0, false), ES_OK);

    const int outer = engine.groupAdd(0, -1);
    ASSERT_GT(outer, 0);
    const int group = engine.groupAdd(outer, -1);
    ASSERT_GT(group, 0);
    ASSERT_EQ(engine.setLayerProps(outer, 0.75f, ES_BLEND_NORMAL, true, false, false), ES_OK);
    const int active = engine.addLayer(2);
    ASSERT_GT(active, 0);
    ASSERT_EQ(engine.reparentLayer(active, group, 0), ES_OK);
    ASSERT_EQ(engine.setActiveLayer(active), ES_OK);
    ASSERT_EQ(engine.fill(50, 50, 0xFFDDA030u, 0.f, 0, false), ES_OK);
    ASSERT_EQ(engine.setLayerProps(active, 0.8f, ES_BLEND_MULTIPLY, true, false, false), ES_OK);
    ASSERT_EQ(engine.setLayerProps(group, 0.5f, ES_BLEND_NORMAL, true, false, false), ES_OK);
    const float lasso[] = {18, 19, 105, 19, 105, 112, 18, 112};
    ASSERT_EQ(engine.selectionLasso(lasso, 4, 0), ES_OK);
    ASSERT_EQ(engine.maskAdd(group, ES_MASK_FROM_SELECTION), ES_OK);
    ASSERT_EQ(engine.selectionClear(), ES_OK);

    OffscreenTarget target;
    ASSERT_TRUE(target.create(size, size));
    glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
    glViewport(0, 0, size, size);
    const float view[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    engine.renderFull(view);
    std::vector<std::uint8_t> reference(size * size * 4);
    ASSERT_EQ(engine.exportBand(1.f, 0, size, reference.data()), ES_OK);
    expectTilesNear(target.readTopDown(), reference, 3, "Composition GLES du groupe et export CPU");
    EXPECT_GT(gles_->finalGroupBufferBytes(), 0);

    // Le même document reste lisible sur un profil qui n'autorise qu'un tampon de groupe.
    ASSERT_EQ(engine.setLimits(es_limits{1, 24}), ES_OK);
    ASSERT_EQ(engine.setLayerProps(outer, 0.6f, ES_BLEND_NORMAL, true, false, false), ES_OK);
    engine.renderFull(view);
    ASSERT_EQ(engine.exportBand(1.f, 0, size, reference.data()), ES_OK);
    expectTilesNear(target.readTopDown(), reference, 3, "Masque du groupe conservé avec un seul tampon GPU");
}

TEST_F(GroupedFinalTest, ResourcesAreBoundedByDepthAndReleasable) {
    if (!initCanvas()) {
        if (gles_->ready()) {
            GTEST_SKIP() << "programmes de groupe indisponibles : repli sans isolation";
        }
        return;
    }
    EXPECT_EQ(gles_->finalGroupBufferBytes(), 0) << "aucun tampon avant la première tuile groupée";
    gles_->setMaxGroupDepth(2);
    ASSERT_TRUE(gles_->finalTileBeginGrouped(0, 0));
    EXPECT_TRUE(gles_->finalGroupPush());
    EXPECT_TRUE(gles_->finalGroupPushPassThrough());
    EXPECT_FALSE(gles_->finalGroupPush()) << "au-delà de la profondeur maximale : refusé, rien n'est empilé";
    EXPECT_FALSE(gles_->finalGroupPushPassThrough());
    // 2 niveaux + source du calque actif (256 Kio chacun) + masque de tuile (64 Kio).
    const int bytes = gles_->finalGroupBufferBytes();
    EXPECT_EQ(bytes, 3 * static_cast<int>(kTileBytes) + kTileSize * kTileSize);
    gles_->finalGroupPopPassThrough(1.0f, nullptr);
    gles_->finalGroupPop(1.0f, BlendMode::Normal, nullptr, nullptr);
    gles_->finalTileEnd();

    // Les tampons sont réutilisés par les tuiles suivantes : pas de croissance.
    for (int i = 0; i < 5; ++i) {
        ASSERT_TRUE(gles_->finalTileBeginGrouped(0, 0));
        ASSERT_TRUE(gles_->finalGroupPush());
        gles_->finalGroupPop(1.0f, BlendMode::Normal, nullptr, nullptr);
        gles_->finalTileEnd();
    }
    EXPECT_EQ(gles_->finalGroupBufferBytes(), bytes);

    // Réduire la limite libère les niveaux au-dessus.
    gles_->setMaxGroupDepth(1);
    EXPECT_EQ(gles_->finalGroupBufferBytes(), bytes - static_cast<int>(kTileBytes));
    gles_->releaseGroupBuffers();
    EXPECT_EQ(gles_->finalGroupBufferBytes(), 0);
    // Réallocation à la demande après libération.
    ASSERT_TRUE(gles_->finalTileBeginGrouped(0, 0));
    EXPECT_TRUE(gles_->finalGroupPush());
    gles_->finalTileEnd();
}

TEST_F(GroupedFinalTest, UnavailableOperationsReportFalseSoTheEngineCanFallBack) {
    // Rendu non initialisé : tout est refusé sans plantage.
    EXPECT_FALSE(gles_->finalTileBeginGrouped(0, 0));
    EXPECT_FALSE(gles_->finalGroupPush());
    EXPECT_FALSE(gles_->finalGroupPushPassThrough());
    gles_->finalApplyActive();
    gles_->finalGroupPop(1.0f, BlendMode::Normal, nullptr, nullptr);
    gles_->finalGroupPopPassThrough(1.0f, nullptr);
    EXPECT_EQ(gles_->finalGroupBufferBytes(), 0);
    EXPECT_FALSE(gles_->setActiveTarget(ActiveTarget::Mask));
    EXPECT_FALSE(gles_->uploadMaskedLayerTile(0, 0, nullptr));

    ASSERT_TRUE(gles_->init(kW, kH));
    // Une tuile non groupée n'accepte pas de groupe, et une pile non ouverte ignore les dépilements.
    EXPECT_FALSE(gles_->finalGroupPush());
    gles_->finalGroupPop(1.0f, BlendMode::Normal, nullptr, nullptr);
    gles_->finalGroupPopPassThrough(1.0f, nullptr);
    gles_->finalTileBegin(0, 0);
    EXPECT_FALSE(gles_->finalGroupPush());
    gles_->finalTileEnd();
}

TEST_F(GroupedFinalTest, MaskTargetDisplayMultipliesLayerByMaskLevelInPresentAndFinal) {
    ASSERT_TRUE(gles_->init(kW, kH));
    EXPECT_FALSE(gles_->uploadMaskedLayerTile(0, 0, nullptr)) << "hors cible Masque";
    const auto layer = groupTestTile(kW, kH, 14, true);
    auto levels = std::vector<std::uint8_t>(kTileBytes, 0);   // masque en gris, alpha 255
    const auto maskBytes = groupTestMask(5);
    for (std::size_t p = 0; p < static_cast<std::size_t>(kTileSize) * kTileSize; ++p) {
        levels[p * 4u] = levels[p * 4u + 1] = levels[p * 4u + 2] = maskBytes[p];
        levels[p * 4u + 3] = 255;
    }
    ASSERT_TRUE(gles_->setActiveTarget(ActiveTarget::Mask));
    gles_->uploadActiveTile(0, 0, levels.data());
    EXPECT_TRUE(gles_->uploadMaskedLayerTile(0, 0, layer.data()));
    gles_->setActiveOpacity(0.85f);

    // Référence : le calque multiplié par le niveau, comme un calque actif ordinaire à 85 %.
    std::vector<std::uint8_t> masked(kTileBytes, 0);
    for (int y = 0; y < kH; ++y) {
        for (int x = 0; x < kW; ++x) {
            const std::size_t p = static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x);
            for (std::size_t c = 0; c < 4u; ++c) {
                masked[p * 4u + c] = pixel_math::mul255(layer[p * 4u + c], maskBytes[p]);
            }
        }
    }
    CpuRenderBackend cpu;
    ASSERT_TRUE(cpu.init(kW, kH));
    cpu.setScreenSize(kW, kH);
    cpu.uploadActiveTile(0, 0, masked.data());
    cpu.setActiveOpacity(0.85f);

    OffscreenTarget target;
    ASSERT_TRUE(target.create(kW, kH));
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    auto compare = [&](const char* label) {
        glBindFramebuffer(GL_FRAMEBUFFER, target.fbo);
        glViewport(0, 0, kW, kH);
        gles_->present(identity, CanvasRect{}, nullptr, 0);
        cpu.present(identity, CanvasRect{}, nullptr, 0);
        const auto glScreen = target.readTopDown();
        for (std::size_t i = 0; i < glScreen.size(); ++i) {
            ASSERT_NEAR(glScreen[i], cpu.screen()[i], 3) << label << " octet " << i;
        }
    };
    compare("present, cible Masque");

    // Mode final (below + actif masqué) : même image.
    gles_->setFinalMode(true);
    cpu.setFinalMode(true);
    gles_->finalTileBegin(0, 0);
    gles_->finalTileEnd();
    cpu.finalTileBegin(0, 0);
    cpu.finalTileEnd();
    cpu.setFinalMode(true);
    compare("mode final, cible Masque");

    // Retour aux pixels : le calque s'affiche sans masque et la texture dédiée est libérée.
    gles_->setFinalMode(false);
    cpu.setFinalMode(false);
    EXPECT_TRUE(gles_->setActiveTarget(ActiveTarget::Pixels));
    EXPECT_FALSE(gles_->uploadMaskedLayerTile(0, 0, layer.data()));
    gles_->uploadActiveTile(0, 0, layer.data());
    cpu.uploadActiveTile(0, 0, layer.data());
    compare("retour en cible Pixels");
}


} // namespace
} // namespace esquisse
