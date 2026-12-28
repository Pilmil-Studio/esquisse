// Contrôles du catalogue lui-même, sans GPU : ils tournent partout où les tests moteur tournent.
#include <gtest/gtest.h>

#include <algorithm>
#include <set>

#include "ParityCatalogue.hpp"

namespace esquisse::parity {
namespace {

Capture pixels(std::vector<std::uint8_t> rgba, Seuil seuil = {}) {
    return Capture{"capture", 2, 1, std::move(rgba), seuil};
}

TEST(ParityCompare, OneByteOffIsReportedWithItsPixel) {
    const Difference d = compare("scene", pixels({1, 2, 3, 4, 5, 6, 7, 8}), pixels({1, 2, 3, 4, 5, 6, 9, 8}));
    EXPECT_FALSE(d.ok);
    EXPECT_EQ(d.maxDiff, 2);
    EXPECT_EQ(d.pixelsOver, 1);
    EXPECT_NE(d.report.find("(1, 0)"), std::string::npos) << d.report;
}

TEST(ParityCompare, ToleranceAppliesPerChannelOnlyWithAReason) {
    const std::vector<std::uint8_t> ref(8, 10), got(8, 11);
    EXPECT_TRUE(compare("s", pixels(ref, {1, "arrondi"}), pixels(got)).ok);
    EXPECT_FALSE(compare("s", pixels(ref, {1, ""}), pixels(got)).ok);
}

TEST(ParityCompare, KnownDivergenceIsAnnouncedAndCapped) {
    const Seuil known{1, "arrondi", "cause écrite", 5};
    const std::vector<std::uint8_t> ref(8, 10);
    const Difference under = compare("s", pixels(ref, known), pixels(std::vector<std::uint8_t>(8, 14)));
    EXPECT_TRUE(under.ok);
    EXPECT_NE(under.report.find("DIVERGENCE CONNUE"), std::string::npos) << under.report;
    EXPECT_NE(under.report.find("cause écrite"), std::string::npos) << under.report;
    EXPECT_FALSE(compare("s", pixels(ref, known), pixels(std::vector<std::uint8_t>(8, 16))).ok);
}

TEST(ParityCompare, SizeMismatchFails) {
    EXPECT_FALSE(compare("s", pixels({0, 0, 0, 0}), pixels({})).ok);
}

TEST(ParityCatalogue, ScenesAreNamedOnceAndReplayIdenticallyOnCpu) {
    std::set<std::string> names;
    for (const Scene& scene : catalogue()) {
        SCOPED_TRACE(scene.name);
        EXPECT_TRUE(names.insert(scene.name).second) << "nom en double";
        CpuTarget first, second;
        const parity::Run a = playScene(scene, first);
        const parity::Run b = playScene(scene, second);
        EXPECT_TRUE(a.errors.empty()) << a.errors.front();
        ASSERT_FALSE(a.captures.empty());
        ASSERT_EQ(a.captures.size(), b.captures.size());
        for (const auto& exception : scene.exceptions) {
            EXPECT_TRUE(std::any_of(a.captures.begin(), a.captures.end(),
                                    [&](const Capture& c) { return c.label == exception.first; }))
                << "seuil sans capture : " << exception.first;
        }
        bool drawn = false;
        for (std::size_t i = 0; i < a.captures.size(); ++i) {
            Capture strict = a.captures[i];
            strict.seuil = {};
            const Difference d = compare(scene.name, strict, b.captures[i]);
            EXPECT_TRUE(d.ok) << d.report;
            for (const std::uint8_t v : strict.rgba) {
                if (v != strict.rgba.front()) {
                    drawn = true;
                    break;
                }
            }
        }
        EXPECT_TRUE(drawn) << "aucune capture ne contient de dessin";
    }
    for (const char* wanted : {"modes_de_fusion", "styles_de_trait", "dynamique_de_brosse", "selection", "ecretage",
                               "melange_humide", "clonage", "groupes", "masques", "reglages"}) {
        EXPECT_EQ(names.count(wanted), 1u) << wanted;
    }
}

} // namespace
} // namespace esquisse::parity
