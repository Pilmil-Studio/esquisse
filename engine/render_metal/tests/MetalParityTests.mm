// Parité entre MetalRenderBackend et le rendu CPU de référence, qui fait foi pour les pixels.
// Cible de test EsquisseTests (iosApp/project.yml). Données fabriquées uniquement.
#import <XCTest/XCTest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <memory>
#include <vector>

#include "../include/MetalRenderBackend.hpp"
#include "brush/StrokeBuilder.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"
#include "render_cpu/PixelMath.hpp"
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

es_adjust_v2 makeIdentityAdjust() {
    es_adjust_v2 a{};
    a.struct_size = sizeof(es_adjust_v2);
    for (int i = 0; i < 256; ++i) {
        const auto v = static_cast<std::uint8_t>(i);
        a.curves_luma[i] = v;
        a.curves_r[i] = v;
        a.curves_g[i] = v;
        a.curves_b[i] = v;
    }
    return a;
}

struct ScopedEngine {
    es_engine* e = nullptr;
    NSString* dir = nil;

    ScopedEngine(RenderBackend* backend, int w, int h) {
        NSString* base = NSTemporaryDirectory();
        NSString* name = [NSString stringWithFormat:@"esq_metal_test_%@", [[NSUUID UUID] UUIDString]];
        dir = [base stringByAppendingPathComponent:name];
        [[NSFileManager defaultManager] createDirectoryAtPath:dir
                                  withIntermediateDirectories:YES
                                                   attributes:nil
                                                        error:nil];
        es_config cfg{};
        cfg.budget_bytes = 24u * 1024u * 1024u;
        cfg.canvas_w = static_cast<std::uint32_t>(w);
        cfg.canvas_h = static_cast<std::uint32_t>(h);
        cfg.dp_per_px = 1.0f;
        e = es_engine_create(&cfg, static_cast<void*>(backend));
    }

    ~ScopedEngine() {
        if (e != nullptr) {
            es_doc_close(e);
            es_gl_release(e);
            es_engine_destroy(e);
            e = nullptr;
        }
        if (dir != nil) {
            [[NSFileManager defaultManager] removeItemAtPath:dir error:nil];
            dir = nil;
        }
    }

    ScopedEngine(const ScopedEngine&) = delete;
    ScopedEngine& operator=(const ScopedEngine&) = delete;
};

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

- (void)assertActiveMatches:(NSString*)label tolerance:(int)tolerance {
    for (int ty = 0; ty < kTilesY; ++ty) {
        for (int tx = 0; tx < kTilesX; ++tx) {
            const auto gpu = readTile(*_metal, tx, ty);
            const auto cpu = readTile(*_cpu, tx, ty);
            XCTAssertLessThanOrEqual(maxDifference(gpu.data(), cpu.data(), kTileBytes), tolerance,
                                     @"%@ tuile (%d, %d)", label, tx, ty);
        }
    }
}

- (void)assertActiveMatches:(NSString*)label {
    [self assertActiveMatches:label tolerance:kTolerance];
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

// Mosaïque du motif raccordable et négatif : présentation seule, complète puis partielle.
- (void)testMosaicAndNegativePresentation {
    // Au quart, les neuf feuilles tombent sur des pixels entiers : papier uni, aucun écart d'échantillonnage.
    const float quarter[9] = {0.25f, 0.0f, kW * 0.375f, 0.0f, 0.25f, kH * 0.375f, 0.0f, 0.0f, 1.0f};
    const Dab predicted{40.0f, 8.0f, 5.0f, 1.0f, 0.0f, 1.0f, 0, {}};
    PresentOptions options;
    options.paperGrain = 0.0f;
    options.negative = true;
    for (int mode = 1; mode <= 3; ++mode) {
        for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
            r->setPresentOptions(options);
            r->setTileableMode(mode);
            r->beginStroke(StrokeStyle{});
        }
        for (const bool zoomedOut : {true, false}) {
            const float* view = zoomedOut ? quarter : kIdentity;
            const Dab* dabs = zoomedOut ? nullptr : &predicted;
            for (const CanvasRect dirty : {CanvasRect{}, CanvasRect{0, 0, kW, 32}}) {
                _metal->present(view, dirty, dabs, zoomedOut ? 0 : 1);
                _cpu->present(view, dirty, dabs, zoomedOut ? 0 : 1);
                std::vector<std::uint8_t> screen(static_cast<std::size_t>(kW) * kH * 4);
                XCTAssertTrue(_metal->readSurface(screen.data()));
                XCTAssertLessThanOrEqual(maxDifference(screen.data(), _cpu->screen().data(), screen.size()),
                                         kTolerance, @"mosaïque, mode %d, vue réduite %d", mode, zoomedOut);
            }
        }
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

- (void)testColorJitterParity {
    BrushParams params{};
    params.baseRadius = 14.0f;
    params.hueJitter = 0.5f;
    params.satJitter = 0.4f;
    params.lightJitter = 0.35f;
    params.opacityJitter = 0.45f;

    std::vector<BrushSample> samples;
    for (int i = 0; i < 16; ++i) {
        samples.push_back(BrushSample{
            30.0f + static_cast<float>(i) * 16.0f,
            90.0f + 22.0f * std::sin(static_cast<float>(i) * 0.6f),
            static_cast<float>(i) * 12.0f,
            0.5f + 0.4f * (static_cast<float>(i % 5) / 4.0f),
            0.0f,
            0.0f,
        });
    }
    const auto dabs = buildStroke(params, 424242ULL, samples.data(), static_cast<int>(samples.size()));
    XCTAssertGreaterThan(dabs.size(), 5u);

    for (const bool pigment : {false, true}) {
        StrokeStyle style{};
        style.rgba = 0xFFCC4422u;
        style.opacity = 0.85f;
        style.hardness = 0.55f;
        style.pigment = pigment;
        for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
            r->uploadActiveTile(0, 0, nullptr);
            r->uploadActiveTile(1, 0, nullptr);
            r->setExtendedBrushDynamics(params, 424242ULL);
            r->beginStroke(style);
            r->stampWet(dabs.data(), static_cast<int>(dabs.size()));
            r->commitWet(CanvasRect{0, 0, kW, kH});
        }
        // Le CPU arrondit wetRgb_ sur 8 bits à chaque tampon superposé (RGBA16Float sur Metal) : tolérance 3.
        [self assertActiveMatches:pigment ? @"gigue couleur pigment" : @"gigue couleur normale" tolerance:3];
    }

    // Retour à une brosse sans gigue.
    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        r->setExtendedBrushDynamics(BrushParams{}, 99ULL);
        StrokeStyle plain{};
        plain.rgba = 0xFF2288CCu;
        plain.opacity = 0.7f;
        plain.hardness = 0.6f;
        r->beginStroke(plain);
        r->stampWet(dabs.data(), static_cast<int>(dabs.size()));
        r->commitWet(CanvasRect{0, 0, kW, kH});
    }
    [self assertActiveMatches:@"retour sans gigue"];
}

- (void)testBitmapTipsAndOversizedDownsampling {
    // 1. Pointe en croix 64×64 avec rotation et ellipticité.
    std::vector<std::uint8_t> cross(64u * 64u, 0);
    for (int i = 0; i < 64; ++i) {
        for (int t = -3; t <= 3; ++t) {
            cross[static_cast<std::size_t>(i) * 64u + static_cast<std::size_t>(32 + t)] = 255;
            cross[static_cast<std::size_t>(32 + t) * 64u + static_cast<std::size_t>(i)] = 255;
        }
    }
    XCTAssertFalse(_metal->registerBitmapTip(-1, cross.data(), 64, 64));
    XCTAssertFalse(_metal->registerBitmapTip(1, nullptr, 64, 64));
    XCTAssertFalse(_metal->registerBitmapTip(1, cross.data(), 0, 64));
    XCTAssertTrue(_metal->registerBitmapTip(1, cross.data(), 64, 64));
    XCTAssertTrue(_cpu->registerBitmapTip(1, cross.data(), 64, 64));

    BrushParams params{};
    params.bitmapTipId = 1;
    StrokeStyle style{};
    style.rgba = 0xFF205090u;
    style.opacity = 0.9f;
    style.hardness = 0.8f;

    std::vector<Dab> dabs;
    for (int i = 0; i < 6; ++i) {
        Dab d{};
        d.x = 60.0f + static_cast<float>(i) * 32.0f;
        d.y = 120.0f;
        d.radius = 28.0f;
        d.flow = 0.75f;
        d.angle = static_cast<float>(i) * 0.35f;
        d.aspect = (i % 2 == 0) ? 1.0f : 0.65f;
        dabs.push_back(d);
    }

    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        r->setExtendedBrushDynamics(params, 11ULL);
        r->beginStroke(style);
        r->stampWet(dabs.data(), static_cast<int>(dabs.size()));
        r->commitWet(CanvasRect{0, 0, kW, kH});
    }
    [self assertActiveMatches:@"pointe bitmap 64x64"];

    // 2. Pointe surdimensionnée 512×512 : rééchantillonnage sûr <= 256×256, parité avec CPU.
    std::vector<std::uint8_t> big(512u * 512u, 0);
    for (int y = 0; y < 512; ++y) {
        for (int x = 0; x < 512; ++x) {
            const float nx = (static_cast<float>(x) - 255.5f) / 255.5f;
            const float ny = (static_cast<float>(y) - 255.5f) / 255.5f;
            const float r = std::hypot(nx, ny);
            big[static_cast<std::size_t>(y) * 512u + static_cast<std::size_t>(x)] =
                static_cast<std::uint8_t>(std::clamp((1.0f - r) * 255.0f, 0.0f, 255.0f));
        }
    }
    XCTAssertTrue(_metal->registerBitmapTip(2, big.data(), 512, 512));
    XCTAssertTrue(_cpu->registerBitmapTip(2, big.data(), 512, 512));
    params.bitmapTipId = 2;
    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        r->uploadActiveTile(0, 0, nullptr);
        r->uploadActiveTile(1, 0, nullptr);
        r->setExtendedBrushDynamics(params, 12ULL);
        r->beginStroke(style);
        r->stampWet(dabs.data(), static_cast<int>(dabs.size()));
        r->commitWet(CanvasRect{0, 0, kW, kH});
    }
    [self assertActiveMatches:@"pointe bitmap 512x512 rééchantillonnée"];

    // 3. Désenregistrement / effacement : repli vers la pointe ronde.
    _metal->unregisterBitmapTip(2);
    _cpu->unregisterBitmapTip(2);
    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        r->uploadActiveTile(0, 0, nullptr);
        r->setExtendedBrushDynamics(params, 13ULL);
        r->beginStroke(style);
        r->stampWet(dabs.data(), 2);
        r->commitWet(CanvasRect{0, 0, kW, kH});
    }
    [self assertActiveMatches:@"pointe bitmap inconnue -> repli rond"];
    _metal->clearBitmapTips();
    _cpu->clearBitmapTips();
}

- (void)testDualBrushAndContourNoise {
    BrushParams params{};
    params.contourNoise = 0.7f;
    params.dualTipShape = static_cast<std::int32_t>(TipShape::DryBrush);
    params.dualTipScale = 0.85f;
    params.dualTipStrength = 0.6f;

    const auto dabs = strokeDabs();
    StrokeStyle style{};
    style.rgba = 0xFF7030A0u;
    style.opacity = 0.9f;
    style.hardness = 0.6f;

    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        r->setExtendedBrushDynamics(params, 0xCAFE1234ULL);
        r->beginStroke(style);
        r->stampWet(dabs.data(), 6);
        // Réinitialiser le compteur et retamponner le même lot : doit reproduire les mêmes pixels.
        r->clearWet(CanvasRect{0, 0, kW, kH});
        r->restartStrokeDabCounter();
        r->stampWet(dabs.data(), static_cast<int>(dabs.size()));
        r->commitWet(CanvasRect{0, 0, kW, kH});
    }
    [self assertActiveMatches:@"double brosse et bruit de contour"];
}

- (void)testCloneStampMultiLayerAndOffsets {
    // 1. Parité directe alignée / non alignée + setCloneOffset / stampClone.
    fillActive(*_metal, 1);
    fillActive(*_cpu, 1);

    std::vector<Dab> dabs;
    for (int i = 0; i < 6; ++i) {
        Dab d{};
        d.x = 160.0f + static_cast<float>(i) * 8.0f;
        d.y = 140.0f + static_cast<float>(i) * 5.0f;
        d.radius = 18.0f;
        d.flow = 0.8f;
        dabs.push_back(d);
    }

    StrokeStyle style{};
    style.rgba = 0xFF000000u;
    style.opacity = 0.85f;
    style.hardness = 0.5f;

    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        r->setCloneSource(30.5f, 40.25f, -1, false);
        XCTAssertTrue(r->hasCloneSource());
        r->beginStroke(style);
        r->stampWet(dabs.data(), static_cast<int>(dabs.size()));
        r->commitWet(CanvasRect{0, 0, kW, kH});
    }
    [self assertActiveMatches:@"clonage non aligné calque actif"];

    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        r->setCloneSource(25.0f, 35.0f, -1, true);
        r->beginStroke(style);
        r->stampWet(dabs.data(), static_cast<int>(dabs.size()));
        r->commitWet(CanvasRect{0, 0, kW, kH});
    }
    float mx = 0.0f, my = 0.0f, cx = 0.0f, cy = 0.0f;
    XCTAssertTrue(_metal->cloneOffset(mx, my));
    XCTAssertTrue(_cpu->cloneOffset(cx, cy));
    XCTAssertEqualWithAccuracy(mx, cx, 1e-4f);
    XCTAssertEqualWithAccuracy(my, cy, 1e-4f);
    [self assertActiveMatches:@"clonage aligné"];

    // 2. stampClone direct (3 tampons successifs sur RGBA8 : arrondi mul255 CPU vs flottant Metal -> tolérance 3).
    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        r->setCloneOffset(-80.0f, -70.0f);
        r->stampClone(dabs.data(), 3);
    }
    [self assertActiveMatches:@"stampClone direct" tolerance:3];

    // 3. Libération explicite des tuiles sources et clonage multi-calques via Engine (layerId = 0 composite, >0 calque).
    _metal->clearCloneSourceTiles();
    _metal->clearCloneSource();
    XCTAssertFalse(_metal->hasCloneSource());

    ScopedEngine engM(_metal.get(), kW, kH);
    ScopedEngine engC(_cpu.get(), kW, kH);
    XCTAssertEqual(es_doc_open(engM.e, engM.dir.UTF8String), ES_OK);
    XCTAssertEqual(es_doc_open(engC.e, engC.dir.UTF8String), ES_OK);
    XCTAssertEqual(es_gl_init(engM.e), ES_OK);
    XCTAssertEqual(es_gl_init(engC.e), ES_OK);

    for (es_engine* e : {engM.e, engC.e}) {
        es_set_present_options(e, 0xFFF7F4EEu, 0.0f, 0, ES_GRID_NONE, 0.0f, 0);
        es_fill(e, 10.0f, 10.0f, 0xFFD04020u, 0.0f, 0, 0); // calque 1 : fond rouge-orangé
        const int topLayer = es_layer_add(e, 1);
        XCTAssertGreaterThan(topLayer, 0);
        es_layer_set_active(e, topLayer);

        // Source = calque spécifique (> 0) : calque 1.
        XCTAssertEqual(es_clone_set_source(e, 40.0f, 40.0f, 1, 1), ES_OK);
        const float viewId[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        es_raw_sample s0{120.0f, 120.0f, 0.0, 1.0f, -1.0f, 0.0f, 0.0f};
        es_raw_sample sExtra1[2] = {
            {135.0f, 125.0f, 10.0, 1.0f, -1.0f, 0.0f, 0.0f},
            {150.0f, 130.0f, 20.0, 1.0f, -1.0f, 0.0f, 0.0f},
        };
        XCTAssertEqual(es_stroke_begin(e, ES_BRUSH_CLONE, 18.0f, 0xFF000000u, 1.0f, 7u, viewId, &s0), ES_OK);
        XCTAssertEqual(es_stroke_add(e, sExtra1, 2), ES_OK);
        XCTAssertEqual(es_stroke_end(e), ES_OK);

        // Source = composite visible (0) vers le haut.
        XCTAssertEqual(es_clone_set_source(e, 125.0f, 122.0f, 0, 0), ES_OK);
        es_raw_sample s2{210.0f, 180.0f, 40.0, 1.0f, -1.0f, 0.0f, 0.0f};
        es_raw_sample sExtra2[2] = {
            {220.0f, 185.0f, 50.0, 1.0f, -1.0f, 0.0f, 0.0f},
            {230.0f, 190.0f, 60.0, 1.0f, -1.0f, 0.0f, 0.0f},
        };
        XCTAssertEqual(es_stroke_begin(e, ES_BRUSH_CLONE, 16.0f, 0xFF000000u, 1.0f, 8u, viewId, &s2), ES_OK);
        XCTAssertEqual(es_stroke_add(e, sExtra2, 2), ES_OK);
        XCTAssertEqual(es_stroke_end(e), ES_OK);

        es_render_full(e, viewId);
    }

    std::vector<std::uint8_t> screenM(static_cast<std::size_t>(kW) * kH * 4);
    XCTAssertTrue(_metal->readSurface(screenM.data()));
    XCTAssertLessThanOrEqual(maxDifference(screenM.data(), _cpu->screen().data(), screenM.size()), kTolerance,
                             @"clonage multi-calques via Engine");
}

- (void)testTileableModes {
    const Dab cornerDab{4.0f, 4.0f, 18.0f, 0.9f, 0.0f, 1.0f};
    StrokeStyle style{};
    style.rgba = 0xFFE03020u;
    style.opacity = 1.0f;
    style.hardness = 0.7f;

    // Modes 0 (off) et 1 (X+Y) : parité directe avec CpuRenderBackend.
    for (const int mode : {0, 1}) {
        for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
            for (int ty = 0; ty < kTilesY; ++ty) {
                for (int tx = 0; tx < kTilesX; ++tx) {
                    r->uploadActiveTile(tx, ty, nullptr);
                }
            }
            r->setTileableMode(mode);
            r->beginStroke(style);
            r->stampWet(&cornerDab, 1);
            r->commitWet(CanvasRect{0, 0, kW, kH});
        }
        [self assertActiveMatches:[NSString stringWithFormat:@"mode raccordable %d", mode]];
    }

    // Mode 2 (X seul) : déborde à droite (tx=1, y=4), pas en bas (ty=1, x=4).
    for (int ty = 0; ty < kTilesY; ++ty) {
        for (int tx = 0; tx < kTilesX; ++tx) {
            _metal->uploadActiveTile(tx, ty, nullptr);
        }
    }
    _metal->setTileableMode(2);
    XCTAssertEqual(_metal->tileableMode(), 2);
    XCTAssertTrue(_metal->tileablePreview());
    _metal->beginStroke(style);
    _metal->stampWet(&cornerDab, 1);
    _metal->commitWet(CanvasRect{0, 0, kW, kH});
    const auto tileRightX = readTile(*_metal, 1, 0);
    const auto tileBottomX = readTile(*_metal, 0, 1);
    const std::size_t wrappedXIdx = (4u * 256u + static_cast<std::size_t>(kW - 256 - 2)) * 4u + 3u;
    const std::size_t wrappedYIdx = (static_cast<std::size_t>(kH - 256 - 2) * 256u + 4u) * 4u + 3u;
    XCTAssertGreaterThan(tileRightX[wrappedXIdx], 0);
    XCTAssertEqual(tileBottomX[wrappedYIdx], 0);

    // Mode 3 (Y seul) : déborde en bas (ty=1, x=4), pas à droite (tx=1, y=4).
    for (int ty = 0; ty < kTilesY; ++ty) {
        for (int tx = 0; tx < kTilesX; ++tx) {
            _metal->uploadActiveTile(tx, ty, nullptr);
        }
    }
    _metal->setTileableMode(3);
    XCTAssertEqual(_metal->tileableMode(), 3);
    _metal->beginStroke(style);
    _metal->stampWet(&cornerDab, 1);
    _metal->commitWet(CanvasRect{0, 0, kW, kH});
    const auto tileRightY = readTile(*_metal, 1, 0);
    const auto tileBottomY = readTile(*_metal, 0, 1);
    XCTAssertEqual(tileRightY[wrappedXIdx], 0);
    XCTAssertGreaterThan(tileBottomY[wrappedYIdx], 0);

    _metal->setTileablePreview(false);
    XCTAssertEqual(_metal->tileableMode(), 0);
}

- (void)testAdjustmentLayersAboveWetAndInGroups {
    ScopedEngine engM(_metal.get(), kW, kH);
    ScopedEngine engC(_cpu.get(), kW, kH);
    XCTAssertEqual(es_doc_open(engM.e, engM.dir.UTF8String), ES_OK);
    XCTAssertEqual(es_doc_open(engC.e, engC.dir.UTF8String), ES_OK);
    XCTAssertEqual(es_gl_init(engM.e), ES_OK);
    XCTAssertEqual(es_gl_init(engC.e), ES_OK);

    const float viewId[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    es_adjust_v2 adj = makeIdentityAdjust();
    adj.hue_deg = 95.0f;
    adj.contrast = 35.0f;

    int activeM = 0;
    int activeC = 0;
    for (int idx = 0; idx < 2; ++idx) {
        es_engine* e = (idx == 0) ? engM.e : engC.e;
        es_set_present_options(e, 0xFFF7F4EEu, 0.0f, 0, ES_GRID_NONE, 0.0f, 0);
        es_fill(e, 10.0f, 10.0f, 0xFF3060B0u, 0.0f, 0, 0); // calque fond

        const int grp = es_group_add(e, 0, -1);
        XCTAssertGreaterThan(grp, 0);
        es_layer_set_props(e, grp, 0.8f, ES_BLEND_NORMAL, 1, 0, 0);

        const int active = es_layer_add(e, 2);
        XCTAssertGreaterThan(active, 0);
        XCTAssertEqual(es_layer_reparent(e, active, grp, 0), ES_OK);
        XCTAssertEqual(es_layer_set_active(e, active), ES_OK);
        if (idx == 0) activeM = active; else activeC = active;

        const int adjId = es_adjust_layer_add(e, grp, 1, &adj);
        XCTAssertGreaterThan(adjId, 0);

        // Trait humide en cours sous le calque de réglage dans le groupe, avec opacité en direct.
        XCTAssertEqual(es_layer_set_opacity_preview(e, static_cast<uint32_t>(active), 0.6f), ES_OK);
        es_raw_sample s0{50.0f, 70.0f, 0.0, 1.0f, -1.0f, 0.0f, 0.0f};
        es_raw_sample extra[2] = {
            {115.0f, 115.0f, 10.0, 1.0f, -1.0f, 0.0f, 0.0f},
            {180.0f, 160.0f, 20.0, 1.0f, -1.0f, 0.0f, 0.0f},
        };
        XCTAssertEqual(es_stroke_begin(e, ES_BRUSH_MARKER, 20.0f, 0xFFE08020u, 0.9f, 5u, viewId, &s0), ES_OK);
        XCTAssertEqual(es_stroke_add(e, extra, 2), ES_OK);
        es_render_full(e, viewId);
    }

    std::vector<std::uint8_t> screenM(static_cast<std::size_t>(kW) * kH * 4);
    XCTAssertTrue(_metal->readSurface(screenM.data()));
    XCTAssertLessThanOrEqual(maxDifference(screenM.data(), _cpu->screen().data(), screenM.size()), kTolerance,
                             @"réglage dans groupe au-dessus du trait humide et opacité en direct");

    // Lever le stylet et régler l'opacité finale du calque actif.
    for (int idx = 0; idx < 2; ++idx) {
        es_engine* e = (idx == 0) ? engM.e : engC.e;
        const int active = (idx == 0) ? activeM : activeC;
        XCTAssertEqual(es_stroke_end(e), ES_OK);
        XCTAssertEqual(es_layer_set_opacity_preview(e, static_cast<uint32_t>(active), -1.0f), ES_OK);
        XCTAssertEqual(es_layer_set_props(e, active, 0.7f, ES_BLEND_NORMAL, 1, 0, 0), ES_OK);
        es_render_full(e, viewId);
    }
    // Chaîne de passes RGBA8 (commitWet + calque 0,7 + réglage + groupe 0,8 + fond) : tolérance 3 comme sur GLES.
    XCTAssertTrue(_metal->readSurface(screenM.data()));
    XCTAssertLessThanOrEqual(maxDifference(screenM.data(), _cpu->screen().data(), screenM.size()), 3,
                             @"réglage dans groupe après commitWet");

    // Hors groupe : calque de réglage racine au-dessus d'un trait humide en cours sur un nouveau calque.
    es_adjust_v2 rootAdj = makeIdentityAdjust();
    rootAdj.saturation = -60.0f;
    rootAdj.lightness = 15.0f;
    for (int idx = 0; idx < 2; ++idx) {
        es_engine* e = (idx == 0) ? engM.e : engC.e;
        const int rootAdjId = es_adjust_layer_add(e, 0, -1, &rootAdj);
        XCTAssertGreaterThan(rootAdjId, 0);
        const int active = (idx == 0) ? activeM : activeC;
        XCTAssertEqual(es_layer_set_opacity_preview(e, static_cast<uint32_t>(active), 0.5f), ES_OK);
        es_raw_sample s0{60.0f, 200.0f, 30.0, 1.0f, -1.0f, 0.0f, 0.0f};
        es_raw_sample extra[2] = {
            {140.0f, 210.0f, 40.0, 1.0f, -1.0f, 0.0f, 0.0f},
            {220.0f, 200.0f, 50.0, 1.0f, -1.0f, 0.0f, 0.0f},
        };
        XCTAssertEqual(es_stroke_begin(e, ES_BRUSH_MARKER, 18.0f, 0xFF20C060u, 0.85f, 9u, viewId, &s0), ES_OK);
        XCTAssertEqual(es_stroke_add(e, extra, 2), ES_OK);
        es_render_full(e, viewId);
    }
    XCTAssertTrue(_metal->readSurface(screenM.data()));
    XCTAssertLessThanOrEqual(maxDifference(screenM.data(), _cpu->screen().data(), screenM.size()), kTolerance,
                             @"réglage racine au-dessus du trait humide et opacité en direct");
    for (int idx = 0; idx < 2; ++idx) {
        es_engine* e = (idx == 0) ? engM.e : engC.e;
        XCTAssertEqual(es_stroke_end(e), ES_OK);
    }
}

- (void)testSelectionFeatherVeilAndMeshWarp {
    // 1. Voile à contour progressif : vérifier la formule exacte sur dégradé 0..255 et transformation affine.
    std::vector<std::uint8_t> feathered(kMaskTileBytes, 0);
    for (int y = 0; y < 256; ++y) {
        for (int x = 0; x < 256; ++x) {
            feathered[static_cast<std::size_t>(y) * 256u + static_cast<std::size_t>(x)] =
                static_cast<std::uint8_t>(std::min(255, x));
        }
    }
    std::vector<std::uint8_t> plain(static_cast<std::size_t>(kW) * kH * 4);
    std::vector<std::uint8_t> veiled(plain.size());
    _metal->present(kIdentity, CanvasRect{}, nullptr, 0);
    XCTAssertTrue(_metal->readSurface(plain.data()));

    const float veilAlpha = 0.6f;
    _metal->setSelectionVeil(veilAlpha);
    _metal->setVeilTile(0, 0, feathered.data());
    _metal->present(kIdentity, CanvasRect{}, nullptr, 0);
    XCTAssertTrue(_metal->readSurface(veiled.data()));
    for (const int x : {0, 64, 128, 192, 255}) {
        const std::size_t idx = (static_cast<std::size_t>(10) * kW + static_cast<std::size_t>(x)) * 4u;
        const float expected = static_cast<float>(plain[idx]) *
                               (1.0f - veilAlpha * (1.0f - static_cast<float>(x) / 255.0f));
        XCTAssertEqualWithAccuracy(veiled[idx], static_cast<int>(std::lround(expected)), 2, @"x=%d", x);
    }

    // Transformation affine (translation +40, +20) du voile.
    const float shift[6] = {1, 0, 0, 1, 40, 20};
    _metal->setVeilTransform(shift);
    _metal->present(kIdentity, CanvasRect{}, nullptr, 0);
    XCTAssertTrue(_metal->readSurface(veiled.data()));
    const std::size_t shiftedIdx = (static_cast<std::size_t>(30) * kW + 295u) * 4u; // (295-40, 30-20) = (255, 10) -> cov 255
    XCTAssertEqualWithAccuracy(veiled[shiftedIdx], plain[shiftedIdx], 2);

    // Matrice singulière -> tout voilé.
    const float singular[6] = {0, 0, 0, 0, 0, 0};
    _metal->setVeilTransform(singular);
    _metal->present(kIdentity, CanvasRect{}, nullptr, 0);
    XCTAssertTrue(_metal->readSurface(veiled.data()));
    XCTAssertEqualWithAccuracy(veiled[shiftedIdx], static_cast<int>(std::lround(plain[shiftedIdx] * (1.0f - veilAlpha))), 2);

    _metal->setVeilTransform(nullptr);
    _metal->setSelectionVeil(0.0f);

    // 2. Voile déformé par maillage (MeshRenderer côté Engine -> setVeilTile sur Metal).
    ScopedEngine engM(_metal.get(), kW, kH);
    XCTAssertEqual(es_doc_open(engM.e, engM.dir.UTF8String), ES_OK);
    XCTAssertEqual(es_gl_init(engM.e), ES_OK);
    es_set_present_options(engM.e, 0xFFFFFFFFu, 0.0f, 0, ES_GRID_NONE, 0.0f, 0);
    es_fill(engM.e, 10.0f, 10.0f, 0xFFFFFFFFu, 0.0f, 0, 0);

    const float lasso[8] = {40, 40, 160, 40, 160, 160, 40, 160};
    XCTAssertEqual(es_selection_lasso(engM.e, lasso, 4, 0), ES_OK);
    XCTAssertEqual(es_selection_feather(engM.e, 6.0f), ES_OK);
    XCTAssertEqual(es_selection_set_veil(engM.e, 0.5f), ES_OK);
    XCTAssertEqual(es_transform_begin(engM.e), ES_OK);

    // Grille 3×3 avec déplacement fort du coin bas-droit vers (260, 240).
    float mesh[18]{};
    const float xs[3] = {40, 100, 160};
    const float ys[3] = {40, 100, 160};
    for (int gy = 0; gy < 3; ++gy) {
        for (int gx = 0; gx < 3; ++gx) {
            const int k = gy * 3 + gx;
            mesh[k * 2 + 0] = xs[gx];
            mesh[k * 2 + 1] = ys[gy];
        }
    }
    mesh[8 * 2 + 0] = 260.0f;
    mesh[8 * 2 + 1] = 240.0f;
    XCTAssertEqual(es_transform_update_mesh(engM.e, mesh), ES_OK);
    es_render_full(engM.e, kIdentity);

    std::vector<std::uint8_t> warped(static_cast<std::size_t>(kW) * kH * 4);
    XCTAssertTrue(_metal->readSurface(warped.data()));
    // La zone étirée vers (210, 200) doit être révélée (> 200), alors que (10, 10) reste voilée (~128).
    const std::size_t outsideMesh = (static_cast<std::size_t>(10) * kW + 10u) * 4u;
    const std::size_t insideStretched = (static_cast<std::size_t>(200) * kW + 210u) * 4u;
    XCTAssertEqualWithAccuracy(warped[outsideMesh], 128, 3);
    XCTAssertGreaterThan(warped[insideStretched], 200);
    XCTAssertEqual(es_transform_cancel(engM.e), ES_OK);
}

- (void)testFlatModeEquivalence {
    // Mode plat (finalMode = false) vs mode final (finalMode = true) et mode final groupé sans groupes isolés.
    const auto aboveTile = patternTile(11);
    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        r->beginComposite(RenderBackend::Composite::Below);
        composite(*r, RenderBackend::Composite::Below, 3, 1.0f, BlendMode::Normal);
        r->endComposite(RenderBackend::Composite::Below);

        fillActive(*r, 5);
        r->setActiveOpacity(0.75f);

        r->beginComposite(RenderBackend::Composite::Above);
        for (int ty = 0; ty < kTilesY; ++ty) {
            for (int tx = 0; tx < kTilesX; ++tx) {
                r->compositeTile(RenderBackend::Composite::Above, tx, ty, aboveTile.data(), 0.6f, BlendMode::Normal,
                                 nullptr);
            }
        }
        r->endComposite(RenderBackend::Composite::Above);
        r->setFinalMode(false);
    }
    _metal->present(kIdentity, CanvasRect{}, nullptr, 0);
    _cpu->present(kIdentity, CanvasRect{}, nullptr, 0);
    std::vector<std::uint8_t> flatScreen(static_cast<std::size_t>(kW) * kH * 4);
    XCTAssertTrue(_metal->readSurface(flatScreen.data()));
    XCTAssertLessThanOrEqual(maxDifference(flatScreen.data(), _cpu->screen().data(), flatScreen.size()), kTolerance,
                             @"mode plat");

    // Même pile en mode final (finalTileBegin + finalTileApply + finalTileEnd).
    _metal->setFinalMode(true);
    for (int ty = 0; ty < kTilesY; ++ty) {
        for (int tx = 0; tx < kTilesX; ++tx) {
            _metal->finalTileBegin(tx, ty);
            _metal->finalTileApply(aboveTile.data(), 0.6f, BlendMode::Normal, nullptr);
            _metal->finalTileEnd();
        }
    }
    _metal->present(kIdentity, CanvasRect{}, nullptr, 0);
    std::vector<std::uint8_t> finalScreen(flatScreen.size());
    XCTAssertTrue(_metal->readSurface(finalScreen.data()));
    XCTAssertLessThanOrEqual(maxDifference(finalScreen.data(), flatScreen.data(), flatScreen.size()), kTolerance,
                             @"équivalence mode plat / mode final");

    // Même pile avec finalTileBeginGrouped (clearBase = false : repart de below_) + finalApplyActive + finalTileApply.
    for (int ty = 0; ty < kTilesY; ++ty) {
        for (int tx = 0; tx < kTilesX; ++tx) {
            XCTAssertTrue(_metal->finalTileBeginGrouped(tx, ty, false));
            _metal->finalApplyActive();
            _metal->finalTileApply(aboveTile.data(), 0.6f, BlendMode::Normal, nullptr);
            _metal->finalTileEnd();
        }
    }
    _metal->present(kIdentity, CanvasRect{}, nullptr, 0);
    std::vector<std::uint8_t> groupedFlatScreen(flatScreen.size());
    // Chaîne de passes RGBA8 du mode final groupé (tolérance 3 octets alignée sur GLES).
    XCTAssertTrue(_metal->readSurface(groupedFlatScreen.data()));
    XCTAssertLessThanOrEqual(maxDifference(groupedFlatScreen.data(), flatScreen.data(), flatScreen.size()), 3,
                             @"équivalence mode plat / mode final groupé (clearBase=false)");

    // Même pile avec clearBase = true en fournissant explicitement le fond belowTile.
    const auto belowTile = patternTile(3);
    for (int ty = 0; ty < kTilesY; ++ty) {
        for (int tx = 0; tx < kTilesX; ++tx) {
            XCTAssertTrue(_metal->finalTileBeginGrouped(tx, ty, true));
            _metal->finalTileApply(belowTile.data(), 1.0f, BlendMode::Normal, nullptr);
            _metal->finalApplyActive();
            _metal->finalTileApply(aboveTile.data(), 0.6f, BlendMode::Normal, nullptr);
            _metal->finalTileEnd();
        }
    }
    _metal->present(kIdentity, CanvasRect{}, nullptr, 0);
    XCTAssertTrue(_metal->readSurface(groupedFlatScreen.data()));
    XCTAssertLessThanOrEqual(maxDifference(groupedFlatScreen.data(), flatScreen.data(), flatScreen.size()), 3,
                             @"équivalence mode plat / mode final groupé (clearBase=true)");
}

- (void)testGroupBufferBoundsAndRelease {
    XCTAssertTrue(_metal->supportsGroupedFinal());
    XCTAssertEqual(_metal->finalGroupBufferBytes(), 0);

    // Hors tuile groupée, les empilements sont refusés.
    XCTAssertFalse(_metal->finalGroupPush());
    XCTAssertFalse(_metal->finalGroupPushPassThrough());

    _metal->setMaxGroupDepth(2);
    XCTAssertTrue(_metal->finalTileBeginGrouped(0, 0, true));
    XCTAssertTrue(_metal->finalGroupPush());
    XCTAssertTrue(_metal->finalGroupPushPassThrough());
    XCTAssertFalse(_metal->finalGroupPush());
    XCTAssertFalse(_metal->finalGroupPushPassThrough());

    // 2 niveaux + activeSrc_ (256 Kio chacun) + groupMask_ (64 Kio).
    const int expectedBytes = 3 * static_cast<int>(kTileBytes) + kTileWidth * kTileHeight;
    XCTAssertEqual(_metal->finalGroupBufferBytes(), expectedBytes);

    _metal->finalGroupPopPassThrough(1.0f, nullptr);
    _metal->finalGroupPop(1.0f, BlendMode::Normal, nullptr, nullptr);
    _metal->finalTileEnd();

    // Réutilisation sans croissance.
    for (int i = 0; i < 4; ++i) {
        XCTAssertTrue(_metal->finalTileBeginGrouped(0, 0, true));
        XCTAssertTrue(_metal->finalGroupPush());
        _metal->finalGroupPop(1.0f, BlendMode::Normal, nullptr, nullptr);
        _metal->finalTileEnd();
    }
    XCTAssertEqual(_metal->finalGroupBufferBytes(), expectedBytes);

    // Réduction de la profondeur max : libère les niveaux excédentaires.
    _metal->setMaxGroupDepth(1);
    XCTAssertEqual(_metal->finalGroupBufferBytes(), expectedBytes - static_cast<int>(kTileBytes));

    // Libération complète puis réallocation à la demande.
    _metal->releaseGroupBuffers();
    XCTAssertEqual(_metal->finalGroupBufferBytes(), 0);
    XCTAssertTrue(_metal->finalTileBeginGrouped(0, 0, true));
    XCTAssertTrue(_metal->finalGroupPush());
    _metal->finalGroupPop(1.0f, BlendMode::Normal, nullptr, nullptr);
    _metal->finalTileEnd();
    XCTAssertGreaterThan(_metal->finalGroupBufferBytes(), 0);
}

- (void)testGrainAnchorCanvasVsStroke {
    const Dab dab{100.0f, 100.0f, 24.0f, 0.7f, 0.0f, 1.0f};

    // 1. GrainAnchor::Canvas : grain corrélé à la toile, parité avec CpuRenderBackend.
    StrokeStyle canvasStyle{};
    canvasStyle.rgba = 0xFF102030u;
    canvasStyle.opacity = 1.0f;
    canvasStyle.hardness = 1.0f;
    canvasStyle.grainStrength = 0.85f;
    canvasStyle.grainAnchor = GrainAnchor::Canvas;

    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        r->uploadActiveTile(0, 0, nullptr);
        r->beginStroke(canvasStyle);
        r->stampWet(&dab, 1);
        r->commitWet(CanvasRect{0, 0, kW, kH});
    }
    [self assertActiveMatches:@"GrainAnchor::Canvas"];
    const auto canvasTile = readTile(*_metal, 0, 0);

    // 2. GrainAnchor::Stroke : le CPU de référence l'ignore par contrat, Metal le module comme GLES (aspect du crayon).
    StrokeStyle strokeStyle = canvasStyle;
    strokeStyle.grainAnchor = GrainAnchor::Stroke;
    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        r->uploadActiveTile(0, 0, nullptr);
        r->beginStroke(strokeStyle);
        r->stampWet(&dab, 1);
        r->commitWet(CanvasRect{0, 0, kW, kH});
    }
    const auto strokeTile = readTile(*_metal, 0, 0);
    const auto strokeCpuTile = readTile(*_cpu, 0, 0);
    XCTAssertGreaterThan(maxDifference(strokeTile.data(), strokeCpuTile.data(), kTileBytes), 20);
    // Le CPU, lui, distingue les deux ancrages : le grain de toile module, celui du trait non.
    XCTAssertGreaterThan(maxDifference(canvasTile.data(), strokeCpuTile.data(), kTileBytes), 20);

    // 3. Sans grain, l'ancrage Stroke retrouve la parité : l'écart ne vient que du grain.
    strokeStyle.grainStrength = 0.0f;
    for (RenderBackend* r : {static_cast<RenderBackend*>(_metal.get()), static_cast<RenderBackend*>(_cpu.get())}) {
        r->uploadActiveTile(0, 0, nullptr);
        r->beginStroke(strokeStyle);
        r->stampWet(&dab, 1);
        r->commitWet(CanvasRect{0, 0, kW, kH});
    }
    [self assertActiveMatches:@"GrainAnchor::Stroke sans grain"];
}

@end
