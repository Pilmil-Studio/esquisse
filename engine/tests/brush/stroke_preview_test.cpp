// StrokeBuilder::preview : mêmes tampons, au bit près, que add() sur une copie complète du constructeur,
// et même image sur le rendu CPU.
#include <gtest/gtest.h>

#include "brush/BrushParams.hpp"
#include "brush/StrokeBuilder.hpp"
#include "render_cpu/CpuRenderBackend.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <random>
#include <string>
#include <vector>

namespace esquisse {
namespace {

bool sameDabs(const std::vector<Dab>& a, const std::vector<Dab>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    return a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(Dab)) == 0;
}

// Trait déterministe : vitesses variables, arrêts (points confondus), pression, inclinaison et azimut variables.
std::vector<BrushSample> makeStroke(std::uint32_t seed, int count, bool withTilt) {
    std::mt19937 rng(seed);
    std::uniform_real_distribution<float> uni(0.0f, 1.0f);
    std::vector<BrushSample> out;
    float x = 100.0f;
    float y = 100.0f;
    float heading = 0.3f;
    float t = 0.0f;
    for (int i = 0; i < count; ++i) {
        const bool still = (i % 17 == 9);
        const float speed = still ? 0.0f : (i < 6 ? 1.0f + 8.0f * uni(rng) : 0.5f + 14.0f * uni(rng));
        heading += (uni(rng) - 0.5f) * 0.9f;
        x += std::cos(heading) * speed;
        y += std::sin(heading) * speed;
        t += 4.0f + 12.0f * uni(rng);
        out.push_back(BrushSample{x, y, t, 0.2f + 0.8f * uni(rng),
                                  withTilt ? 1.2f * uni(rng) : 0.0f,
                                  withTilt ? 6.0f * uni(rng) - 3.0f : 0.0f});
    }
    return out;
}

std::vector<BrushParams> allParams() {
    std::vector<BrushParams> v;
    v.push_back(presetParams(BrushPreset::Pencil));
    v.push_back(presetParams(BrushPreset::Pen));        // effilement de fin
    v.push_back(presetParams(BrushPreset::Watercolor));
    BrushParams soft = presetParams(BrushPreset::Soft);
    soft.tiltResponse = 0.8f;                           // pinceau doux avec inclinaison
    v.push_back(soft);
    BrushParams legacy = presetParams(BrushPreset::Brush);
    legacy.startStyle = EdgeStyle::Legacy;
    legacy.endStyle = EdgeStyle::Legacy;
    v.push_back(legacy);
    BrushParams jitter = presetParams(BrushPreset::Marker);
    jitter.startStyle = EdgeStyle::Tapered;
    jitter.endStyle = EdgeStyle::Soft;
    jitter.scatter = 0.4f;                              // consomme le Rng
    jitter.angleJitter = 0.5f;
    v.push_back(jitter);
    return v;
}

// À chaque étape : aperçu (sans extra, 1, 2 avec départ en attente, 4 prédits) == copie complète + add.
void expectPreviewMatches(const StrokeBuilder& builder, const std::vector<BrushSample>& pool, std::size_t from,
                          const char* label, std::size_t step) {
    const int counts[] = {0, 1, 2, 4};
    std::vector<Dab> pc;
    std::vector<Dab> pp;
    for (int n : counts) {
        if (from + static_cast<std::size_t>(n) > pool.size()) {
            continue;
        }
        StrokeBuilder copy = builder;
        std::vector<Dab> cc;
        std::vector<Dab> cp;
        copy.add(n > 0 ? pool.data() + from : nullptr, n, cc, cp);
        builder.preview(n > 0 ? pool.data() + from : nullptr, n, pc, pp);
        EXPECT_TRUE(sameDabs(cc, pc)) << label << " step " << step << " n " << n << " committed";
        EXPECT_TRUE(sameDabs(cp, pp)) << label << " step " << step << " n " << n << " provisional";
    }
}

TEST(StrokePreview, MatchesFullCopyBitForBit) {
    const std::vector<BrushParams> all = allParams();
    for (std::size_t b = 0; b < all.size(); ++b) {
        const std::vector<BrushSample> stroke = makeStroke(1234u + static_cast<std::uint32_t>(b), 80, b % 2 == 1 || b == 3);
        StrokeBuilder builder;
        builder.begin(all[b], 99u + b);
        const std::string label = "brosse " + std::to_string(b);
        std::vector<Dab> c;
        std::vector<Dab> p;
        // Étape 0 : constructeur vide, départ en attente (extra seul).
        expectPreviewMatches(builder, stroke, 0, label.c_str(), 0);
        std::size_t i = 0;
        std::size_t step = 0;
        while (i < 70) {
            const std::size_t batch = 1 + (step % 3);
            builder.add(stroke.data() + i, static_cast<int>(batch), c, p);
            i += batch;
            ++step;
            expectPreviewMatches(builder, stroke, i, label.c_str(), step);
        }
        // L'aperçu ne doit avoir rien modifié : la fin du trait est celle du trait construit sans aperçu.
        std::vector<Dab> all1;
        builder.finish(all1);
        StrokeBuilder ref;
        ref.begin(all[b], 99u + b);
        ref.add(stroke.data(), static_cast<int>(i), c, p);
        std::vector<Dab> all2;
        ref.finish(all2);
        EXPECT_TRUE(sameDabs(all1, all2)) << label;
    }
}

TEST(StrokePreview, OutputBuffersKeepCapacity) {
    const std::vector<BrushSample> stroke = makeStroke(7u, 400, false);
    StrokeBuilder builder;
    builder.begin(presetParams(BrushPreset::Pen), 5u);
    std::vector<Dab> c;
    std::vector<Dab> p;
    std::vector<Dab> pc;
    std::vector<Dab> pp;
    builder.add(stroke.data(), 300, c, p);
    builder.preview(stroke.data() + 300, 2, pc, pp);
    const std::size_t capC = pc.capacity();
    const std::size_t capP = pp.capacity();
    for (int k = 0; k < 50; ++k) {
        builder.preview(stroke.data() + 300, 2, pc, pp);
    }
    EXPECT_EQ(capC, pc.capacity());
    EXPECT_EQ(capP, pp.capacity());
}

// Même image sur le rendu CPU : tampons validés + queue d'aperçu, contre la queue d'une copie complète.
TEST(StrokePreview, CpuRenderIdenticalToFullCopyTail) {
    const std::vector<BrushSample> stroke = makeStroke(42u, 60, true);
    BrushParams params = presetParams(BrushPreset::Soft);
    params.tiltResponse = 0.6f;
    StrokeBuilder builder;
    builder.begin(params, 3u);

    CpuRenderBackend a;
    CpuRenderBackend b;
    constexpr int kSide = 512;
    ASSERT_TRUE(a.init(kSide, kSide));
    ASSERT_TRUE(b.init(kSide, kSide));
    StrokeStyle style{};
    style.rgba = 0xFF204060u;
    style.opacity = 0.8f;
    style.hardness = params.hardness;
    a.beginStroke(style);
    b.beginStroke(style);
    const float identity[9] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};

    std::vector<Dab> c;
    std::vector<Dab> p;
    std::vector<Dab> pc;
    std::vector<Dab> pp;
    for (std::size_t i = 0; i + 3 < stroke.size(); ++i) {
        builder.add(stroke.data() + i, 1, c, p);
        if (!c.empty()) {
            a.stampWet(c.data(), static_cast<int>(c.size()));
            b.stampWet(c.data(), static_cast<int>(c.size()));
        }
        // Queue : p + prédits (2 points), côté A par copie complète, côté B par aperçu.
        StrokeBuilder copy = builder;
        std::vector<Dab> cc;
        std::vector<Dab> cp;
        copy.add(stroke.data() + i + 1, 2, cc, cp);
        std::vector<Dab> tailA = p;
        tailA.insert(tailA.end(), cc.begin(), cc.end());
        tailA.insert(tailA.end(), cp.begin(), cp.end());
        builder.preview(stroke.data() + i + 1, 2, pc, pp);
        std::vector<Dab> tailB = p;
        tailB.insert(tailB.end(), pc.begin(), pc.end());
        tailB.insert(tailB.end(), pp.begin(), pp.end());
        const CanvasRect full{0, 0, kSide, kSide};
        a.present(identity, full, tailA.empty() ? nullptr : tailA.data(), static_cast<int>(tailA.size()));
        b.present(identity, full, tailB.empty() ? nullptr : tailB.data(), static_cast<int>(tailB.size()));
        ASSERT_EQ(a.screen(), b.screen()) << "image " << i;
    }
}

} // namespace
} // namespace esquisse
