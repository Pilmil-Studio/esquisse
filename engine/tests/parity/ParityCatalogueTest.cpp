// Contrôles du catalogue lui-même, sans GPU : ils tournent partout où les tests moteur tournent.
#include <gtest/gtest.h>

#include <algorithm>
#include <map>
#include <set>

#include "ParityCatalogue.hpp"

namespace esquisse::parity {
namespace {

constexpr Rendu kRendus[] = {Rendu::Gles, Rendu::Metal};

const char* nom(Rendu r) { return r == Rendu::Gles ? "GLES" : "Metal"; }

Capture pixels(std::vector<std::uint8_t> rgba, Seuil seuil = {}) {
    return Capture{"capture", 2, 1, std::move(rgba), seuil};
}

TEST(ParityCompare, OneByteOffIsReportedWithItsPixel) {
    const Difference d =
        compare("scene", pixels({1, 2, 3, 4, 5, 6, 7, 8}), pixels({1, 2, 3, 4, 5, 6, 9, 8}), Rendu::Gles);
    EXPECT_FALSE(d.ok);
    EXPECT_EQ(d.maxDiff, 2);
    EXPECT_EQ(d.pixelsOver, 1);
    EXPECT_NE(d.report.find("(1, 0)"), std::string::npos) << d.report;
}

TEST(ParityCompare, ToleranceAppliesPerChannelOnlyWithAReason) {
    const std::vector<std::uint8_t> ref(8, 10), got(8, 11);
    EXPECT_TRUE(compare("s", pixels(ref, {1, "arrondi"}), pixels(got), Rendu::Gles).ok);
    EXPECT_FALSE(compare("s", pixels(ref, {1, ""}), pixels(got), Rendu::Gles).ok);
}

TEST(ParityCompare, KnownDivergenceIsBoundedInHeightAndExtentOnItsRendererOnly) {
    // Metal seul, un pixel au plus, écart 5 au plus.
    const Seuil known{1, "arrondi", "cause écrite", {}, {5, 1}};
    const std::vector<std::uint8_t> ref(8, 10), one{14, 14, 14, 14, 10, 10, 10, 10};
    const Difference under = compare("s", pixels(ref, known), pixels(one), Rendu::Metal);
    EXPECT_TRUE(under.ok) << under.report;
    EXPECT_NE(under.report.find("DIVERGENCE CONNUE"), std::string::npos) << under.report;
    EXPECT_NE(under.report.find("cause écrite"), std::string::npos) << under.report;
    EXPECT_FALSE(compare("s", pixels(ref, known), pixels(one), Rendu::Gles).ok) << "exception réservée à Metal";
    EXPECT_FALSE(compare("s", pixels(ref, known), pixels(std::vector<std::uint8_t>(8, 14)), Rendu::Metal).ok)
        << "deux pixels pour un seul admis";
    const std::vector<std::uint8_t> high{16, 10, 10, 10, 10, 10, 10, 10};
    EXPECT_FALSE(compare("s", pixels(ref, known), pixels(high), Rendu::Metal).ok) << "écart au-delà du plafond";
}

TEST(ParityCompare, SizeMismatchFails) {
    EXPECT_FALSE(compare("s", pixels({0, 0, 0, 0}), pixels({}), Rendu::Gles).ok);
}

TEST(ParityCatalogue, EverySceneProvesItsEffectsAndReplaysIdenticallyOnCpu) {
    std::set<std::string> names;
    for (const Scene& scene : catalogue()) {
        SCOPED_TRACE(scene.name);
        EXPECT_TRUE(names.insert(scene.name).second) << "nom en double";
        CpuTarget first, second;
        const parity::Run a = playScene(scene, first);
        const parity::Run b = playScene(scene, second);
        EXPECT_TRUE(a.errors.empty()) << a.errors.front();
        ASSERT_EQ(a.captures.size(), b.captures.size());
        std::map<std::string, const Capture*> byLabel;
        for (std::size_t i = 0; i < a.captures.size(); ++i) {
            EXPECT_TRUE(byLabel.emplace(a.captures[i].label, &a.captures[i]).second)
                << "capture en double : " << a.captures[i].label;
            Capture strict = a.captures[i];
            strict.seuil = {};
            const Difference d = compare(scene.name, strict, b.captures[i], Rendu::Gles);
            EXPECT_TRUE(d.ok) << d.report;
        }
        for (const auto& exception : scene.exceptions) {
            EXPECT_EQ(byLabel.count(exception.first), 1u) << "seuil sans capture : " << exception.first;
        }

        // Un rendu qui ne ferait pas l'effet (il montrerait « avant » à la place de « après ») doit être rejeté.
        for (const Rendu rendu : kRendus) {
            int proofs = 0;
            for (const auto& [after, before] : scene.effets) {
                ASSERT_EQ(byLabel.count(after), 1u) << after;
                ASSERT_EQ(byLabel.count(before), 1u) << before;
                const Capture& expected = *byLabel[after];
                const Borne borne = rendu == Rendu::Gles ? expected.seuil.gles : expected.seuil.metal;
                if (borne.pixels > 0) continue;   // divergence connue sur ce rendu : une autre paire doit prouver
                ++proofs;
                const Difference d = compare(scene.name, expected, *byLabel[before], rendu);
                EXPECT_FALSE(d.ok) << nom(rendu) << " : « " << before << " » passe pour « " << after << " » : " << d.report;
            }
            EXPECT_GT(proofs, 0) << nom(rendu) << " : aucun effet prouvé";
        }

        // Une image uniforme ne passe par aucune exception.
        for (const Capture& capture : a.captures) {
            if (capture.seuil.connue == nullptr) continue;
            Capture grey = capture;
            std::fill(grey.rgba.begin(), grey.rgba.end(), std::uint8_t{127});
            for (const Rendu rendu : kRendus) {
                EXPECT_FALSE(compare(scene.name, capture, grey, rendu).ok) << nom(rendu) << " : " << capture.label;
            }
        }
    }
    for (const char* wanted : {"modes_de_fusion", "styles_de_trait", "dynamique_de_brosse", "selection", "ecretage",
                               "melange_humide", "clonage", "groupes", "masques", "reglages", "motif_raccordable"}) {
        EXPECT_EQ(names.count(wanted), 1u) << wanted;
    }
}

} // namespace
} // namespace esquisse::parity
