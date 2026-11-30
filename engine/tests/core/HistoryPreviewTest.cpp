#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "core/Engine.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse {
namespace {

constexpr float kView[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

es_raw_sample raw(float x, float y, double t) {
    es_raw_sample s{};
    s.sx = x;
    s.sy = y;
    s.t_ms = t;
    s.pressure = 0.8f;
    s.touch_major = -1.0f;
    return s;
}

void stroke(Engine& e, int i) {
    const float x0 = 10.0f + static_cast<float>((i * 37) % 400);
    const float y0 = 10.0f + static_cast<float>((i * 53) % 300);
    const std::uint32_t color = 0xFF000000u | static_cast<std::uint32_t>((i * 7919) & 0xFFFFFF);
    const es_raw_sample s0 = raw(x0, y0, 0.0);
    ASSERT_EQ(e.beginStroke(i % 3 == 0 ? ES_BRUSH_MARKER : ES_BRUSH_PEN, 5.0f, color, 1.0f,
                            static_cast<std::uint64_t>(i + 1), kView, &s0), ES_OK);
    std::vector<es_raw_sample> pts;
    for (int k = 1; k <= 6; ++k) {
        pts.push_back(raw(x0 + 12.0f * k, y0 + static_cast<float>((k * i) % 17), k * 10.0));
    }
    ASSERT_EQ(e.addStrokeSamples(pts.data(), static_cast<int>(pts.size())), ES_OK);
    ASSERT_EQ(e.endStroke(), ES_OK);
}

double ms(std::chrono::steady_clock::time_point a) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
}

TEST(HistoryPreviewTest, IncrementalMatchesReferenceAndIsFaster) {
    es_config cfg{};
    cfg.budget_bytes = 32u * 1024u * 1024u;
    cfg.canvas_w = 512;
    cfg.canvas_h = 384;
    cfg.dp_per_px = 1.5f;

    test::TempDir dir;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);
    for (int i = 0; i < 300; ++i) {
        stroke(e, i);
        if (HasFatalFailure()) return;
        if (i == 150) {
            ASSERT_GT(e.addLayer(1), 0);
        }
    }
    const int total = e.historyCount();
    ASSERT_GE(total, 300);

    // 40 étapes croissantes puis 10 en arrière.
    std::vector<int> seq;
    for (int i = 1; i <= 40; ++i) seq.push_back(i * total / 40);
    const std::size_t ascending = seq.size();
    for (int i = 0; i < 10; ++i) seq.push_back(seq[39 - 4 * i - 1]);   // retours sur des étapes déjà vues
    // Retours « froids » : 20 étapes en arrière jamais vues, en glissant de la fin vers le début
    // (pas de 7, décalés pour ne tomber ni sur une étape de la séquence ni sur un multiple de K).
    std::vector<int> back;
    for (int i = 0; i < 20; ++i) back.push_back(total - 7 * (i + 1) - 3);

    const int side = 192;
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(side) * side * 4u);
    int w = 0, h = 0;

    // Référence : ancienne implémentation (rejeu complet à chaque appel).
    std::vector<std::vector<std::uint8_t>> refs;
    auto t0 = std::chrono::steady_clock::now();
    double refAscMs = 0.0;
    for (std::size_t i = 0; i < seq.size(); ++i) {
        if (i == ascending) refAscMs = ms(t0);
        ASSERT_EQ(e.historyPreviewReference(seq[i], side, buf.data(), &w, &h), ES_OK);
        refs.push_back(buf);
    }
    const double refSeqMs = ms(t0);
    std::vector<std::vector<std::uint8_t>> refBack;
    t0 = std::chrono::steady_clock::now();
    for (int s : back) {
        ASSERT_EQ(e.historyPreviewReference(s, side, buf.data(), &w, &h), ES_OK);
        refBack.push_back(buf);
    }
    const double refBackMs = ms(t0);

    // Nouvelle implémentation.
    t0 = std::chrono::steady_clock::now();
    double newAscMs = 0.0;
    for (std::size_t i = 0; i < seq.size(); ++i) {
        if (i == ascending) newAscMs = ms(t0);
        ASSERT_EQ(e.historyPreview(seq[i], side, buf.data(), &w, &h), ES_OK);
        EXPECT_EQ(buf, refs[i]) << "étape " << seq[i];
    }
    const double newSeqMs = ms(t0);
    t0 = std::chrono::steady_clock::now();
    for (std::size_t i = 0; i < back.size(); ++i) {
        ASSERT_EQ(e.historyPreview(back[i], side, buf.data(), &w, &h), ES_OK);
        EXPECT_EQ(buf, refBack[i]) << "étape " << back[i];
    }
    const double newBackMs = ms(t0);

    std::printf("[HistoryPreview] %d étapes. Référence : 40 croissants %.0f ms, +10 déjà vus %.0f ms, "
                "20 retours inédits %.0f ms. Nouveau : %.0f ms, +%.0f ms, %.0f ms.\n",
                total, refAscMs, refSeqMs - refAscMs, refBackMs, newAscMs, newSeqMs - newAscMs, newBackMs);
    EXPECT_LT(newSeqMs * 5.0, refSeqMs);
    EXPECT_LT(newBackMs * 5.0, refBackMs);
    const HistoryPreviewStats ps = e.historyPreviewStats();
    std::printf("[HistoryPreview] retours inédits x%.1f ; K=%d, %zu instantanés (%.2f Mo), vignettes %.2f Mo, "
                "pic instantanés+vignettes %.2f Mo, magasin de tuiles du moteur temporaire %.2f Mo.\n",
                refBackMs / newBackMs, ps.stride, ps.snapshotCount, ps.snapshotBytes / 1048576.0,
                ps.thumbBytes / 1048576.0, ps.peakBytes / 1048576.0, ps.enginePoolBytes / 1048576.0);
    EXPECT_LE(ps.peakBytes, 24u * 1024u * 1024u);

    // Un nouveau trait invalide le cache : l'aperçu de la dernière étape reflète le trait ajouté.
    stroke(e, 999);
    ASSERT_EQ(e.historyPreview(total + 1, side, buf.data(), &w, &h), ES_OK);
    std::vector<std::uint8_t> ref2(buf.size());
    ASSERT_EQ(e.historyPreviewReference(total + 1, side, ref2.data(), &w, &h), ES_OK);
    EXPECT_EQ(buf, ref2);
    e.historyPreviewEnd();
    ASSERT_EQ(e.historyPreview(total, side, buf.data(), &w, &h), ES_OK);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

// Undo/redo, calques ajoutés/activés/supprimés dans le journal : les points de reprise doivent restaurer
// aussi les piles d'annulation et les calques. Parcours en avant, en arrière et en sauts.
TEST(HistoryPreviewTest, SnapshotsRestoreUndoAndLayers) {
    es_config cfg{};
    cfg.budget_bytes = 32u * 1024u * 1024u;
    cfg.canvas_w = 512;
    cfg.canvas_h = 384;
    cfg.dp_per_px = 1.5f;

    test::TempDir dir;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);
    int second = 0;
    for (int i = 0; i < 70; ++i) {
        stroke(e, i);
        if (HasFatalFailure()) return;
        if (i == 10) {
            second = e.addLayer(1);
            ASSERT_GT(second, 0);
            ASSERT_EQ(e.setActiveLayer(second), ES_OK);
        }
        if (i % 9 == 8) {
            ASSERT_GE(e.undo(), 0);
            if (i % 2 == 0) ASSERT_GE(e.redo(), 0);
        }
        if (i == 40) {
            ASSERT_EQ(e.setActiveLayer(1), ES_OK);
            ASSERT_EQ(e.removeLayer(second), ES_OK);
        }
    }
    const int total = e.historyCount();
    ASSERT_GE(total, 70);

    const int side = 160;
    std::vector<std::uint8_t> buf(static_cast<std::size_t>(side) * side * 4u);
    std::vector<std::uint8_t> ref(buf.size());
    int w = 0, h = 0;
    std::vector<int> order;
    for (int s = 1; s <= total; s += 3) order.push_back(s);          // avant
    for (int s = total - 2; s >= 1; s -= 5) order.push_back(s);      // arrière (inédits ou non)
    for (int s = 1; s <= total; s += 11) order.push_back(s);         // sauts avant depuis un instantané
    order.push_back(0);
    order.push_back(total);
    for (const int s : order) {
        ASSERT_EQ(e.historyPreview(s, side, buf.data(), &w, &h), ES_OK);
        ASSERT_EQ(e.historyPreviewReference(s, side, ref.data(), &w, &h), ES_OK);
        EXPECT_EQ(buf, ref) << "étape " << s;
    }
    e.historyPreviewEnd();
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

} // namespace
} // namespace esquisse
