// Parité CPU / GLES de la présentation : mosaïque du motif raccordable et négatif. Données fabriquées uniquement.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <vector>

#include "GlesRenderBackend.hpp"
#include "render_cpu/CpuRenderBackend.hpp"
#include "tiles/TileConstants.hpp"

#ifndef EGL_PLATFORM_SURFACELESS_MESA
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif

namespace esquisse {
namespace {

constexpr int kW = 64, kH = 48, kSW = 256, kSH = 192;

class GlesPresentationTest : public ::testing::Test {
protected:
    void SetUp() override {
        auto platform = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
        if (platform != nullptr) {
            display_ = platform(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        }
        if (display_ == EGL_NO_DISPLAY || !eglInitialize(display_, nullptr, nullptr)) {
            display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            if (display_ == EGL_NO_DISPLAY || !eglInitialize(display_, nullptr, nullptr)) {
                GTEST_SKIP() << "EGL indisponible";
            }
        }
        eglBindAPI(EGL_OPENGL_ES_API);
        const EGLint config[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                                 EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
        EGLConfig cfg = nullptr;
        EGLint count = 0;
        const EGLint context[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        const EGLint size[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
        if (!eglChooseConfig(display_, config, &cfg, 1, &count) || count < 1) {
            GTEST_SKIP() << "pas de configuration GLES 3";
        }
        context_ = eglCreateContext(display_, cfg, EGL_NO_CONTEXT, context);
        surface_ = eglCreatePbufferSurface(display_, cfg, size);
        if (context_ == EGL_NO_CONTEXT || !eglMakeCurrent(display_, surface_, surface_, context_)) {
            GTEST_SKIP() << "contexte GLES 3 indisponible";
        }

        glGenTextures(1, &tex_);
        glBindTexture(GL_TEXTURE_2D, tex_);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, kSW, kSH);
        glGenFramebuffers(1, &fbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex_, 0);
        glBindTexture(GL_TEXTURE_2D, 0);

        gles_ = createGlesRenderBackend();
        ASSERT_TRUE(gles_->init(kW, kH));
        ASSERT_TRUE(cpu_.init(kW, kH));
        cpu_.setScreenSize(kSW, kSH);

        std::vector<std::uint8_t> tile(kTileBytes, 0);
        for (int y = 2; y < 20; ++y) {
            for (int x = 0; x < 24; ++x) {
                const std::size_t i = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
                tile[i] = 200;
                tile[i + 1] = 90;
                tile[i + 3] = 255;
            }
        }
        gles_->uploadActiveTile(0, 0, tile.data());
        cpu_.uploadActiveTile(0, 0, tile.data());
    }

    void TearDown() override {
        if (gles_) {
            gles_->release();
        }
        if (display_ != EGL_NO_DISPLAY) {
            eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            eglTerminate(display_);
        }
    }

    template <typename Fn>
    void both(Fn&& fn) {
        fn(static_cast<RenderBackend&>(*gles_));
        fn(static_cast<RenderBackend&>(cpu_));
    }

    void present(const float view[9], const CanvasRect& dirty, const std::vector<Dab>& dabs) {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
        glViewport(0, 0, kSW, kSH);
        both([&](RenderBackend& b) {
            b.present(view, dirty, dabs.empty() ? nullptr : dabs.data(), static_cast<int>(dabs.size()));
        });
    }

    // Pixels dont un canal s'écarte du rendu CPU de plus de 2 niveaux.
    int mismatches() {
        std::vector<std::uint8_t> gl(static_cast<std::size_t>(kSW) * kSH * 4u);
        glReadPixels(0, 0, kSW, kSH, GL_RGBA, GL_UNSIGNED_BYTE, gl.data());
        int bad = 0;
        for (int y = 0; y < kSH; ++y) {
            for (int x = 0; x < kSW; ++x) {
                const std::size_t g = (static_cast<std::size_t>(kSH - 1 - y) * kSW + static_cast<std::size_t>(x)) * 4u;
                const std::size_t c = (static_cast<std::size_t>(y) * kSW + static_cast<std::size_t>(x)) * 4u;
                for (int k = 0; k < 3; ++k) {
                    if (std::abs(static_cast<int>(gl[g + k]) - static_cast<int>(cpu_.screen()[c + k])) > 2) {
                        ++bad;
                        break;
                    }
                }
            }
        }
        return bad;
    }

    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLSurface surface_ = EGL_NO_SURFACE;
    EGLContext context_ = EGL_NO_CONTEXT;
    GLuint tex_ = 0, fbo_ = 0;
    std::unique_ptr<GlesRenderBackend> gles_;
    CpuRenderBackend cpu_;
};

TEST_F(GlesPresentationTest, MosaicAndNegativeMatchCpuOnFullAndPartialRedraws) {
    // Échelle 1, puis vue agrandie et débordant de l'écran.
    const float views[2][9] = {{1.f, 0.f, 96.f, 0.f, 1.f, 72.f, 0.f, 0.f, 1.f},
                               {2.f, 0.f, 60.f, 0.f, 2.f, 44.f, 0.f, 0.f, 1.f}};
    StrokeStyle style;
    style.rgba = 0xFF2060C0u;
    for (int v = 0; v < 2; ++v) {
        for (int mode = 0; mode <= 3; ++mode) {
            for (const bool negative : {false, true}) {
                SCOPED_TRACE(testing::Message() << "vue " << v << " mode " << mode << " négatif " << negative);
                PresentOptions options;
                options.paperGrain = 0.0f;
                options.negative = negative;
                both([&](RenderBackend& b) {
                    b.clearWet(CanvasRect{0, 0, kW, kH});
                    b.setPresentOptions(options);
                    b.setTileableMode(mode);
                    b.beginStroke(style);
                });
                present(views[v], CanvasRect{}, {});
                EXPECT_EQ(mismatches(), 0) << "image complète";

                // Trait à cheval sur le bord droit, redessin du seul rectangle sale (toute la largeur).
                const Dab wet{static_cast<float>(kW) - 1.0f, 30.0f, 6.0f, 1.0f, 0.0f, 1.0f, 0, {}};
                both([&](RenderBackend& b) { b.stampWet(&wet, 1); });
                const Dab predicted{40.0f, 1.0f, 5.0f, 1.0f, 0.0f, 1.0f, 0, {}};
                present(views[v], CanvasRect{0, 0, kW, kH}, {predicted});
                EXPECT_LE(mismatches(), 40) << "redessin partiel avec tampon provisoire (bord anticrénelé)";
            }
        }
    }
}

TEST_F(GlesPresentationTest, SmallDirtyRectLeavesTheRestOfEveryCopyUntouched) {
    const float view[9] = {1.f, 0.f, 96.f, 0.f, 1.f, 72.f, 0.f, 0.f, 1.f};
    PresentOptions options;
    options.paperGrain = 0.0f;
    StrokeStyle style;
    style.rgba = 0xFF00A000u;
    both([&](RenderBackend& b) {
        b.setPresentOptions(options);
        b.setTileableMode(1);
        b.beginStroke(style);
    });
    present(view, CanvasRect{}, {});
    const Dab wet{40.0f, 30.0f, 4.0f, 1.0f, 0.0f, 1.0f, 0, {}};
    both([&](RenderBackend& b) { b.stampWet(&wet, 1); });
    present(view, CanvasRect{35, 25, 46, 36}, {});
    EXPECT_LE(mismatches(), 40);
}

}  // namespace
}  // namespace esquisse
