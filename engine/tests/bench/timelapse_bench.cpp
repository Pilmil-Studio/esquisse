#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "core/Engine.hpp"
#include "esquisse_engine.h"
#include "lz4/lz4.h"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse::bench {
namespace {

constexpr float kIdentityView[9] = {
    1.0f, 0.0f, 0.0f,
    0.0f, 1.0f, 0.0f,
    0.0f, 0.0f, 1.0f
};

class XorShift64 {
public:
    explicit XorShift64(std::uint64_t seed) noexcept : state_(seed ? seed : 0x9E3779B97F4A7C15ULL) {}

    std::uint64_t nextU64() noexcept {
        std::uint64_t x = state_;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        state_ = x;
        return x;
    }

    float uniform01() noexcept {
        return static_cast<float>((nextU64() >> 40) & 0xFFFFFFULL) / static_cast<float>(0x1000000ULL);
    }

    float range(float lo, float hi) noexcept {
        return lo + (hi - lo) * uniform01();
    }

    int rangeInt(int lo, int hiInclusive) noexcept {
        if (hiInclusive <= lo) return lo;
        const std::uint64_t span = static_cast<std::uint64_t>(hiInclusive - lo + 1);
        return lo + static_cast<int>(nextU64() % span);
    }

private:
    std::uint64_t state_;
};

long readProcStatusKb(const char* key) {
    std::FILE* f = std::fopen("/proc/self/status", "r");
    if (!f) return -1;
    char line[256];
    const std::size_t keyLen = std::strlen(key);
    long value = -1;
    while (std::fgets(line, sizeof(line), f)) {
        if (std::strncmp(line, key, keyLen) == 0 && line[keyLen] == ':') {
            value = std::strtol(line + keyLen + 1, nullptr, 10);
            break;
        }
    }
    std::fclose(f);
    return value;
}

void buildRealisticDocument300Strokes(es_engine* e, int canvasW, int canvasH) {
    // 3 calques : 1 = esquisse (Normal, 0.90), 2 = couleurs/ombres (Multiply, 0.85), 3 = encrage (Normal, 1.0)
    ASSERT_EQ(es_layer_set_props(e, 1, 0.90f, ES_BLEND_NORMAL, 1, 0, 0), ES_OK);
    const int layer2 = es_layer_add(e, 1);
    ASSERT_GT(layer2, 1);
    ASSERT_EQ(es_layer_set_props(e, layer2, 0.85f, ES_BLEND_MULTIPLY, 1, 0, 0), ES_OK);
    const int layer3 = es_layer_add(e, 2);
    ASSERT_GT(layer3, 1);
    ASSERT_EQ(es_layer_set_props(e, layer3, 1.00f, ES_BLEND_NORMAL, 1, 0, 0), ES_OK);

    const int layerIds[3] = {1, layer2, layer3};
    const std::uint32_t palette[8] = {
        0xFF2B2D42u, 0xFF8D99AEu, 0xFFD90429u, 0xFFEF233Cu,
        0xFF2A9D8Fu, 0xFFE9C46Au, 0xFFF4A261u, 0xFFE76F51u
    };

    XorShift64 rng(0xC0FFEE20261129ULL);
    int currentLayer = layer3; // es_layer_add sélectionne ou non : forçons explicitement
    ASSERT_EQ(es_layer_set_active(e, layerIds[0]), ES_OK);
    currentLayer = layerIds[0];

    double tMs = 0.0;
    for (int i = 0; i < 300; ++i) {
        // Alterne entre les 3 calques par phases réalistes avec quelques retours.
        int targetLayerIdx = 0;
        if (i < 95) {
            targetLayerIdx = 0;
        } else if (i < 205) {
            targetLayerIdx = (i % 17 == 0) ? 0 : 1;
        } else {
            targetLayerIdx = (i % 19 == 0) ? 1 : 2;
        }
        const int targetLayer = layerIds[targetLayerIdx];
        if (targetLayer != currentLayer) {
            ASSERT_EQ(es_layer_set_active(e, targetLayer), ES_OK);
            currentLayer = targetLayer;
        }

        // Longueurs variées : ~35% courts (détails/hachures), ~45% moyens, ~20% longs.
        const float kindRoll = rng.uniform01();
        float lengthPx = 0.0f;
        int sampleCount = 0;
        float radius = 4.0f;
        if (kindRoll < 0.35f) {
            lengthPx = rng.range(25.0f, 95.0f);
            sampleCount = rng.rangeInt(6, 12);
            radius = rng.range(1.8f, 5.5f);
        } else if (kindRoll < 0.80f) {
            lengthPx = rng.range(120.0f, 440.0f);
            sampleCount = rng.rangeInt(16, 32);
            radius = rng.range(4.0f, 13.0f);
        } else {
            lengthPx = rng.range(480.0f, 1250.0f);
            sampleCount = rng.rangeInt(38, 68);
            radius = rng.range(8.0f, 22.0f);
        }

        int brush = ES_BRUSH_PENCIL;
        if (targetLayerIdx == 0) {
            brush = (i % 9 == 0) ? ES_BRUSH_ERASER : ES_BRUSH_PENCIL;
        } else if (targetLayerIdx == 1) {
            const int mod = i % 10;
            if (mod < 4) brush = ES_BRUSH_MARKER;
            else if (mod < 7) brush = ES_BRUSH_WATERCOLOR;
            else if (mod < 9) brush = ES_BRUSH_SOFT;
            else brush = ES_BRUSH_SMUDGE;
        } else {
            brush = (i % 12 == 0) ? ES_BRUSH_ERASER : ((i % 3 == 0) ? ES_BRUSH_BRUSH : ES_BRUSH_PEN);
        }

        const std::uint32_t color = palette[rng.rangeInt(0, 7)];
        const float opacity = (brush == ES_BRUSH_WATERCOLOR) ? rng.range(0.35f, 0.75f) : rng.range(0.65f, 1.0f);
        const std::uint64_t seed = rng.nextU64();

        const float x0 = rng.range(60.0f, static_cast<float>(canvasW - 60));
        const float y0 = rng.range(60.0f, static_cast<float>(canvasH - 60));
        const float baseAngle = rng.range(0.0f, 6.2831853f);
        const float curveAmp = lengthPx * rng.range(-0.22f, 0.22f);
        const float cosA = std::cos(baseAngle);
        const float sinA = std::sin(baseAngle);

        auto pointAt = [&](float u, float& ox, float& oy) {
            const float along = u * lengthPx;
            const float perp = std::sin(u * 3.14159265f) * curveAmp;
            ox = std::clamp(x0 + cosA * along - sinA * perp, 4.0f, static_cast<float>(canvasW - 4));
            oy = std::clamp(y0 + sinA * along + cosA * perp, 4.0f, static_cast<float>(canvasH - 4));
        };

        es_raw_sample first{};
        pointAt(0.0f, first.sx, first.sy);
        first.t_ms = tMs;
        first.pressure = 0.35f;
        first.touch_major = -1.0f;
        first.tilt = 0.2f;
        first.orientation = 0.0f;

        ASSERT_EQ(es_stroke_begin(e, brush, radius, color, opacity, seed, kIdentityView, &first), ES_OK);

        std::vector<es_raw_sample> samples;
        samples.reserve(static_cast<std::size_t>(sampleCount));
        for (int s = 1; s <= sampleCount; ++s) {
            const float u = static_cast<float>(s) / static_cast<float>(sampleCount);
            es_raw_sample smp{};
            pointAt(u, smp.sx, smp.sy);
            tMs += 6.0;
            smp.t_ms = tMs;
            smp.pressure = std::clamp(0.30f + 0.60f * std::sin(u * 3.14159265f), 0.15f, 0.98f);
            smp.touch_major = -1.0f;
            smp.tilt = 0.2f;
            smp.orientation = 0.0f;
            samples.push_back(smp);
        }
        ASSERT_EQ(es_stroke_add(e, samples.data(), static_cast<int>(samples.size())), ES_OK);
        ASSERT_EQ(es_stroke_end(e), ES_OK);
        tMs += 40.0;
    }
}

void runTimelapseBenchAndVerify() {
    constexpr int kCanvasW = 1200;
    constexpr int kCanvasH = 1920;
    constexpr int kMaxSide = 720;

    test::TempDir docDir;
    CpuRenderBackend backend;
    es_config cfg{};
    cfg.budget_bytes = 24u * 1024u * 1024u;
    cfg.canvas_w = static_cast<std::uint32_t>(kCanvasW);
    cfg.canvas_h = static_cast<std::uint32_t>(kCanvasH);
    cfg.dp_per_px = 1.5f;

    es_engine* e = es_engine_create(&cfg, &backend);
    ASSERT_NE(e, nullptr);
    ASSERT_EQ(es_gl_init(e), ES_OK);
    ASSERT_EQ(es_doc_open(e, docDir.path().c_str()), ES_OK);

    const auto tBuild0 = std::chrono::steady_clock::now();
    buildRealisticDocument300Strokes(e, kCanvasW, kCanvasH);
    const auto tBuild1 = std::chrono::steady_clock::now();
    const double buildMs = std::chrono::duration<double, std::milli>(tBuild1 - tBuild0).count();

    const int historySteps = es_history_count(e);
    ASSERT_GE(historySteps, 300);
    const int strokesPerFrame = std::max(1, (historySteps + 119) / 120);  // ~10 s à 12 images/s, comme l'appli

    // Libère les tampons CPU du moteur principal pour reproduire l'empreinte RAM réelle
    // (sur l'appareil, le moteur principal utilise GLES en VRAM, pas un second CpuRenderBackend).
    es_gl_release(e);

    const char* dumpPath = std::getenv("ESQUISSE_DUMP_LZ4");
    const char* comparePath = std::getenv("ESQUISSE_COMPARE_LZ4");
    std::FILE* dumpFile = nullptr;
    std::FILE* compareFile = nullptr;
    int expectedFrames = 0, expectedW = 0, expectedH = 0;

    if (dumpPath && *dumpPath) {
        dumpFile = std::fopen(dumpPath, "wb");
        ASSERT_NE(dumpFile, nullptr);
        // Header placeholder: [frameCount, width, height]
        const std::int32_t hdr[3] = {0, 0, 0};
        ASSERT_EQ(std::fwrite(hdr, sizeof(std::int32_t), 3, dumpFile), 3u);
    }
    if (comparePath && *comparePath) {
        compareFile = std::fopen(comparePath, "rb");
        ASSERT_NE(compareFile, nullptr);
        std::int32_t hdr[3] = {0, 0, 0};
        ASSERT_EQ(std::fread(hdr, sizeof(std::int32_t), 3, compareFile), 3u);
        expectedFrames = hdr[0];
        expectedW = hdr[1];
        expectedH = hdr[2];
    }

    std::vector<std::uint8_t> frameBuf(static_cast<std::size_t>(kMaxSide) * kCanvasH * 4u, 0u);
    std::vector<char> lz4Scratch;
    std::vector<std::uint8_t> refFrameBuf;
    int maxChannelDiff = 0;
    std::uint64_t differingChannels = 0;

    const long rssBeforeKb = readProcStatusKb("VmRSS");

    const auto tWall0 = std::chrono::steady_clock::now();
    ASSERT_EQ(es_timelapse_open(e, kMaxSide, strokesPerFrame), ES_OK);

    int frameCount = 0;
    int outW = 0;
    int outH = 0;
    double ioVerifyMs = 0.0;

    while (true) {
        int w = 0, h = 0;
        const int rc = es_timelapse_next(e, frameBuf.data(), &w, &h);
        ASSERT_GE(rc, 0);
        if (rc == 0) {
            break;
        }
        outW = w;
        outH = h;
        ++frameCount;

        if (dumpFile || compareFile) {
            const auto tIo0 = std::chrono::steady_clock::now();
            const int rawBytes = w * h * 4;
            if (dumpFile) {
                const int bound = LZ4_compressBound(rawBytes);
                lz4Scratch.resize(static_cast<std::size_t>(bound));
                const int compLen = LZ4_compress_default(
                    reinterpret_cast<const char*>(frameBuf.data()), lz4Scratch.data(), rawBytes, bound);
                ASSERT_GT(compLen, 0);
                const std::int32_t cLen32 = compLen;
                ASSERT_EQ(std::fwrite(&cLen32, sizeof(cLen32), 1, dumpFile), 1u);
                ASSERT_EQ(std::fwrite(lz4Scratch.data(), 1, static_cast<std::size_t>(compLen), dumpFile),
                          static_cast<std::size_t>(compLen));
            }
            if (compareFile) {
                ASSERT_EQ(w, expectedW);
                ASSERT_EQ(h, expectedH);
                std::int32_t cLen32 = 0;
                ASSERT_EQ(std::fread(&cLen32, sizeof(cLen32), 1, compareFile), 1u);
                ASSERT_GT(cLen32, 0);
                lz4Scratch.resize(static_cast<std::size_t>(cLen32));
                ASSERT_EQ(std::fread(lz4Scratch.data(), 1, static_cast<std::size_t>(cLen32), compareFile),
                          static_cast<std::size_t>(cLen32));
                refFrameBuf.resize(static_cast<std::size_t>(rawBytes));
                const int dec = LZ4_decompress_safe(
                    lz4Scratch.data(), reinterpret_cast<char*>(refFrameBuf.data()), cLen32, rawBytes);
                ASSERT_EQ(dec, rawBytes);
                for (int idx = 0; idx < rawBytes; ++idx) {
                    const int d = std::abs(static_cast<int>(frameBuf[static_cast<std::size_t>(idx)]) -
                                           static_cast<int>(refFrameBuf[static_cast<std::size_t>(idx)]));
                    if (d > 0) {
                        ++differingChannels;
                        if (d > maxChannelDiff) {
                            maxChannelDiff = d;
                        }
                    }
                }
            }
            const auto tIo1 = std::chrono::steady_clock::now();
            ioVerifyMs += std::chrono::duration<double, std::milli>(tIo1 - tIo0).count();
        }
    }

    es_timelapse_close(e);
    const auto tWall1 = std::chrono::steady_clock::now();

    if (dumpFile) {
        std::fseek(dumpFile, 0, SEEK_SET);
        const std::int32_t hdr[3] = {frameCount, outW, outH};
        ASSERT_EQ(std::fwrite(hdr, sizeof(std::int32_t), 3, dumpFile), 3u);
        std::fclose(dumpFile);
    }
    if (compareFile) {
        std::fclose(compareFile);
        EXPECT_EQ(frameCount, expectedFrames);
        EXPECT_LE(maxChannelDiff, 2) << "Écart maximal par canal supérieur à ±2";
    }

    // Vérifie aussi que la dernière image correspond à es_render_thumbnail (±2 max par canal).
    std::vector<std::uint8_t> finalThumb(static_cast<std::size_t>(outW) * static_cast<std::size_t>(outH) * 4u, 0u);
    int tw = 0, th = 0;
    ASSERT_EQ(es_render_thumbnail(e, kMaxSide, finalThumb.data(), &tw, &th), ES_OK);
    ASSERT_EQ(tw, outW);
    ASSERT_EQ(th, outH);
    int thumbMaxDiff = 0;
    for (std::size_t i = 0; i < finalThumb.size(); ++i) {
        thumbMaxDiff = std::max(thumbMaxDiff,
                                std::abs(static_cast<int>(frameBuf[i]) - static_cast<int>(finalThumb[i])));
    }
    EXPECT_LE(thumbMaxDiff, 2);

    const Engine::TimelapseStats stats = Engine::lastGlobalTimelapseStats();
    const double wallTotalMs = std::chrono::duration<double, std::milli>(tWall1 - tWall0).count() - ioVerifyMs;
    const double openMs = static_cast<double>(stats.openNs) / 1e6;
    const double replayMs = static_cast<double>(stats.replayNs) / 1e6;
    const double composeMs = static_cast<double>(stats.composeNs) / 1e6;
    const double downscaleMs = static_cast<double>(stats.downscaleNs) / 1e6;
    const double closeMs = static_cast<double>(stats.closeNs) / 1e6;
    const long vmHwmKb = readProcStatusKb("VmHWM");

    std::printf(
        "\n=== TIMELAPSE BENCH (%dx%d -> %dx%d, %d etapes, %d images, spf=%d) ===\n"
        "  creation doc : %8.2f ms\n"
        "  open         : %8.2f ms\n"
        "  rejeu traits : %8.2f ms (%.2f ms/etape)\n"
        "  composition  : %8.2f ms (%.2f ms/image)\n"
        "  reduction    : %8.2f ms (%.2f ms/image)\n"
        "  close        : %8.2f ms\n"
        "  TOTAL moteur : %8.2f ms (%.3f s)\n"
        "  RSS avant    : %ld Ko (%.1f Mo) | Pic VmHWM : %ld Ko (%.1f Mo)\n"
        "  ecart thumb  : max=%d\n",
        kCanvasW, kCanvasH, outW, outH, historySteps, frameCount, strokesPerFrame,
        buildMs, openMs,
        replayMs, replayMs / static_cast<double>(std::max(1, historySteps)),
        composeMs, composeMs / static_cast<double>(std::max(1, frameCount)),
        downscaleMs, downscaleMs / static_cast<double>(std::max(1, frameCount)),
        closeMs, wallTotalMs, wallTotalMs / 1000.0,
        rssBeforeKb, static_cast<double>(rssBeforeKb) / 1024.0,
        vmHwmKb, static_cast<double>(vmHwmKb) / 1024.0,
        thumbMaxDiff);
    if (comparePath && *comparePath) {
        std::printf("  comparaison  : maxDiff=%d, canaux differents=%llu\n",
                    maxChannelDiff, static_cast<unsigned long long>(differingChannels));
    }
    std::fflush(stdout);

    ASSERT_EQ(es_doc_close(e), ES_OK);
    es_engine_destroy(e);
}

TEST(TimelapseBench, DISABLED_Measure300Strokes) {
    runTimelapseBenchAndVerify();
}

} // namespace
} // namespace esquisse::bench
