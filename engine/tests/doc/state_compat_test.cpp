// Compatibilité ascendante de state.bin (évolution 19, étape 0, section 7.2 de la spec).
//
// Les dossiers de fixtures (tests/doc/fixtures/doc_v1, doc_v2, doc_v3_masque) ont été produits avec le moteur
// d'AVANT l'évolution 19 : ne pas les régénérer. Les valeurs de référence ci-dessous (empreinte FNV-1a de la
// composition 300 x 128 et quatre pixels témoins) ont été calculées sur ce même moteur. Elles garantissent que
// state.bin v4 et le masque 8 bits (étape 2 et suivantes) ouvrent et composent les anciens documents à l'identique.
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "doc/crc32.hpp"
#include "doc/doc_state.hpp"
#include "doc/posix_io.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"
#include "test_temp_dir.hpp"

namespace esquisse {
namespace {

namespace fs = std::filesystem;

constexpr int kCanvasW = 300;
constexpr int kCanvasH = 128;

std::string fixtureDir(const char* name) {
    return (fs::path(__FILE__).parent_path() / "fixtures" / name).string();
}

std::vector<std::uint8_t> readFile(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

void copyFixture(const char* name, const test::TempDir& dst) {
    for (const auto& entry : fs::directory_iterator(fixtureDir(name))) {
        fs::copy_file(entry.path(), fs::path(dst.path()) / entry.path().filename(),
                      fs::copy_options::overwrite_existing);
    }
}

std::uint64_t fnv1a(const std::vector<std::uint8_t>& data) noexcept {
    std::uint64_t h = 14695981039346656037ULL;
    for (std::uint8_t b : data) {
        h ^= b;
        h *= 1099511628211ULL;
    }
    return h;
}

// Pixel 0xRRGGBBAA de la composition (papier par défaut, sans grain).
std::uint32_t pixelAt(const std::vector<std::uint8_t>& band, int x, int y) {
    const std::uint8_t* p = &band[(static_cast<std::size_t>(y) * kCanvasW + static_cast<std::size_t>(x)) * 4u];
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3];
}

struct Reference {
    std::uint64_t hash;
    std::uint32_t at30_20;
    std::uint32_t at150_64;
    std::uint32_t at280_10;
    std::uint32_t at60_110;
};

// Valeurs calculées sur le moteur d'avant l'évolution 19 (x86-64, mêmes tuiles, composition entière).
constexpr Reference kRefBase{0x08d309e629d2a122ULL, 0xcc3322ffu, 0x7b221cffu, 0x224466ffu, 0x224466ffu};
// Après annulation du dernier trait du calque 2.
constexpr Reference kRefUndo1{0x1c450ec4e3ee1601ULL, 0xcc3322ffu, 0xcc3322ffu, 0x224466ffu, 0x224466ffu};
constexpr Reference kRefUndo2{0xff9edac40d5bc7dfULL, 0xcc3322ffu, 0xcc3322ffu, 0x224466ffu, 0x224466ffu};
constexpr Reference kRefUndo3{0x8c34aa5997042b25ULL, 0x224466ffu, 0x224466ffu, 0x224466ffu, 0x224466ffu};
// state_v3_masque : deux masques hérités successifs sur le calque 1 (lasso A puis lasso B).
constexpr Reference kRefMaskB{0x009e9b2ea9df32d0ULL, 0xf7f4eeffu, 0x7b221cffu, 0xf7f4eeffu, 0x224466ffu};
constexpr Reference kRefMaskA{0xe6b79d0c9117b910ULL, 0xcc3322ffu, 0x95a3c6ffu, 0xf7f4eeffu, 0xf6f3edffu};

class Session {
public:
    explicit Session(const char* fixtureName) {
        copyFixture(fixtureName, dir_);
        cfg_.budget_bytes = 32u * 1024u * 1024u;
        cfg_.canvas_w = kCanvasW;
        cfg_.canvas_h = kCanvasH;
        cfg_.dp_per_px = 1.5f;
        engine_ = es_engine_create(&cfg_, &backend_);
    }
    ~Session() {
        if (engine_ != nullptr) {
            es_engine_destroy(engine_);
        }
    }
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    int open() {
        const int rc = es_gl_init(engine_);
        if (rc != ES_OK) {
            return rc;
        }
        return es_doc_open(engine_, dir_.path().c_str());
    }
    int close() { return es_doc_close(engine_); }
    int reopen() {
        const int rc = es_doc_close(engine_);
        return rc != ES_OK ? rc : es_doc_open(engine_, dir_.path().c_str());
    }

    std::vector<std::uint8_t> compose() {
        std::vector<std::uint8_t> band(static_cast<std::size_t>(kCanvasW) * kCanvasH * 4u);
        EXPECT_EQ(es_export_band(engine_, 1.0f, 0, kCanvasH, band.data()), ES_OK);
        return band;
    }

    es_engine* engine() { return engine_; }
    const std::string& path() const { return dir_.path(); }

private:
    test::TempDir dir_;
    es_config cfg_{};
    CpuRenderBackend backend_;
    es_engine* engine_ = nullptr;
};

void expectComposition(Session& s, const Reference& ref, const char* what) {
    const std::vector<std::uint8_t> band = s.compose();
    EXPECT_EQ(pixelAt(band, 30, 20), ref.at30_20) << what;
    EXPECT_EQ(pixelAt(band, 150, 64), ref.at150_64) << what;
    EXPECT_EQ(pixelAt(band, 280, 10), ref.at280_10) << what;
    EXPECT_EQ(pixelAt(band, 60, 110), ref.at60_110) << what;
    EXPECT_EQ(fnv1a(band), ref.hash) << what << " (empreinte de toute la composition)";
}

std::uint8_t versionByte(const std::string& stateBinPath) {
    const std::vector<std::uint8_t> bytes = readFile(stateBinPath);
    return bytes.empty() ? 0 : bytes[0];
}

DocState loadFixtureState(const char* name) {
    DocState state;
    EXPECT_EQ(loadDocState(fixtureDir(name), state), DocStatus::Ok) << name;
    return state;
}

// --- Structure des fixtures -----------------------------------------------------------------------------------

TEST(StateCompatTest, FixturesHaveTheExpectedVersionAndContent) {
    EXPECT_EQ(versionByte(fixtureDir("doc_v1") + "/state.bin"), 1);
    EXPECT_EQ(versionByte(fixtureDir("doc_v2") + "/state.bin"), 2);
    EXPECT_EQ(versionByte(fixtureDir("doc_v3_masque") + "/state.bin"), 3);

    const DocState v1 = loadFixtureState("doc_v1");
    ASSERT_EQ(v1.layers.size(), 2u);
    EXPECT_EQ(v1.canvas_width, 300u);
    EXPECT_EQ(v1.canvas_height, 128u);
    EXPECT_EQ(v1.layers[0].name, "");   // v1 ne connaît pas les noms
    EXPECT_EQ(v1.layers[1].name, "");
    EXPECT_EQ(v1.layers[1].opacity, 0.5f);
    EXPECT_EQ(v1.layers[1].blend_mode, ES_BLEND_MULTIPLY);

    const DocState v2 = loadFixtureState("doc_v2");
    ASSERT_EQ(v2.layers.size(), 2u);
    EXPECT_EQ(v2.layers[0].name, "");
    EXPECT_EQ(v2.layers[1].name, "Ombre");
    EXPECT_EQ(v2.tile_index, v1.tile_index);
    EXPECT_EQ(v2.undo_history, v1.undo_history);
    EXPECT_EQ(v2.seq, v1.seq);
    EXPECT_EQ(v2.tile_index.size(), 4u);
    EXPECT_EQ(v2.undo_history.size(), 4u);
    for (const auto& [key, handle] : v2.tile_index) {
        (void)handle;
        EXPECT_FALSE(isLayerMaskKey(key));
        EXPECT_FALSE(isLayerMask8Key(key));
    }

    const DocState v3 = loadFixtureState("doc_v3_masque");
    ASSERT_EQ(v3.layers.size(), 2u);
    EXPECT_EQ(v3.layers[1].name, "Ombre");
    std::size_t maskTiles = 0;
    for (const auto& [key, handle] : v3.tile_index) {
        (void)handle;
        EXPECT_FALSE(isLayerMask8Key(key));
        if (isLayerMaskKey(key)) {
            ++maskTiles;
            EXPECT_EQ((key >> 32) & 0xFFFFu, 1u); // masque du calque 1
        }
    }
    EXPECT_EQ(maskTiles, 2u);
    // Deux entrées d'historique touchent le plan de masque hérité : la pose du premier masque (tuiles absentes
    // ou vides avant) puis celle du second (tuiles du premier masque restituées à l'annulation).
    ASSERT_EQ(v3.undo_history.size(), 6u);
    for (std::size_t i = 0; i < v3.undo_history.size(); ++i) {
        const bool onMask = std::all_of(v3.undo_history[i].tiles.begin(), v3.undo_history[i].tiles.end(),
                                        [](const UndoTileRef& r) { return isLayerMaskKey(r.key); });
        EXPECT_EQ(onMask, i >= 4) << i;
        EXPECT_FALSE(v3.undo_history[i].tiles.empty()) << i;
    }
}

// --- Ouverture et composition ---------------------------------------------------------------------------------

TEST(StateCompatTest, V1OpensAndComposesLikeTheOldEngine) {
    Session s("doc_v1");
    ASSERT_EQ(s.open(), ES_OK);
    ASSERT_EQ(es_layer_count(s.engine()), 2);
    es_layer_info info{};
    ASSERT_EQ(es_layer_get(s.engine(), 1, &info), ES_OK);
    EXPECT_EQ(info.id, 2);
    EXPECT_EQ(info.opacity, 0.5f);
    EXPECT_EQ(info.blend_mode, ES_BLEND_MULTIPLY);
    EXPECT_STREQ(info.name, "");
    EXPECT_EQ(es_layer_has_mask(s.engine(), 1), 0);

    expectComposition(s, kRefBase, "v1 à l'ouverture");

    // L'historique persisté est lisible : annuler un à un.
    ASSERT_EQ(es_undo(s.engine()), 1);
    expectComposition(s, kRefUndo1, "v1 après annuler 1");
    ASSERT_EQ(es_undo(s.engine()), 1);
    expectComposition(s, kRefUndo2, "v1 après annuler 2");
    ASSERT_EQ(es_undo(s.engine()), 1);
    expectComposition(s, kRefUndo3, "v1 après annuler 3");
    ASSERT_EQ(es_redo(s.engine()), 1);
    ASSERT_EQ(es_redo(s.engine()), 1);
    ASSERT_EQ(es_redo(s.engine()), 1);
    expectComposition(s, kRefBase, "v1 après rétablir 3");
    ASSERT_EQ(s.close(), ES_OK);
}

TEST(StateCompatTest, V2OpensAndComposesLikeTheOldEngine) {
    Session s("doc_v2");
    ASSERT_EQ(s.open(), ES_OK);
    ASSERT_EQ(es_layer_count(s.engine()), 2);
    es_layer_info info{};
    ASSERT_EQ(es_layer_get(s.engine(), 1, &info), ES_OK);
    EXPECT_STREQ(info.name, "Ombre");
    EXPECT_EQ(info.opacity, 0.5f);
    EXPECT_EQ(info.blend_mode, ES_BLEND_MULTIPLY);
    EXPECT_EQ(es_layer_has_mask(s.engine(), 1), 0);

    expectComposition(s, kRefBase, "v2 à l'ouverture");
    ASSERT_EQ(es_undo(s.engine()), 1);
    expectComposition(s, kRefUndo1, "v2 après annuler 1");
    ASSERT_EQ(es_undo(s.engine()), 1);
    expectComposition(s, kRefUndo2, "v2 après annuler 2");
    ASSERT_EQ(es_undo(s.engine()), 1);
    expectComposition(s, kRefUndo3, "v2 après annuler 3");
    ASSERT_EQ(es_redo(s.engine()), 1);
    ASSERT_EQ(es_redo(s.engine()), 1);
    ASSERT_EQ(es_redo(s.engine()), 1);
    expectComposition(s, kRefBase, "v2 après rétablir 3");
    ASSERT_EQ(s.close(), ES_OK);
}

TEST(StateCompatTest, V1AndV2ReopenedAfterASaveStillComposeIdentically) {
    for (const char* name : {"doc_v1", "doc_v2"}) {
        Session s(name);
        ASSERT_EQ(s.open(), ES_OK) << name;
        ASSERT_EQ(s.reopen(), ES_OK) << name;
        expectComposition(s, kRefBase, name);
        ASSERT_EQ(s.close(), ES_OK) << name;
        // Un document sans groupe ni masque est réécrit en version 2, jamais plus récente.
        EXPECT_EQ(versionByte(s.path() + "/state.bin"), 2) << name;
    }
}

TEST(StateCompatTest, V3WithLegacyMaskOpensComposesAndUndoRestoresTheMask) {
    Session s("doc_v3_masque");
    ASSERT_EQ(s.open(), ES_OK);
    ASSERT_EQ(es_layer_count(s.engine()), 2);
    EXPECT_EQ(es_layer_has_mask(s.engine(), 1), 1);
    EXPECT_EQ(es_layer_has_mask(s.engine(), 2), 0);
    expectComposition(s, kRefMaskB, "v3 masque à l'ouverture");

    // Annuler la pose du second masque restitue le premier (tuiles héritées relues depuis undo.pack).
    ASSERT_EQ(es_undo(s.engine()), 1);
    EXPECT_EQ(es_layer_has_mask(s.engine(), 1), 1);
    expectComposition(s, kRefMaskA, "v3 masque après annuler 1 (premier masque restitué)");

    // Annuler la pose du premier masque : plus de masque, composition de la version 2.
    ASSERT_EQ(es_undo(s.engine()), 1);
    EXPECT_EQ(es_layer_has_mask(s.engine(), 1), 0);
    expectComposition(s, kRefBase, "v3 masque après annuler 2 (sans masque)");
    ASSERT_EQ(es_undo(s.engine()), 1);
    expectComposition(s, kRefUndo1, "v3 masque après annuler 3");
    ASSERT_EQ(es_undo(s.engine()), 1);
    expectComposition(s, kRefUndo2, "v3 masque après annuler 4");

    // Et retour : rétablir restitue les deux masques, au bit près.
    ASSERT_EQ(es_redo(s.engine()), 1);
    ASSERT_EQ(es_redo(s.engine()), 1);
    ASSERT_EQ(es_redo(s.engine()), 1);
    EXPECT_EQ(es_layer_has_mask(s.engine(), 1), 1);
    expectComposition(s, kRefMaskA, "v3 masque après rétablir 3");
    ASSERT_EQ(es_redo(s.engine()), 1);
    expectComposition(s, kRefMaskB, "v3 masque après rétablir 4");
    ASSERT_EQ(s.close(), ES_OK);
}

TEST(StateCompatTest, V3WithLegacyMaskSurvivesSaveAndReopen) {
    Session s("doc_v3_masque");
    ASSERT_EQ(s.open(), ES_OK);
    ASSERT_EQ(es_undo(s.engine()), 1); // état non trivial au moment de l'enregistrement : premier masque seul
    ASSERT_EQ(s.reopen(), ES_OK);
    EXPECT_EQ(versionByte(s.path() + "/state.bin"), kDocStateVersionWithGroups);
    EXPECT_EQ(es_layer_has_mask(s.engine(), 1), 1);
    expectComposition(s, kRefMaskA, "v3 masque après enregistrement et réouverture");
    ASSERT_EQ(es_undo(s.engine()), 1); // l'historique survit à la réouverture ; la pile de rétablissement non
    EXPECT_EQ(es_layer_has_mask(s.engine(), 1), 0);
    expectComposition(s, kRefBase, "v3 masque après annuler la pose du premier masque");
    ASSERT_EQ(s.close(), ES_OK);
}

TEST(StateCompatTest, LegacyMaskIsMigratedToEightBitsAndTheOldPlaneIsNeverWrittenAgain) {
    Session s("doc_v3_masque");
    ASSERT_EQ(s.open(), ES_OK);
    es_mask_info info{};
    info.struct_size = sizeof(info);
    ASSERT_EQ(es_layer_mask_info(s.engine(), 1, &info), ES_OK);
    EXPECT_EQ(info.present, 1);
    EXPECT_EQ(info.enabled, 1);
    EXPECT_EQ(info.default_value, 255);
    EXPECT_GT(info.tiles, 0u);
    es_mem_stats stats{};
    es_mem_stats_get(s.engine(), &stats);
    EXPECT_EQ(stats.mask_tiles, info.tiles);
    ASSERT_EQ(s.close(), ES_OK);

    const DocState state = loadFixtureState("doc_v3_masque");
    DocState saved;
    ASSERT_EQ(loadDocState(s.path(), saved), DocStatus::Ok);
    std::size_t masks = 0;
    for (const auto& [key, handle] : saved.tile_index) {
        (void)handle;
        EXPECT_FALSE(isLayerMaskKey(key));
        masks += isLayerMask8Key(key) ? 1u : 0u;
    }
    EXPECT_EQ(masks, info.tiles);
    EXPECT_EQ(saved.layers[0].group_flags, kNodeFlagHasMask | kNodeFlagMaskEnabled);
    // Les instantanés hérités restent tels quels : ils ne sont convertis que s'ils sont restaurés.
    ASSERT_EQ(saved.undo_history.size(), state.undo_history.size());
    EXPECT_TRUE(saved.undo_history == state.undo_history);
}

// --- Sérialisation --------------------------------------------------------------------------------------------

TEST(StateCompatTest, DocumentWithoutGroupOrMaskIsRewrittenAsVersion2ByteForByte) {
    const std::vector<std::uint8_t> original = readFile(fixtureDir("doc_v2") + "/state.bin");
    ASSERT_FALSE(original.empty());
    const DocState state = loadFixtureState("doc_v2");
    EXPECT_EQ(serializeDocState(state), original);

    // Un v1 relu puis réécrit passe en version 2 : même contenu, version 2, noms vides.
    const DocState v1 = loadFixtureState("doc_v1");
    const std::vector<std::uint8_t> rewritten = serializeDocState(v1);
    ASSERT_FALSE(rewritten.empty());
    EXPECT_EQ(rewritten[0], kDocStateVersion);
    DocState back;
    ASSERT_EQ(deserializeDocState(rewritten.data(), rewritten.size(), back), DocStatus::Ok);
    EXPECT_EQ(back, v1);
}

TEST(StateCompatTest, V3IsNeverWrittenAgain) {
    // La version 3 reste lue ; tout état qui porte un masque est écrit en version 4, contenu inchangé.
    const DocState state = loadFixtureState("doc_v3_masque");
    const std::vector<std::uint8_t> rewritten = serializeDocState(state);
    ASSERT_FALSE(rewritten.empty());
    EXPECT_EQ(rewritten[0], kDocStateVersionWithGroups);
    DocState back;
    ASSERT_EQ(deserializeDocState(rewritten.data(), rewritten.size(), back), DocStatus::Ok);
    EXPECT_EQ(back, state);
    EXPECT_EQ(back.tree_repairs, 0u);
}

TEST(StateCompatTest, CloneSourceAndLayerCounterForceVersion6AndRoundTrip) {
    DocState state = loadFixtureState("doc_v3_masque");
    state.has_clone_source = true;
    state.clone_src_x = 12.5f;
    state.clone_src_y = -3.0f;
    state.clone_layer_id = 2;
    state.clone_aligned = false;
    state.clone_offset_set = true;
    state.clone_offset_x = 40.0f;
    state.clone_offset_y = -7.25f;
    state.next_layer_id = 41;
    const std::vector<std::uint8_t> bytes = serializeDocState(state);
    ASSERT_FALSE(bytes.empty());
    EXPECT_EQ(bytes[0], kDocStateVersionWithAdjustFull);
    DocState back;
    ASSERT_EQ(deserializeDocState(bytes.data(), bytes.size(), back), DocStatus::Ok);
    EXPECT_EQ(back, state);
    EXPECT_TRUE(back.has_clone_source);
    EXPECT_EQ(back.next_layer_id, 41u);
}

TEST(StateCompatTest, TextSpacingAndPropsHistoryUseSeparateCompatibleLayouts) {
    DocState state = loadFixtureState("doc_v3_masque");
    LayerState& layer = state.layers.back();
    layer.has_text = true;
    layer.text.utf8_text = "Variante";
    layer.text.font_id = "test.ttf";
    UndoEntryIndex step{};
    step.has_props = true;
    step.props.layerId = layer.id;
    step.props.after.opacity = 0.5f;

    for (const auto version : {kDocStateVersionWithTextSpacing, kDocStateVersionWithPropsHistory,
                               kDocStateVersionWithTextSpacingAndProps}) {
        layer.text.letter_spacing = version == kDocStateVersionWithPropsHistory ? 0.0f : 0.125f;
        state.undo_history.clear();
        if (version != kDocStateVersionWithTextSpacing) {
            state.undo_history.push_back(step);
        }
        const auto bytes = serializeDocState(state);
        ASSERT_FALSE(bytes.empty());
        EXPECT_EQ(bytes.front(), version);
        DocState restored;
        ASSERT_EQ(deserializeDocState(bytes.data(), bytes.size(), restored), DocStatus::Ok);
        EXPECT_EQ(restored, state);
    }
}

TEST(StateCompatTest, ReliefVersionKeepsTextSpacingAndPropsHistory) {
    DocState state = loadFixtureState("doc_v3_masque");
    LayerState& layer = state.layers.back();
    layer.has_text = true;
    layer.text.utf8_text = "Variante";
    layer.text.font_id = "test.ttf";
    layer.relief = true;
    UndoEntryIndex step{};
    step.has_props = true;
    step.props.layerId = layer.id;
    step.props.after.opacity = 0.5f;

    for (const float spacing : {0.0f, 0.125f}) {
        for (const bool props : {false, true}) {
            layer.text.letter_spacing = spacing;
            state.undo_history.clear();
            if (props) state.undo_history.push_back(step);
            const auto bytes = serializeDocState(state);
            ASSERT_FALSE(bytes.empty());
            EXPECT_EQ(bytes.front(), kDocStateVersionWithRelief);
            DocState restored;
            ASSERT_EQ(deserializeDocState(bytes.data(), bytes.size(), restored), DocStatus::Ok);
            EXPECT_EQ(restored, state);
        }
    }
}

TEST(StateCompatTest, VersionAboveTheSupportedOneIsRefusedWithoutPartialRead) {
    std::vector<std::uint8_t> bytes = readFile(fixtureDir("doc_v3_masque") + "/state.bin");
    ASSERT_GT(bytes.size(), 8u);
    // Version suivant la plus haute lue, avec un CRC valide : refusée comme version non gérée, et l'état de sortie reste intact.
    bytes[0] = kDocStateVersionWithRelief + 1;
    detail::encodeU32Le(bytes.data() + bytes.size() - 4, crc32(bytes.data(), bytes.size() - 4));
    DocState out;
    out.seq = 424242;
    out.canvas_width = 7;
    EXPECT_EQ(deserializeDocState(bytes.data(), bytes.size(), out), DocStatus::UnsupportedVersion);
    EXPECT_EQ(out.seq, 424242u);
    EXPECT_EQ(out.canvas_width, 7u);
    EXPECT_TRUE(out.layers.empty());
    EXPECT_TRUE(out.tile_index.empty());

    // Version 0 : même refus.
    bytes[0] = 0;
    detail::encodeU32Le(bytes.data() + bytes.size() - 4, crc32(bytes.data(), bytes.size() - 4));
    EXPECT_EQ(deserializeDocState(bytes.data(), bytes.size(), out), DocStatus::UnsupportedVersion);

    // Un octet altéré dans le contenu : CRC invalide, jamais de lecture partielle.
    std::vector<std::uint8_t> corrupted = readFile(fixtureDir("doc_v3_masque") + "/state.bin");
    corrupted[corrupted.size() / 2] ^= 0x40;
    EXPECT_EQ(deserializeDocState(corrupted.data(), corrupted.size(), out), DocStatus::Corrupted);
    EXPECT_TRUE(out.layers.empty());
}

TEST(StateCompatTest, TruncatedOldStatesNeverCrash) {
    for (const char* name : {"doc_v1", "doc_v2", "doc_v3_masque"}) {
        const std::vector<std::uint8_t> full = readFile(fixtureDir(name) + std::string("/state.bin"));
        for (std::size_t len = 0; len < full.size(); ++len) {
            DocState out;
            const DocStatus st = deserializeDocState(full.data(), len, out);
            EXPECT_NE(st, DocStatus::Ok) << name << " len=" << len;
        }
    }
}

// --- Version 4 : groupes (évolution 19) ------------------------------------------------------------------------

LayerState node(std::uint32_t id, std::uint8_t kind, std::uint32_t parent, int order) {
    LayerState n;
    n.id = id;
    n.kind = kind;
    n.parent_id = parent;
    n.order = order;
    if (kind == kNodeGroup) {
        n.blend_mode = ES_BLEND_PASS_THROUGH;
    }
    return n;
}

DocState treeState(std::vector<LayerState> layers) {
    DocState state;
    state.canvas_width = kCanvasW;
    state.canvas_height = kCanvasH;
    state.seq = 7;
    state.layers = std::move(layers);
    return state;
}

std::vector<std::uint32_t> parentsOf(const DocState& state) {
    std::vector<std::uint32_t> out;
    for (const LayerState& l : state.layers) {
        out.push_back(l.parent_id);
    }
    return out;
}

DocState roundTrip(const DocState& state) {
    const std::vector<std::uint8_t> bytes = serializeDocState(state);
    DocState back;
    EXPECT_EQ(deserializeDocState(bytes.data(), bytes.size(), back), DocStatus::Ok);
    return back;
}

TEST(StateCompatTest, V4IsWrittenOnlyWithGroupsOrMasksAndRoundTrips) {
    DocState state = treeState({node(2, kNodeGroup, 0, 0), node(1, kNodeLayer, 2, 1), node(3, kNodeLayer, 0, 2)});
    state.layers[0].group_flags = kNodeFlagCollapsed | kNodeFlagHasMask | kNodeFlagMaskEnabled;
    state.layers[0].mask_default = 12;
    state.layers[0].name = "Dossier";
    const std::vector<std::uint8_t> bytes = serializeDocState(state);
    ASSERT_FALSE(bytes.empty());
    EXPECT_EQ(bytes[0], kDocStateVersionWithGroups);
    const DocState back = roundTrip(state);
    EXPECT_TRUE(back == state);
    EXPECT_EQ(back.tree_repairs, 0u);

    // Sans groupe ni masque : version 2, sept octets de moins par nœud.
    const DocState flat = treeState({node(1, kNodeLayer, 0, 0), node(3, kNodeLayer, 0, 1)});
    EXPECT_EQ(serializeDocState(flat)[0], kDocStateVersion);
}

TEST(StateCompatTest, V4IsRefusedByAReaderCappedAtVersion3) {
    const std::vector<std::uint8_t> bytes =
        serializeDocState(treeState({node(2, kNodeGroup, 0, 0), node(1, kNodeLayer, 2, 1)}));
    DocState out;
    out.seq = 424242;
    EXPECT_EQ(deserializeDocState(bytes.data(), bytes.size(), out, kDocStateVersionWithMasks),
              DocStatus::UnsupportedVersion);
    EXPECT_EQ(out.seq, 424242u);
    EXPECT_TRUE(out.layers.empty());
}

TEST(StateCompatTest, V4InvalidTreesAreRepairedWithoutLosingNodes) {
    // Parent inconnu, parent qui n'est pas un groupe, et le sous-arbre du nœud fautif.
    DocState back = roundTrip(treeState({node(2, kNodeGroup, 99, 0), node(1, kNodeLayer, 2, 1),
                                         node(3, kNodeLayer, 1, 2)}));
    EXPECT_EQ(parentsOf(back), (std::vector<std::uint32_t>{0, 2, 0}));
    EXPECT_EQ(back.tree_repairs, 2u);

    // Cycle entre deux groupes, et groupe parent de lui-même.
    back = roundTrip(treeState({node(2, kNodeGroup, 3, 0), node(3, kNodeGroup, 2, 1), node(4, kNodeGroup, 4, 2),
                                node(1, kNodeLayer, 0, 3)}));
    EXPECT_EQ(parentsOf(back), (std::vector<std::uint32_t>{0, 2, 0, 0}));

    // Sous-arbre non contigu : le nœud séparé remonte à la racine ; le groupe vide est conservé.
    back = roundTrip(treeState({node(2, kNodeGroup, 0, 0), node(1, kNodeLayer, 0, 1), node(3, kNodeLayer, 2, 2),
                                node(4, kNodeGroup, 0, 3)}));
    ASSERT_EQ(back.layers.size(), 4u);
    EXPECT_EQ(parentsOf(back), (std::vector<std::uint32_t>{0, 0, 0, 0}));
    EXPECT_TRUE(back.layers[3].isGroup());

    // Profondeur 18 : le 17e groupe remonte à la racine.
    std::vector<LayerState> deep;
    for (std::uint32_t i = 0; i < 18; ++i) {
        deep.push_back(node(i + 1, kNodeGroup, i, static_cast<int>(i)));
    }
    back = roundTrip(treeState(deep));
    ASSERT_EQ(back.layers.size(), 18u);
    EXPECT_EQ(back.layers[15].parent_id, 15u);
    EXPECT_EQ(back.layers[16].parent_id, 0u);
    EXPECT_EQ(back.layers[17].parent_id, 17u);

    // Un « groupe » qui porte des pixels redevient un calque, son contenu passe à la racine.
    DocState pixels = treeState({node(2, kNodeGroup, 0, 0), node(1, kNodeLayer, 2, 1)});
    pixels.tile_index[makeTileKey(2, 0, 0)] = 5;
    back = roundTrip(pixels);
    EXPECT_FALSE(back.layers[0].isGroup());
    EXPECT_EQ(back.layers[0].blend_mode, ES_BLEND_NORMAL);
    EXPECT_EQ(back.layers[1].parent_id, 0u);
    EXPECT_EQ(back.tile_index.size(), 1u);
}

TEST(StateCompatTest, TruncatedOrAlteredV4StatesNeverCrash) {
    DocState state = treeState({node(2, kNodeGroup, 0, 0), node(3, kNodeGroup, 2, 1), node(1, kNodeLayer, 3, 2),
                                node(4, kNodeLayer, 0, 3)});
    state.tile_index[makeTileKey(1, 0, 0)] = 9;
    const std::vector<std::uint8_t> full = serializeDocState(state);
    for (std::size_t len = 0; len < full.size(); ++len) {
        DocState out;
        EXPECT_NE(deserializeDocState(full.data(), len, out), DocStatus::Ok) << "len=" << len;
    }
    // Chaque octet altéré avec un CRC recalculé : lecture refusée ou arbre réparé, jamais de plantage.
    for (std::size_t i = 0; i + 4 < full.size(); ++i) {
        for (const std::uint8_t mask : {std::uint8_t{0x01}, std::uint8_t{0x80}, std::uint8_t{0xFF}}) {
            std::vector<std::uint8_t> altered = full;
            altered[i] ^= mask;
            detail::encodeU32Le(altered.data() + altered.size() - 4, crc32(altered.data(), altered.size() - 4));
            DocState out;
            if (deserializeDocState(altered.data(), altered.size(), out) == DocStatus::Ok &&
                altered[0] == kDocStateVersionWithGroups) {
                std::vector<LayerState> again = out.layers;
                EXPECT_EQ(repairLayerTree(again, out.tile_index), 0u) << "octet " << i;
            }
        }
    }
}

} // namespace
} // namespace esquisse
