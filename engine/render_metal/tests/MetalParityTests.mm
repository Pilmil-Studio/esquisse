// Parité entre MetalRenderBackend et le rendu CPU de référence, qui fait foi pour les pixels.
// Cible de test EsquisseTests (iosApp/project.yml). Données fabriquées uniquement.
#import <XCTest/XCTest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <vector>

#include "../include/MetalRenderBackend.hpp"
#include "render_cpu/CpuRenderBackend.hpp"
#include "tiles/TileConstants.hpp"

using namespace esquisse;

namespace {

constexpr int kW = 320; // deux tuiles dans chaque sens, la seconde découpée au bord de la toile
constexpr int kH = 288;
constexpr int kTilesX = 2;
constexpr int kTilesY = 2;
constexpr int kTolerance = 2; // même tolérance que les tests GLES
constexpr float kIdentity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};

std::vector<std::uint8_t> patternTile(int seed) {
    std::vector<std::uint8_t> tile(kTileBytes);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            const int a = (x * 3 + y * 5 + seed * 71) & 255;
            std::uint8_t* p = tile.data() + static_cast<std::size_t>(y * 256 + x) * 4;
            p[0] = static_cast<std::uint8_t>(((x + seed * 40) & 255) * a / 255);
            p[1] = static_cast<std::uint8_t>(((y * 2 + seed * 90) & 255) * a / 255);
            p[2] = static_cast<std::uint8_t>(((x + y + seed * 10) & 255) * a / 255);
            p[3] = static_cast<std::uint8_t>(a);
        }
    }
    return tile;
}

std::vector<Dab> strokeDabs() {
    std::vector<Dab> dabs;
    for (int i = 0; i < 24; ++i) {
        Dab d;
        d.x = 40.0f + static_cast<float>(i) * 11.0f;
        d.y = 60.0f + static_cast<float>(i) * 9.0f;
        d.radius = 22.0f;
        d.flow = 0.6f;
        d.angle = static_cast<float>(i) * 0.2f;
        d.aspect = (i % 3 == 0) ? 0.5f : 1.0f;
        d.tipShape = static_cast<std::uint8_t>(i % 4);
        dabs.push_back(d);
    }
    return dabs;
}

int maxDifference(const std::uint8_t* a, const std::uint8_t* b, std::size_t n) {
    int worst = 0;
    for (std::size_t i = 0; i < n; ++i) {
        worst = std::max(worst, std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])));
    }
    return worst;
}

void fillActive(RenderBackend& r, int seed) {
    for (int ty = 0; ty < kTilesY; ++ty) {
        for (int tx = 0; tx < kTilesX; ++tx) {
            const auto tile = patternTile(seed + tx + ty * 3);
            r.uploadActiveTile(tx, ty, tile.data());
        }
    }
}

void composite(RenderBackend& r, RenderBackend::Composite which, int seed, float opacity, BlendMode mode) {
    const auto tile = patternTile(seed);
    for (int ty = 0; ty < kTilesY; ++ty) {
        for (int tx = 0; tx < kTilesX; ++tx) {
            r.compositeTile(which, tx, ty, tile.data(), opacity, mode, nullptr);
        }
    }
}

std::vector<std::uint8_t> readTile(RenderBackend& r, int tx, int ty) {
    std::vector<std::uint8_t> out(kTileBytes, 0);
    const ReadbackTicket ticket = r.requestReadback(tx, ty);
    r.flushReadbacks();
    // Le rendu CPU peut simuler une latence de relecture.
    for (int i = 0; i < 16 && !r.pollReadback(ticket, out.data()); ++i) {
    }
    return out;
}

} // namespace

@interface MetalParityTests : XCTestCase
@end

@implementation MetalParityTests {
    std::unique_ptr<MetalRenderBackend> _metal;
    std::unique_ptr<CpuRenderBackend> _cpu;
}

- (void)setUp {
    [super setUp];
    _metal = createMetalRenderBackend();
    _cpu = std::make_unique<CpuRenderBackend>();
    XCTAssertTrue(_metal != nullptr, @"pas de GPU Metal");
    if (_metal == nullptr) {
        return;
    }
    _metal->setReadbackRingSize(4);
    _metal->setGpuSnapshotCapacity(4);
    XCTAssertTrue(_metal->init(kW, kH));
    XCTAssertTrue(_cpu->init(kW, kH));
    _metal->setSurfaceSize(kW, kH);
    _cpu->setScreenSize(kW, kH);
    PresentOptions options;
    options.paperGrain = 0.0f;
    _metal->setPresentOptions(options);
    _cpu->setPresentOptions(options);
}

- (void)tearDown {
    _metal.reset();
    _cpu.reset();
    [super tearDown];
}

- (void)assertScreensMatch:(NSString*)label {
    [self assertScreensMatch:label dirty:CanvasRect{}];
}

- (void)assertScreensMatch:(NSString*)label dirty:(CanvasRect)dirty {
    _metal->present(kIdentity, dirty, nullptr, 0);
    _cpu->present(kIdentity, dirty, nullptr, 0);
    std::vector<std::uint8_t> screen(static_cast<std::size_t>(kW) * kH * 4);
    XCTAssertTrue(_metal->readSurface(screen.data()));
    XCTAssertLessThanOrEqual(maxDifference(screen.data(), _cpu->screen().data(), screen.size()), kTolerance, @"%@",
                             label);
}

- (void)assertActiveMatches:(NSString*)label {
    for (int ty = 0; ty < kTilesY; ++ty) {
        for (int tx = 0; tx < kTilesX; ++tx) {
            const auto gpu = readTile(*_metal, tx, ty);
            const auto cpu = readTile(*_cpu, tx, ty);
            XCTAssertLessThanOrEqual(maxDifference(gpu.data(), cpu.data(), kTileBytes), kTolerance,
                                     @"%@ tuile (%d, %d)", label, tx, ty);
        }
    }
}

- (void)testBlendModes {
    for (int mode = 0; mode <= 16; ++mode) {
        for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
            r->beginComposite(RenderBackend::Composite::Below);
            composite(*r, RenderBackend::Composite::Below, 1, 1.0f, BlendMode::Normal);
            composite(*r, RenderBackend::Composite::Below, 2, 0.8f, static_cast<BlendMode>(mode));
            r->endComposite(RenderBackend::Composite::Below);
        }
        [self assertScreensMatch:[NSString stringWithFormat:@"mode de fusion %d", mode]];
    }
}

- (void)testStrokeStyles {
    const auto dabs = strokeDabs();
    for (int variant = 0; variant < 4; ++variant) {
        StrokeStyle style;
        style.rgba = 0xFF2060C0u;
        style.opacity = 0.75f;
        style.erase = variant == 1;
        style.pigment = variant == 2;
        style.alphaLock = variant == 3;
        for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
            fillActive(*r, 3);
            r->beginStroke(style);
        }
        [self assertScreensMatch:[NSString stringWithFormat:@"avant le trait, variante %d", variant]];
        for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
            r->stampWet(dabs.data(), static_cast<int>(dabs.size()));
        }
        // Présent partiel : le reste de la surface vient de l'image précédente.
        [self assertScreensMatch:[NSString stringWithFormat:@"trait en cours, variante %d", variant]
                           dirty:CanvasRect{0, 0, 320, 288}];
        [self assertScreensMatch:[NSString stringWithFormat:@"présent partiel, variante %d", variant]
                           dirty:CanvasRect{100, 100, 200, 180}];
        _metal->commitWet(CanvasRect{0, 0, kW, kH});
        _cpu->commitWet(CanvasRect{0, 0, kW, kH});
        [self assertActiveMatches:[NSString stringWithFormat:@"fusion du trait, variante %d", variant]];
    }
}

- (void)testSelectionMasksStroke {
    std::vector<std::uint8_t> mask(kMaskTileBytes, 0);
    for (std::size_t i = 0; i < mask.size(); ++i) {
        mask[i] = static_cast<std::uint8_t>((i % 256) > 90 ? 255 : i % 256);
    }
    const auto dabs = strokeDabs();
    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        fillActive(*r, 4);
        r->setSelectionActive(true);
        r->setSelectionTile(0, 0, mask.data());
        r->beginStroke(StrokeStyle{});
        r->stampWet(dabs.data(), static_cast<int>(dabs.size()));
        r->commitWet(CanvasRect{0, 0, kW, kH});
    }
    [self assertActiveMatches:@"trait dans la sélection"];
}

// Le rendu CPU n'a pas de voile : contrôle direct sur le papier.
- (void)testSelectionVeil {
    std::vector<std::uint8_t> mask(kMaskTileBytes, 0);
    for (std::size_t i = 0; i < mask.size(); ++i) {
        mask[i] = (i % 256) < 128 ? 255 : 0;
    }
    std::vector<std::uint8_t> plain(static_cast<std::size_t>(kW) * kH * 4);
    std::vector<std::uint8_t> veiled(plain.size());
    _metal->present(kIdentity, CanvasRect{}, nullptr, 0);
    XCTAssertTrue(_metal->readSurface(plain.data()));
    _metal->setSelectionVeil(0.5f);
    _metal->setVeilTile(0, 0, mask.data());
    _metal->present(kIdentity, CanvasRect{}, nullptr, 0);
    XCTAssertTrue(_metal->readSurface(veiled.data()));
    const std::size_t inside = (static_cast<std::size_t>(10) * kW + 10) * 4;
    const std::size_t outside = (static_cast<std::size_t>(10) * kW + 200) * 4;
    XCTAssertEqual(veiled[inside], plain[inside]);
    XCTAssertEqualWithAccuracy(veiled[outside], plain[outside] / 2, 1);
}

- (void)testSmudge {
    const auto dabs = strokeDabs();
    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        fillActive(*r, 5);
        r->beginStroke(StrokeStyle{});
        r->stampDirect(dabs.data(), static_cast<int>(dabs.size()), DirectParams{});
    }
    [self assertActiveMatches:@"estompe"];
}

- (void)testFinalMode {
    const auto upper = patternTile(9);
    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        fillActive(*r, 6);
        r->beginComposite(RenderBackend::Composite::Below);
        composite(*r, RenderBackend::Composite::Below, 7, 1.0f, BlendMode::Normal);
        r->endComposite(RenderBackend::Composite::Below);
        r->setFinalMode(true);
        for (int ty = 0; ty < kTilesY; ++ty) {
            for (int tx = 0; tx < kTilesX; ++tx) {
                r->finalTileBegin(tx, ty);
                r->finalTileApply(upper.data(), 0.7f, BlendMode::Multiply, nullptr);
                r->finalTileApply(upper.data(), 0.4f, BlendMode::Screen, nullptr);
                r->finalTileEnd();
            }
        }
    }
    [self assertScreensMatch:@"mode final"];
}

- (void)testMaskedIsolatedGroup {
    XCTAssertTrue(_metal->supportsGroupedFinal());
    std::vector<std::uint8_t> active(kTileBytes, 255);
    std::vector<std::uint8_t> mask(kTilePixels);
    std::vector<std::uint8_t> expected(kTileBytes, 0);
    for (std::size_t i = 0; i < kTilePixels; ++i) {
        const bool revealed = (i % kTileWidth) < kTileWidth / 2;
        mask[i] = revealed ? 255 : 0;
        if (revealed) {
            std::fill_n(expected.data() + i * 4, 4, std::uint8_t{128});
        }
    }

    _metal->setFinalMode(true);
    _cpu->setFinalMode(true);
    _cpu->beginComposite(RenderBackend::Composite::Above);
    for (int ty = 0; ty < kTilesY; ++ty) {
        for (int tx = 0; tx < kTilesX; ++tx) {
            _metal->uploadActiveTile(tx, ty, active.data());
            XCTAssertTrue(_metal->finalTileBeginGrouped(tx, ty, true));
            XCTAssertTrue(_metal->finalGroupPush());
            _metal->finalApplyActive();
            _metal->finalGroupPop(0.5f, BlendMode::Normal, nullptr, mask.data());
            _metal->finalTileEnd();
            _cpu->compositeTile(RenderBackend::Composite::Above, tx, ty, expected.data(), 1.0f,
                                BlendMode::Normal, nullptr);
        }
    }
    _cpu->endComposite(RenderBackend::Composite::Above);
    [self assertScreensMatch:@"groupe isolé à 50 % avec masque"];
}

// Plus de demandes que d'emplacements : chaque ticket rend le contenu au moment de la demande.
- (void)testDeferredReadbacksKeepContent {
    fillActive(*_metal, 1);
    std::vector<std::vector<std::uint8_t>> expected;
    std::vector<ReadbackTicket> tickets;
    for (int i = 0; i < 3 * kTilesX * kTilesY; ++i) {
        expected.push_back(readTile(*_metal, i % kTilesX, (i / kTilesX) % kTilesY));
    }
    for (int i = 0; i < 3 * kTilesX * kTilesY; ++i) {
        tickets.push_back(_metal->requestReadback(i % kTilesX, (i / kTilesX) % kTilesY));
    }
    fillActive(*_metal, 8);
    _metal->flushReadbacks();
    std::vector<std::uint8_t> out(kTileBytes);
    for (std::size_t i = 0; i < tickets.size(); ++i) {
        XCTAssertTrue(_metal->pollReadback(tickets[i], out.data()));
        XCTAssertEqual(maxDifference(out.data(), expected[i].data(), kTileBytes), 0, @"ticket %zu", i);
    }
}

- (void)testGpuSnapshotSwap {
    XCTAssertEqual(_metal->gpuSnapshotCapacity(), 4);
    fillActive(*_metal, 1);
    const auto before = readTile(*_metal, 1, 1);
    _metal->gpuSnapshotTile(0, 1, 1);
    fillActive(*_metal, 2);
    const auto after = readTile(*_metal, 1, 1);
    _metal->gpuSwapTile(0, 1, 1);
    XCTAssertEqual(maxDifference(readTile(*_metal, 1, 1).data(), before.data(), kTileBytes), 0);
    std::vector<std::uint8_t> slot(kTileBytes);
    XCTAssertTrue(_metal->readGpuSnapshotNow(0, 1, 1, slot.data()));
    XCTAssertEqual(maxDifference(slot.data(), after.data(), kTileBytes), 0);
}

- (void)testReleaseMemoryKeepsDocument {
    fillActive(*_metal, 1);
    _metal->present(kIdentity, CanvasRect{}, nullptr, 0);
    const auto before = readTile(*_metal, 0, 0);
    _metal->releaseMemory();
    XCTAssertEqual(maxDifference(readTile(*_metal, 0, 0).data(), before.data(), kTileBytes), 0);
    fillActive(*_cpu, 1);
    [self assertScreensMatch:@"après releaseMemory"];
}

@end
