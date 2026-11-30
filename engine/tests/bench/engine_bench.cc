// Mesure de l'ouverture d'un document réaliste et du coût des images pendant un trait.
// Rendu CPU (CpuRenderBackend) : sur la tablette, les temps incluent donc le dessin logiciel.
// Document : toile 1200x1920, 3 calques, 200 traits dont 30 après le dernier checkpoint.
// Usage : engine_bench [--budget-mo N] [--ouvertures N]   (TMPDIR choisit le dossier de travail)
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"

namespace {

using Clock = std::chrono::steady_clock;

double msSince(Clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}

// Temps CPU du thread appelant : stable quand la machine est chargée par d'autres processus.
double cpuMs() {
    timespec ts{};
    ::clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) / 1e6;
}

constexpr float kIdentity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

es_raw_sample raw(float x, float y, double t, float p = 0.7f) {
    es_raw_sample s{};
    s.sx = x;
    s.sy = y;
    s.t_ms = t;
    s.pressure = p;
    s.touch_major = -1.0f;
    return s;
}

es_config makeConfig(std::uint32_t budgetMo) {
    es_config cfg{};
    cfg.budget_bytes = budgetMo * 1024u * 1024u;
    cfg.canvas_w = 1200;
    cfg.canvas_h = 1920;
    cfg.dp_per_px = 1.5f;
    return cfg;
}

void removeTree(const std::string& dir) {
    DIR* d = ::opendir(dir.c_str());
    if (d == nullptr) {
        return;
    }
    while (const dirent* ent = ::readdir(d)) {
        if (std::strcmp(ent->d_name, ".") == 0 || std::strcmp(ent->d_name, "..") == 0) {
            continue;
        }
        ::unlink((dir + "/" + ent->d_name).c_str());
    }
    ::closedir(d);
    ::rmdir(dir.c_str());
}

void copyTree(const std::string& from, const std::string& to) {
    ::mkdir(to.c_str(), 0755);
    DIR* d = ::opendir(from.c_str());
    if (d == nullptr) {
        return;
    }
    std::vector<char> buf(1 << 20);
    while (const dirent* ent = ::readdir(d)) {
        if (ent->d_name[0] == '.') {
            continue;
        }
        FILE* in = std::fopen((from + "/" + ent->d_name).c_str(), "rb");
        FILE* out = std::fopen((to + "/" + ent->d_name).c_str(), "wb");
        if (in != nullptr && out != nullptr) {
            std::size_t n;
            while ((n = std::fread(buf.data(), 1, buf.size(), in)) > 0) {
                std::fwrite(buf.data(), 1, n, out);
            }
        }
        if (in != nullptr) std::fclose(in);
        if (out != nullptr) std::fclose(out);
    }
    ::closedir(d);
}

// Trait en zigzag de n segments : touche beaucoup de tuiles quand le rayon est grand.
bool zigzag(es_engine* e, std::mt19937_64& rng, int brush, float radius, int segments, double t0) {
    std::uniform_real_distribution<float> cx(60.0f, 1140.0f);
    std::uniform_real_distribution<float> cy(60.0f, 1860.0f);
    const es_raw_sample first = raw(cx(rng), cy(rng), t0);
    if (es_stroke_begin(e, brush, radius, 0xFF000000u | static_cast<std::uint32_t>(rng() & 0xFFFFFFu), 0.9f,
                        rng(), kIdentity, &first) != ES_OK) {
        return false;
    }
    float x = first.sx;
    float y = first.sy;
    double t = t0;
    for (int i = 0; i < segments; ++i) {
        const float nx = cx(rng);
        const float ny = cy(rng);
        std::vector<es_raw_sample> pts;
        for (int k = 1; k <= 6; ++k) {
            const float u = static_cast<float>(k) / 6.0f;
            t += 10.0;
            pts.push_back(raw(x + (nx - x) * u, y + (ny - y) * u, t));
        }
        if (es_stroke_add(e, pts.data(), static_cast<int>(pts.size())) != ES_OK) {
            return false;
        }
        x = nx;
        y = ny;
    }
    return es_stroke_end(e) == ES_OK;
}

bool buildDocument(const std::string& dir, const es_config& cfg) {
    esquisse::CpuRenderBackend backend;
    backend.setScreenSize(600, 960);
    es_engine* e = es_engine_create(&cfg, &backend);
    if (e == nullptr || es_doc_open(e, dir.c_str()) != ES_OK || es_gl_init(e) != ES_OK) {
        return false;
    }
    std::vector<int> layers = {1};
    for (int i = 0; i < 2; ++i) {
        const int id = es_layer_add(e, static_cast<int>(layers.size()));
        if (id < 1) {
            return false;
        }
        layers.push_back(id);
    }
    std::mt19937_64 rng(2026);
    double t = 0.0;
    for (int i = 0; i < 200; ++i) {
        if (i == 170 && es_doc_checkpoint(e) != ES_OK) {
            return false;
        }
        if (i % 7 == 0 && es_layer_set_active(e, layers[(i / 7) % layers.size()]) != ES_OK) {
            return false;
        }
        const int brush = (i % 3 == 0) ? ES_BRUSH_PENCIL : ES_BRUSH_PEN;
        const float radius = 5.0f + static_cast<float>(rng() % 30u);
        if (!zigzag(e, rng, brush, radius, 3, t)) {
            return false;
        }
        t += 1000.0;
    }
    // Arrêt sans fermeture : pas de checkpoint final, les 30 derniers traits restent dans le journal.
    es_engine_destroy(e);
    return true;
}

struct OpenTimes {
    double open = 0, glInit = 0, firstFrame = 0, total = 0, cpu = 0;
};

OpenTimes timeOpen(const std::string& dir, const es_config& cfg, bool keep, es_engine** outEngine,
                   esquisse::CpuRenderBackend* backend) {
    OpenTimes r;
    const auto t0 = Clock::now();
    const double c0 = cpuMs();
    es_engine* e = es_engine_create(&cfg, backend);
    auto t = Clock::now();
    const int rcOpen = es_doc_open(e, dir.c_str());
    r.open = msSince(t);
    t = Clock::now();
    const int rcGl = es_gl_init(e);
    r.glInit = msSince(t);
    t = Clock::now();
    es_render_full(e, kIdentity);
    r.firstFrame = msSince(t);
    r.total = msSince(t0);
    r.cpu = cpuMs() - c0;
    if (rcOpen != ES_OK || rcGl != ES_OK) {
        std::printf("ERREUR ouverture : open=%d gl_init=%d\n", rcOpen, rcGl);
    }
    if (keep) {
        *outEngine = e;
    } else {
        es_engine_destroy(e);
    }
    return r;
}

struct FrameStats {
    double maxFrame = 0, maxBegin = 0, maxEnd = 0, sumFrame = 0;
    int frames = 0;
};

// Enchaîne des traits larges ; chaque image = es_stroke_add + es_render_front. Avec withIdle,
// le travail de fond tourne entre les traits (4 ms par tranche) comme l'appli au calme.
FrameStats strokeFrames(es_engine* e, bool withIdle) {
    FrameStats st;
    std::mt19937_64 rng(77);
    std::uniform_real_distribution<float> cx(100.0f, 1100.0f);
    std::uniform_real_distribution<float> cy(100.0f, 1800.0f);
    double t = 1e6;
    for (int s = 0; s < 12; ++s) {
        float x = cx(rng);
        float y = cy(rng);
        double t0 = cpuMs();
        const es_raw_sample first = raw(x, y, t);
        es_stroke_begin(e, ES_BRUSH_PEN, 60.0f, 0xFF204060u, 0.9f, rng(), kIdentity, &first);
        st.maxBegin = std::max(st.maxBegin, (cpuMs() - t0));
        for (int f = 0; f < 40; ++f) {
            x = std::clamp(x + (cx(rng) - 600.0f) * 0.6f, 60.0f, 1140.0f);
            y = std::clamp(y + (cy(rng) - 950.0f) * 0.6f, 60.0f, 1860.0f);
            t += 16.0;
            const es_raw_sample p[2] = {raw(x - 3, y - 3, t - 8), raw(x, y, t)};
            t0 = cpuMs();
            es_stroke_add(e, p, 2);
            es_render_front(e, kIdentity, nullptr, 0);
            const double ms = (cpuMs() - t0);
            st.maxFrame = std::max(st.maxFrame, ms);
            st.sumFrame += ms;
            ++st.frames;
        }
        t0 = cpuMs();
        es_stroke_end(e);
        st.maxEnd = std::max(st.maxEnd, (cpuMs() - t0));
        if (withIdle) {
            for (int i = 0; i < 400 && es_idle(e, 4000) == 1; ++i) {
            }
        }
        t += 500.0;
    }
    return st;
}

} // namespace

int main(int argc, char** argv) {
    std::uint32_t budgetMo = 128;
    int openings = 3;
    for (int i = 1; i + 1 < argc; i += 2) {
        if (std::strcmp(argv[i], "--budget-mo") == 0) {
            budgetMo = static_cast<std::uint32_t>(std::atoi(argv[i + 1]));
        } else if (std::strcmp(argv[i], "--ouvertures") == 0) {
            openings = std::atoi(argv[i + 1]);
        }
    }
    const char* tmp = std::getenv("TMPDIR");
    const std::string dir = std::string(tmp != nullptr ? tmp : "/tmp") + "/esquisse_bench_" + std::to_string(::getpid());
    removeTree(dir);
    const es_config cfg = makeConfig(budgetMo);

    double t0 = cpuMs();
    if (!buildDocument(dir, cfg)) {
        std::printf("ERREUR : creation du document\n");
        removeTree(dir);
        return 1;
    }
    std::printf("creation du document : %.0f ms\n", (cpuMs() - t0));
    for (const char* name : {"journal.bin", "tiles.pack", "undo.pack", "state.bin"}) {
        struct stat st {};
        if (::stat((dir + "/" + name).c_str(), &st) == 0) {
            std::printf("  %s : %lld Ko\n", name, static_cast<long long>(st.st_size / 1024));
        }
    }

    std::vector<OpenTimes> runs;
    for (int i = 0; i < openings; ++i) {
        esquisse::CpuRenderBackend backend;
        backend.setScreenSize(600, 960);
        runs.push_back(timeOpen(dir, cfg, false, nullptr, &backend));
        std::printf("ouverture %d : es_doc_open %.0f ms, es_gl_init %.0f ms, 1re image %.0f ms, total %.0f ms\n",
                    i + 1, runs.back().open, runs.back().glInit, runs.back().firstFrame, runs.back().total);
        std::printf("   (temps CPU du thread : %.0f ms)\n", runs.back().cpu);
    }
    std::sort(runs.begin(), runs.end(), [](const OpenTimes& a, const OpenTimes& b) { return a.cpu < b.cpu; });
    std::printf("OUVERTURE (meilleure de N, sur le CPU) : open %.0f + gl_init %.0f + image %.0f = %.0f ms mur, %.0f ms CPU\n",
                runs[0].open, runs[0].glInit, runs[0].firstFrame,
                runs[0].total, runs[0].cpu);

    for (int mode = 0; mode < 2; ++mode) {
        esquisse::CpuRenderBackend backend;
        backend.setScreenSize(600, 960);
        es_engine* e = nullptr;
        const std::string work = dir + "_t" + std::to_string(mode);
        copyTree(dir, work);
        timeOpen(work, cfg, true, &e, &backend);
        const FrameStats st = strokeFrames(e, mode == 1);
        std::printf("TRAITS %s : image max %.2f ms, moyenne %.2f ms (%d images), es_stroke_begin max %.2f ms, "
                    "es_stroke_end max %.2f ms\n",
                    mode == 0 ? "sans idle" : "avec idle", st.maxFrame, st.sumFrame / st.frames, st.frames,
                    st.maxBegin, st.maxEnd);
        es_engine_destroy(e);
        removeTree(work);
    }
    removeTree(dir);
    return 0;
}
