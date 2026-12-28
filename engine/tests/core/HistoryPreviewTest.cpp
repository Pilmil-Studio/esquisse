#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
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

TEST(HistoryPreviewTest, WetPickupIsLocalAndWritesTheEffectiveStrengthToTheJournal) {
    test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 512;
    cfg.canvas_h = 384;
    cfg.budget_bytes = 24u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    const auto deposit = [&](float x, double time) {
        const auto start = raw(x, 100.f, time);
        const auto end = raw(x + 24.f, 100.f, time + 30.0);
        ASSERT_EQ(e.beginStroke(ES_BRUSH_PEN, 7.f, 0xFFFF3322u, 1.f, 1u, kView, &start, nullptr, 0.6f), ES_OK);
        ASSERT_EQ(e.addStrokeSamples(&end, 1), ES_OK);
        ASSERT_EQ(e.endStroke(), ES_OK);
    };
    deposit(30.f, 500.0);
    deposit(34.f, 800.0);
    deposit(320.f, 900.0);
    deposit(36.f, 4000.0);
    ASSERT_EQ(e.closeDocument(), ES_OK);

    const auto journal = JournalReader::readFrom(dir.file("journal.bin"), 0);
    ASSERT_EQ(journal.status, DocStatus::Ok);
    std::vector<float> strengths;
    for (const auto& record : journal.records) {
        if (record.type != RecordType::STROKE_BEGIN) continue;
        StrokeBeginPayload stroke{};
        ASSERT_TRUE(decodeStrokeBegin(record.payload, stroke));
        strengths.push_back(stroke.params.mixRatio);
    }
    ASSERT_EQ(strengths.size(), 4u);
    EXPECT_FLOAT_EQ(strengths[0], 0.f);
    EXPECT_GT(strengths[1], 0.5f);
    EXPECT_FLOAT_EQ(strengths[2], 0.f);
    // Plus de 3 s après : le facteur de séchage en session est nul, mais l'humidité des tuiles du rendu (persistante,
    // elle ne sèche que par les traits secs) est encore reprise.
    EXPECT_GT(strengths[3], 0.f);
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

TEST(HistoryPreviewTest, FindsRecentStrokeAtCanvasPositionAndRejectsEarlierRasterEdits) {
    test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 512;
    cfg.canvas_h = 384;
    cfg.budget_bytes = 24u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    stroke(e, 1);
    stroke(e, 2);
    EXPECT_EQ(e.historyStrokeAt(47.f, 63.f, 3.f), 1);
    EXPECT_EQ(e.historyStrokeAt(84.f, 116.f, 3.f), 2);
    EXPECT_EQ(e.historyStrokeAt(410.f, 300.f, 3.f), 0);
    ASSERT_EQ(e.historySelectiveUndo(2), ES_OK);
    // Le retrait sélectif n'empêche plus de cibler un trait plus ancien dans la même tuile :
    // le trait 2 a disparu et le trait 1 reste retrouvable.
    EXPECT_EQ(e.historyStrokeAt(84.f, 116.f, 3.f), 0);
    EXPECT_EQ(e.historyStrokeAt(47.f, 63.f, 3.f), 1);
    ASSERT_EQ(e.historySelectiveUndo(1), ES_OK);
    EXPECT_EQ(e.historyStrokeAt(47.f, 63.f, 3.f), 0);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(HistoryPreviewTest, FindsAStrokeAlongTheEdgeWithinTolerance) {
    test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 256;
    cfg.canvas_h = 256;
    cfg.budget_bytes = 24u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    const es_raw_sample s0 = raw(20.f, 1.f, 0.0);
    ASSERT_EQ(e.beginStroke(ES_BRUSH_PEN, 5.0f, 0xFF223344u, 1.0f, 7u, kView, &s0), ES_OK);
    std::vector<es_raw_sample> pts;
    for (int k = 1; k <= 6; ++k) pts.push_back(raw(20.f + 12.f * k, 1.f, k * 10.0));
    ASSERT_EQ(e.addStrokeSamples(pts.data(), static_cast<int>(pts.size())), ES_OK);
    ASSERT_EQ(e.endStroke(), ES_OK);

    EXPECT_EQ(e.historyStrokeAt(50.f, -2.f, 3.f), 1);
    EXPECT_EQ(e.historyStrokeAt(50.f, -30.f, 3.f), 0);
    EXPECT_EQ(e.historyStrokeAt(400.f, 50.f, 3.f), 0);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

TEST(HistoryPreviewTest, SelectiveUndoKeepsTheStrokeAfterAnUncountedCancelledGesture) {
    esquisse::test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 512;
    cfg.canvas_h = 512;
    cfg.budget_bytes = 24u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    stroke(e, 0);
    const auto cancelled = raw(120.f, 120.f, 0.0);
    ASSERT_EQ(e.beginStroke(ES_BRUSH_PEN, 5.f, 0xFFFF0000u, 1.f, 9u, kView, &cancelled), ES_OK);
    ASSERT_EQ(e.cancelStroke(), ES_OK);
    stroke(e, 2);
    ASSERT_EQ(e.historyCount(), 2);

    std::vector<std::uint8_t> expected(128u * 128u * 4u);
    std::vector<std::uint8_t> actual(expected.size());
    int w = 0, h = 0;
    ASSERT_EQ(e.historyPreview(1, 128, expected.data(), &w, &h), ES_OK);
    ASSERT_EQ(e.historySelectiveUndo(2), ES_OK);
    ASSERT_EQ(e.renderThumbnail(128, actual.data(), &w, &h), ES_OK);
    std::vector<std::uint8_t> reference(expected.size());
    ASSERT_EQ(e.historyPreviewReference(3, 128, reference.data(), &w, &h), ES_OK);
    EXPECT_EQ(reference, expected);
    ASSERT_EQ(e.undo(), 1);
    ASSERT_EQ(e.renderThumbnail(128, expected.data(), &w, &h), ES_OK);
    EXPECT_NE(actual, expected);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}

// Le moteur temporaire de la frise rejoue la duplication d'un calque masqué : il doit la nommer avec le même suffixe.
TEST(HistoryPreviewTest, ForkedCopyKeepsTheConfiguredCopySuffix) {
    esquisse::test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 512;
    cfg.canvas_h = 512;
    cfg.budget_bytes = 32u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.setCopySuffix("copy"), ES_OK);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    const int layer = e.addLayer(1);
    ASSERT_GT(layer, 0);
    ASSERT_EQ(e.setLayerName(layer, "Encrage"), ES_OK);
    stroke(e, 0);
    ASSERT_GE(e.maskAdd(layer, ES_MASK_REVEAL_ALL), 0);
    const int copy = e.duplicateLayer(layer);
    ASSERT_GT(copy, 0);

    const int forked = e.historyForkLayer(e.historyCount(), copy);
    ASSERT_GT(forked, 0);
    std::string name;
    for (int i = 0; i < e.layerCount(); ++i) {
        es_layer_info info{};
        ASSERT_EQ(e.getLayerInfo(i, &info), ES_OK);
        if (info.id == forked) name = info.name;
    }
    EXPECT_EQ(name, "Encrage (copy) (copy)");
}

TEST(HistoryPreviewTest, MarkersForkLayerSelectiveUndoAndTimelapseRange) {
    esquisse::test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 512;
    cfg.canvas_h = 512;
    cfg.budget_bytes = 32u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);

    // Étape 1 : trait 0 (gauche)
    stroke(e, 0);
    // Étape 2 : ajout calque
    const int l2 = e.addLayer(1);
    ASSERT_GT(l2, 0);
    // Étape 3 : trait 1 (sur l2)
    stroke(e, 1);
    // Étape 4 : remplissage sur l2
    ASSERT_EQ(e.fill(200.f, 200.f, 0xFF336699u, 0.1f, 0, false), ES_OK);
    // Étape 5 : trait 2 sur l2
    stroke(e, 2);

    const int markerCount = e.historyMarkers(nullptr, 0);
    ASSERT_GE(markerCount, 2);
    std::vector<es_history_marker> markers(static_cast<std::size_t>(markerCount));
    ASSERT_EQ(e.historyMarkers(markers.data(), markerCount), markerCount);
    EXPECT_EQ(markers[0].kind, ES_HISTORY_MARKER_LAYER_ADD);
    EXPECT_EQ(markers[0].step, 2);
    EXPECT_EQ(markers[1].kind, ES_HISTORY_MARKER_FILL);
    EXPECT_EQ(markers[1].step, 4);

    // Annulation sélective : interdite sur l'ajout de calque (étape 2), autorisée sur le trait 1 (étape 3).
    EXPECT_EQ(e.historyCanSelectiveUndo(2), 0);
    EXPECT_EQ(e.historyCanSelectiveUndo(3), 1);

    // Fork d'un calque seul depuis l'étape 3 (avant le remplissage de l'étape 4).
    const int forkedId = e.historyForkLayer(3, l2);
    ASSERT_GT(forkedId, 0);
    // Annuler le fork pour revenir à l'état à 5 étapes avant de tester selectiveUndo.
    ASSERT_EQ(e.undo(), 1);

    // Capturer l'image attendue si on retire l'étape 3.
    std::vector<std::uint8_t> beforeSelUndo(128u * 128u * 4u);
    int w = 0, h = 0;
    ASSERT_EQ(e.renderThumbnail(128, beforeSelUndo.data(), &w, &h), ES_OK);

    ASSERT_EQ(e.historySelectiveUndo(3), ES_OK);
    std::vector<std::uint8_t> afterSelUndo(beforeSelUndo.size());
    ASSERT_EQ(e.renderThumbnail(128, afterSelUndo.data(), &w, &h), ES_OK);
    EXPECT_NE(afterSelUndo, beforeSelUndo);

    // L'annulation sélective est elle-même annulable par Undo.
    ASSERT_EQ(e.undo(), 1);
    std::vector<std::uint8_t> afterUndo(beforeSelUndo.size());
    ASSERT_EQ(e.renderThumbnail(128, afterUndo.data(), &w, &h), ES_OK);
    EXPECT_EQ(afterUndo, beforeSelUndo);

    // Redo rétablit l'annulation sélective.
    ASSERT_EQ(e.redo(), 1);
    std::vector<std::uint8_t> afterRedo(beforeSelUndo.size());
    ASSERT_EQ(e.renderThumbnail(128, afterRedo.data(), &w, &h), ES_OK);
    EXPECT_EQ(afterRedo, afterSelUndo);

    // Timelapse borné sur [2..4].
    ASSERT_EQ(e.timelapseOpenRange(64, 1, 2, 4), ES_OK);
    std::vector<std::uint8_t> frame(64u * 64u * 4u);
    int frames = 0;
    while (true) {
        const int nrc = e.timelapseNext(frame.data(), &w, &h);
        ASSERT_GE(nrc, 0);
        if (nrc == 0) break;
        ++frames;
    }
    e.timelapseClose();
    EXPECT_EQ(frames, 2);

    // Rejeu complet après fermeture/réouverture.
    ASSERT_EQ(e.closeDocument(), ES_OK);
    Engine e2(cfg, &backend);
    ASSERT_EQ(e2.glInit(), ES_OK);
    ASSERT_EQ(e2.openDocument(dir.path().c_str()), ES_OK);
    std::vector<std::uint8_t> reopened(beforeSelUndo.size());
    ASSERT_EQ(e2.renderThumbnail(128, reopened.data(), &w, &h), ES_OK);
    EXPECT_EQ(reopened, afterSelUndo);
    ASSERT_EQ(e2.closeDocument(), ES_OK);
}


// Retour d'essai : « masquer dans le timelapse (par calque) ».
TEST(HistoryPreviewTest, TimelapseSkipsHiddenLayers) {
    esquisse::test::TempDir dir;
    es_config cfg{};
    cfg.canvas_w = 256;
    cfg.canvas_h = 256;
    cfg.budget_bytes = 32u * 1024u * 1024u;
    CpuRenderBackend backend;
    Engine e(cfg, &backend);
    ASSERT_EQ(e.glInit(), ES_OK);
    ASSERT_EQ(e.openDocument(dir.path().c_str()), ES_OK);
    const int l2 = e.addLayer(1);
    ASSERT_GT(l2, 0);
    ASSERT_EQ(e.setActiveLayer(l2), ES_OK);
    ASSERT_EQ(e.fill(100.f, 100.f, 0xFF102030u, 0.1f, 0, false), ES_OK);

    auto lastFrame = [&]() {
        std::vector<std::uint8_t> frame(64u * 64u * 4u), last;
        int w = 0, h = 0;
        EXPECT_EQ(e.timelapseOpen(64, 1), ES_OK);
        while (e.timelapseNext(frame.data(), &w, &h) == 1) last = frame;
        e.timelapseClose();
        return last;
    };
    const auto shown = lastFrame();
    const std::int32_t hidden[] = {l2};
    ASSERT_EQ(e.setTimelapseHiddenLayers(hidden, 1), ES_OK);
    const auto masked = lastFrame();
    ASSERT_FALSE(shown.empty());
    ASSERT_EQ(shown.size(), masked.size());
    // Centre de l'image : bleu sombre du remplissage visible, puis papier une fois le calque masqué.
    const std::size_t c = (32u * 64u + 32u) * 4u;
    EXPECT_LT(shown[c], 60);
    EXPECT_GT(masked[c], 150);
    ASSERT_EQ(e.setTimelapseHiddenLayers(nullptr, 0), ES_OK);
    EXPECT_EQ(lastFrame(), shown);
    ASSERT_EQ(e.closeDocument(), ES_OK);
}
} // namespace
} // namespace esquisse
