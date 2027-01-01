// Rejoue un fichier de traits dans le vrai moteur Esquisse (rendu GLES sans écran) et exporte le
// feuillet en PNG. Sert aux visuels de la fiche Play : ce qu'on y voit sort des vraies brosses.
//
// Format d'entrée (texte, une commande par ligne, # = commentaire) :
//   canvas <largeur> <hauteur> <papier 0xAARRGGBB> <grain 0..1>
//   layer                                    nouveau calque au-dessus, devient actif
//   stroke <brosse> <rayon> <0xRRGGBB> <opacité> <graine>
//   <x> <y> <pression>                        points du trait, en pixels de toile
//   end
//
// Construction : cmake -S scripts/croquis -B build-croquis -G Ninja && cmake --build build-croquis
// (il faut libEGL et libGLESv2 de Mesa : rendu logiciel sans écran).
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "GlesRenderBackend.hpp"
#include "esquisse_engine.h"

#ifndef EGL_PLATFORM_SURFACELESS_MESA
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#endif

namespace {

constexpr float kIdentity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

bool initEgl() {
    auto getPlatformDpy = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        eglGetProcAddress("eglGetPlatformDisplayEXT"));
    EGLDisplay dpy = EGL_NO_DISPLAY;
    EGLint maj = 0, min = 0;
    if (getPlatformDpy) dpy = getPlatformDpy(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
    if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, &maj, &min)) {
        dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (dpy == EGL_NO_DISPLAY || !eglInitialize(dpy, &maj, &min)) return false;
    }
    eglBindAPI(EGL_OPENGL_ES_API);
    const EGLint attribs[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                              EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE};
    EGLConfig cfg = nullptr;
    EGLint n = 0;
    if (!eglChooseConfig(dpy, attribs, &cfg, 1, &n) || n < 1) return false;
    const EGLint ctxAttribs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctxAttribs);
    if (ctx == EGL_NO_CONTEXT) return false;
    if (eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) return true;
    const EGLint pb[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    EGLSurface surf = eglCreatePbufferSurface(dpy, cfg, pb);
    return surf != EGL_NO_SURFACE && eglMakeCurrent(dpy, surf, surf, ctx);
}

es_raw_sample sample(float x, float y, double t, float p) {
    es_raw_sample s{};
    s.sx = x;
    s.sy = y;
    s.t_ms = t;
    s.pressure = p;
    s.touch_major = -1.0f;
    return s;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 4 && argc != 5) {
        std::fprintf(stderr, "usage : croquis <traits.txt> <dossier-document> <sortie.png> [sortie.ora]\n");
        return 2;
    }
    if (!initEgl()) {
        std::fprintf(stderr, "EGL/GLES 3 indisponible\n");
        return 1;
    }
    std::ifstream in(argv[1]);
    std::string line;
    std::unique_ptr<esquisse::GlesRenderBackend> backend = esquisse::createGlesRenderBackend();
    es_engine* e = nullptr;
    std::vector<es_raw_sample> pts;
    int brush = 0;
    float radius = 4.0f, opacity = 1.0f;
    unsigned color = 0;
    unsigned long long seed = 1;
    double t = 0.0;
    bool inStroke = false;
    int strokes = 0;
    const char* frames = std::getenv("ESQUISSE_FRAMES");
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream ss(line);
        std::string cmd;
        ss >> cmd;
        if (cmd == "canvas") {
            int w = 0, h = 0;
            std::string paper;
            float grain = 0.0f;
            ss >> w >> h >> paper >> grain;
            es_config cfg{};
            cfg.budget_bytes = 512u * 1024u * 1024u;
            cfg.canvas_w = static_cast<uint32_t>(w);
            cfg.canvas_h = static_cast<uint32_t>(h);
            cfg.dp_per_px = 2.0f;
            e = es_engine_create(&cfg, backend.get());
            if (!e || es_gl_init(e) != ES_OK || es_doc_open(e, argv[2]) != ES_OK) {
                std::fprintf(stderr, "ouverture du moteur impossible\n");
                return 1;
            }
            es_set_present_options(e, static_cast<uint32_t>(std::stoul(paper, nullptr, 16)), grain, 0,
                                   ES_GRID_NONE, 0.0f, 0);
        } else if (cmd == "layer") {
            const int id = es_layer_add(e, es_layer_count(e));
            es_layer_set_active(e, id);
        } else if (cmd == "stroke") {
            std::string c;
            ss >> brush >> radius >> c >> opacity >> seed;
            color = 0xFF000000u | static_cast<unsigned>(std::stoul(c, nullptr, 16));
            pts.clear();
            inStroke = true;
        } else if (cmd == "end") {
            if (pts.size() >= 2) {
                if (es_stroke_begin(e, brush, radius, color, opacity, seed, kIdentity, &pts[0]) == ES_OK) {
                    es_stroke_add(e, pts.data() + 1, static_cast<int>(pts.size() - 1));
                    es_stroke_end(e);
                    es_render_full(e, kIdentity);
                    while (es_idle(e, 20000) == 1) {
                    }
                    ++strokes;
                    if (frames && strokes % 3 == 0) {
                        auto path = std::string(frames) + "/" + std::to_string(strokes / 3) + ".png";
                        if (es_export_png(e, path.c_str(), 1) != ES_OK) return 1;
                    }
                }
            }
            inStroke = false;
        } else if (inStroke) {
            float x = std::stof(cmd), y = 0.0f, p = 0.7f;
            ss >> y >> p;
            t += 8.0;
            pts.push_back(sample(x, y, t, p));
        }
    }
    if (!e) return 1;
    es_render_full(e, kIdentity);
    while (es_idle(e, 20000) == 1) {
    }
    int rc = es_export_png(e, argv[3], 1);
    if (rc == ES_OK && argc == 5) rc = es_export_ora(e, argv[4]);   // à importer dans l'appli sur la tablette
    std::fprintf(stderr, "%d traits, export %s (%d)\n", strokes, argv[3], rc);
    es_doc_close(e);
    es_engine_destroy(e);
    return rc == ES_OK ? 0 : 1;
}
