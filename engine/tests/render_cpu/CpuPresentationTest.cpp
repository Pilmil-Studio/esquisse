// Présentation seule : négatif et mosaïque du motif raccordable. Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <vector>

#include "render_cpu/CpuRenderBackend.hpp"
#include "tiles/TileConstants.hpp"

namespace esquisse {
namespace {

constexpr int kW = 64, kH = 48, kSW = 256, kSH = 192, kOX = 96, kOY = 72;
constexpr float kView[9] = {1.f, 0.f, kOX, 0.f, 1.f, kOY, 0.f, 0.f, 1.f};
using Pixel = std::array<int, 3>;
constexpr Pixel kPaper{240, 232, 224};
constexpr Pixel kWorkspace{30, 34, 40};

struct Scene {
    CpuRenderBackend cpu;
    PresentOptions options{};
    Scene() {
        EXPECT_TRUE(cpu.init(kW, kH));
        cpu.setScreenSize(kSW, kSH);
        options.paperColor = 0xFFF0E8E0u;
        options.paperGrain = 0.0f;
        options.workspaceColor = 0xFF1E2228u;
        cpu.setPresentOptions(options);
        std::vector<std::uint8_t> tile(kTileBytes, 0);
        for (int y = 7; y < 17; ++y) {
            for (int x = 5; x < 15; ++x) {
                const std::size_t i = (static_cast<std::size_t>(y) * kTileWidth + static_cast<std::size_t>(x)) * 4u;
                tile[i] = 200;
                tile[i + 3] = 255;
            }
        }
        cpu.uploadActiveTile(0, 0, tile.data());
    }
    void setNegative(bool on) {
        options.negative = on;
        cpu.setPresentOptions(options);
    }
    void present(const CanvasRect& dirty = {}, const std::vector<Dab>& screenOnly = {}) {
        cpu.present(kView, dirty, screenOnly.empty() ? nullptr : screenOnly.data(),
                    static_cast<int>(screenOnly.size()));
    }
    // Pixel d'écran situé au point de toile (x, y), la feuille d'origine étant en (kOX, kOY).
    Pixel at(int x, int y) const {
        const std::size_t i = (static_cast<std::size_t>(y + kOY) * kSW + static_cast<std::size_t>(x + kOX)) * 4u;
        return {cpu.screen()[i], cpu.screen()[i + 1], cpu.screen()[i + 2]};
    }
};

Pixel inverted(const Pixel& p) { return {255 - p[0], 255 - p[1], 255 - p[2]}; }

TEST(CpuPresentationTest, NegativeInvertsTheSheetOnly) {
    Scene s;
    s.present();
    const Pixel ink = s.at(10, 12);
    EXPECT_EQ(ink, (Pixel{200, 0, 0}));
    const std::vector<std::uint8_t> document = s.cpu.active();

    s.setNegative(true);
    s.present();
    EXPECT_EQ(s.at(10, 12), inverted(ink));
    EXPECT_EQ(s.at(30, 30), inverted(kPaper));
    EXPECT_EQ(s.at(-10, -10), kWorkspace);
    EXPECT_EQ(s.cpu.active(), document);
}

TEST(CpuPresentationTest, MosaicRepeatsTheSheetOnTheWrappedAxesOnly) {
    for (int mode = 0; mode <= 3; ++mode) {
        SCOPED_TRACE(mode);
        const bool x = mode == 1 || mode == 2;
        const bool y = mode == 1 || mode == 3;
        Scene s;
        s.cpu.setTileableMode(mode);
        s.present();
        const Pixel ink{200, 0, 0};
        EXPECT_EQ(s.at(10, 12), ink);
        EXPECT_EQ(s.at(10 - kW, 12), x ? ink : kWorkspace);
        EXPECT_EQ(s.at(10 + kW, 12), x ? ink : kWorkspace);
        EXPECT_EQ(s.at(10, 12 - kH), y ? ink : kWorkspace);
        EXPECT_EQ(s.at(10, 12 + kH), y ? ink : kWorkspace);
        EXPECT_EQ(s.at(10 + kW, 12 + kH), x && y ? ink : kWorkspace);
        // 3 × 3 et pas davantage.
        EXPECT_EQ(s.at(2 * kW + 10, 12), kWorkspace);
    }
}

TEST(CpuPresentationTest, ScreenOnlyDabsRepeatInEveryCopyWithAndWithoutNegative) {
    for (const bool negative : {false, true}) {
        SCOPED_TRACE(negative);
        Scene s;
        s.setNegative(negative);
        s.cpu.setTileableMode(1);
        StrokeStyle style;
        style.rgba = 0xFF103050u;
        s.cpu.beginStroke(style);
        // À cheval sur le bord gauche : réapparaît à droite.
        s.present({}, {Dab{1.0f, 30.0f, 6.0f, 1.0f, 0.0f, 1.0f, 0, {}}});
        const Pixel painted = negative ? inverted({16, 48, 80}) : Pixel{16, 48, 80};
        for (int ky = -1; ky <= 1; ++ky) {
            for (int kx = -1; kx <= 1; ++kx) {
                EXPECT_EQ(s.at(1 + kx * kW, 30 + ky * kH), painted) << kx << "," << ky;
                EXPECT_EQ(s.at(kW - 2 + kx * kW, 30 + ky * kH), painted) << kx << "," << ky;
            }
        }
    }
}

TEST(CpuPresentationTest, PartialRedrawMatchesFullRedrawInEveryCopy) {
    Scene partial, full;
    StrokeStyle style;
    style.rgba = 0xFF00AA00u;
    const Dab dab{40.0f, 20.0f, 5.0f, 1.0f, 0.0f, 1.0f, 0, {}};
    for (Scene* s : {&partial, &full}) {
        s->cpu.setTileableMode(1);
        s->setNegative(true);
        s->present();
        s->cpu.beginStroke(style);
        s->cpu.stampWet(&dab, 1);
    }
    partial.present(CanvasRect{34, 14, 47, 27});
    full.present();
    EXPECT_EQ(partial.cpu.screen(), full.cpu.screen());
}

}  // namespace
}  // namespace esquisse
