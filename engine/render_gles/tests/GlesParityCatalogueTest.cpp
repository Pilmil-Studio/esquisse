// Joue le catalogue commun (engine/tests/parity) sur GLES 3.0 et le compare au rendu CPU.
// Avec ESQ_PARITY_REQUIRE_GPU=1 (CI), l'absence de contexte GL est un échec et non un test sauté.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ostream>

#include "GlesRenderBackend.hpp"
#include "../../tests/parity/ParityCatalogue.hpp"

#ifndef EGL_PLATFORM_SURFACELESS_MESA
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif

namespace esquisse::parity {

// Sans cela, ctest nomme chaque test d'après les octets du paramètre.
void PrintTo(const Scene& scene, std::ostream* out) { *out << scene.name; }

namespace {

class Context {
public:
    Context() {
        auto getPlatform = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
        if (getPlatform != nullptr) {
            display_ = getPlatform(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        }
        if (display_ == EGL_NO_DISPLAY || !eglInitialize(display_, nullptr, nullptr)) {
            display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
            if (display_ == EGL_NO_DISPLAY || !eglInitialize(display_, nullptr, nullptr)) {
                return;
            }
        }
        eglBindAPI(EGL_OPENGL_ES_API);
        const EGLint wanted[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE};
        EGLConfig config = nullptr;
        EGLint count = 0;
        if (!eglChooseConfig(display_, wanted, &config, 1, &count) || count < 1) {
            return;
        }
        const EGLint version[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
        context_ = eglCreateContext(display_, config, EGL_NO_CONTEXT, version);
        if (context_ == EGL_NO_CONTEXT) {
            return;
        }
        ok_ = eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, context_) == EGL_TRUE;
        if (!ok_) {
            const EGLint size[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
            surface_ = eglCreatePbufferSurface(display_, config, size);
            ok_ = surface_ != EGL_NO_SURFACE && eglMakeCurrent(display_, surface_, surface_, context_) == EGL_TRUE;
        }
    }
    ~Context() {
        if (display_ == EGL_NO_DISPLAY) return;
        eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (surface_ != EGL_NO_SURFACE) eglDestroySurface(display_, surface_);
        if (context_ != EGL_NO_CONTEXT) eglDestroyContext(display_, context_);
        eglTerminate(display_);
    }
    bool ok() const { return ok_; }

private:
    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLSurface surface_ = EGL_NO_SURFACE;
    EGLContext context_ = EGL_NO_CONTEXT;
    bool ok_ = false;
};

// Surface d'affichage : un FBO à la taille de la toile.
class GlesTarget final : public Target {
public:
    ~GlesTarget() override {
        backend_->release();
        backend_.reset();
        glDeleteFramebuffers(1, &fbo_);
        glDeleteTextures(1, &texture_);
    }
    RenderBackend& backend() override { return *backend_; }
    bool setSurface(int w, int h) override {
        w_ = w;
        h_ = h;
        glGenTextures(1, &texture_);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glBindTexture(GL_TEXTURE_2D, 0);
        glGenFramebuffers(1, &fbo_);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture_, 0);
        return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    void bindSurface() override {
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_);
        glViewport(0, 0, w_, h_);
    }
    std::vector<std::uint8_t> readSurface() override {
        const std::size_t row = static_cast<std::size_t>(w_) * 4u;
        std::vector<std::uint8_t> pixels(row * static_cast<std::size_t>(h_));
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_);
        glReadPixels(0, 0, w_, h_, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        for (int y = 0; y < h_ / 2; ++y) {
            std::swap_ranges(pixels.begin() + static_cast<std::ptrdiff_t>(row * static_cast<std::size_t>(y)),
                             pixels.begin() + static_cast<std::ptrdiff_t>(row * static_cast<std::size_t>(y + 1)),
                             pixels.begin() + static_cast<std::ptrdiff_t>(row * static_cast<std::size_t>(h_ - 1 - y)));
        }
        return pixels;
    }

private:
    std::unique_ptr<GlesRenderBackend> backend_ = createGlesRenderBackend();
    GLuint texture_ = 0;
    GLuint fbo_ = 0;
    int w_ = 0;
    int h_ = 0;
};

class GlesParity : public ::testing::TestWithParam<Scene> {};

TEST_P(GlesParity, MatchesCpu) {
    Context context;
    if (!context.ok()) {
        ASSERT_EQ(std::getenv("ESQ_PARITY_REQUIRE_GPU"), nullptr) << "aucun contexte GLES 3.0";
        GTEST_SKIP() << "aucun contexte GLES 3.0";
    }
    CpuTarget reference;
    const parity::Run expected = playScene(GetParam(), reference);
    GlesTarget gles;
    const parity::Run actual = playScene(GetParam(), gles);
    for (const std::string& error : expected.errors) ADD_FAILURE() << "CPU, " << error;
    for (const std::string& error : actual.errors) ADD_FAILURE() << "GLES, " << error;
    ASSERT_EQ(expected.captures.size(), actual.captures.size());
    for (std::size_t i = 0; i < expected.captures.size(); ++i) {
        const Difference d = compare(GetParam().name, expected.captures[i], actual.captures[i], Rendu::Gles);
        std::printf("%s\n", d.report.c_str());
        EXPECT_TRUE(d.ok) << GetParam().name << " / " << expected.captures[i].label;
    }
    EXPECT_EQ(glGetError(), static_cast<GLenum>(GL_NO_ERROR));
}

INSTANTIATE_TEST_SUITE_P(Catalogue, GlesParity, ::testing::ValuesIn(catalogue()),
                         [](const ::testing::TestParamInfo<Scene>& info) { return std::string(info.param.name); });

} // namespace
} // namespace esquisse::parity
