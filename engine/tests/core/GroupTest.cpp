// Groupes de calques imbriqués (évolution 19, étapes 2 et 3) : composition récursive (section 7.1 de la spec),
// historique, journal et limites (7.2). Données fabriquées uniquement.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <functional>
#include <cstdlib>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "doc/doc_state.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"
#include "render_cpu/PixelMath.hpp"

namespace esquisse {
namespace {

constexpr int kW = 300;   // deux tuiles de large
constexpr int kH = 128;
constexpr std::size_t kBand = static_cast<std::size_t>(kW) * kH * 4u;
constexpr std::uint32_t kGroupBuffer = 256u * 256u * 4u;
const float kIdentity[9] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};

using Image = std::vector<std::uint8_t>;
// (id, parent, nature, profondeur, opacité, mode, visible, écrêté, nom)
using Node = std::tuple<int, int, int, int, float, int, int, int, std::string>;
using Tree = std::vector<Node>;

// Rectangle de couleur à alpha constant, avec un dégradé pour que chaque pixel compte.
Image rect(int x0, int y0, int x1, int y1, std::uint32_t rgb, std::uint8_t alpha = 255) {
    Image out(kBand, 0);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            std::uint8_t* p = &out[(static_cast<std::size_t>(y) * kW + static_cast<std::size_t>(x)) * 4u];
            p[0] = static_cast<std::uint8_t>((rgb >> 16) & 0xFFu);
            p[1] = static_cast<std::uint8_t>(((rgb >> 8) & 0xFFu) ^ (x & 31));
            p[2] = static_cast<std::uint8_t>((rgb & 0xFFu) ^ (y & 31));
            p[3] = alpha;
        }
    }
    return out;
}

std::uint32_t pixel(const Image& img, int x, int y) {
    const std::uint8_t* p = &img[(static_cast<std::size_t>(y) * kW + static_cast<std::size_t>(x)) * 4u];
    return (std::uint32_t{p[0]} << 24) | (std::uint32_t{p[1]} << 16) | (std::uint32_t{p[2]} << 8) | p[3];
}

int maxDifference(const Image& a, const Image& b) {
    int worst = 0;
    for (std::size_t i = 0; i < a.size() && i < b.size(); ++i) {
        worst = std::max(worst, std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])));
    }
    return worst;
}

class Doc {
public:
    explicit Doc(std::uint32_t maxDepth = 4, std::uint32_t maxLayers = 24) : maxDepth_(maxDepth), maxLayers_(maxLayers) {
        start();
    }
    ~Doc() { stop(true); }
    Doc(const Doc&) = delete;
    Doc& operator=(const Doc&) = delete;

    es_engine* e() const { return engine_; }
    CpuRenderBackend& backend() { return *backend_; }
    const std::string& path() const { return dir_.path(); }

    // close = false : moteur détruit sans es_doc_close, comme après un arrêt brutal.
    void stop(bool close) {
        if (engine_ == nullptr) {
            return;
        }
        if (close) {
            EXPECT_EQ(es_doc_close(engine_), ES_OK);
        }
        es_engine_destroy(engine_);
        engine_ = nullptr;
    }
    void start() {
        es_config cfg{};
        cfg.budget_bytes = 32u * 1024u * 1024u;
        cfg.canvas_w = kW;
        cfg.canvas_h = kH;
        cfg.dp_per_px = 1.5f;
        backend_ = std::make_unique<CpuRenderBackend>();
        engine_ = es_engine_create(&cfg, backend_.get());
        const es_limits limits{maxDepth_, maxLayers_};
        EXPECT_EQ(es_set_limits(engine_, &limits), ES_OK);
        EXPECT_EQ(es_gl_init(engine_), ES_OK);
        EXPECT_EQ(es_doc_open(engine_, dir_.path().c_str()), ES_OK);
        EXPECT_EQ(es_set_present_options(engine_, 0xFFF7F4EEu, 0.0f, 0, ES_GRID_NONE, 64.0f, 0u), ES_OK);
    }
    void restart(bool close, std::uint32_t maxDepth) {
        stop(close);
        maxDepth_ = maxDepth;
        start();
    }

    // Nouveau calque (au-dessus du calque actif, qu'il devient) portant cette image.
    int layer(const Image& img) {
        const int id = es_import_image(e(), img.data(), kW, kH, ES_IMPORT_NORMAL);
        EXPECT_GT(id, 0);
        EXPECT_EQ(es_layer_set_active(e(), id), ES_OK);
        return id;
    }

    es_node_info info(int id) const {
        for (int i = 0; i < es_node_count(e()); ++i) {
            es_node_info node{};
            node.struct_size = sizeof(node);
            EXPECT_EQ(es_node_get(e(), i, &node), ES_OK);
            if (node.id == id) {
                return node;
            }
        }
        ADD_FAILURE() << "nœud " << id << " introuvable";
        return es_node_info{};
    }
    void props(int id, float opacity, int mode, bool visible = true, bool clip = false) {
        EXPECT_EQ(es_layer_set_props(e(), id, opacity, mode, visible ? 1 : 0, 0, clip ? 1 : 0), ES_OK);
    }
    Tree tree() const {
        Tree out;
        for (int i = 0; i < es_node_count(e()); ++i) {
            es_node_info n{};
            n.struct_size = sizeof(n);
            EXPECT_EQ(es_node_get(e(), i, &n), ES_OK);
            out.emplace_back(n.id, n.parent_id, n.kind, n.depth, n.opacity, n.blend_mode, n.visible, n.clip, n.name);
        }
        return out;
    }
    std::vector<int> ids() const {
        std::vector<int> out;
        for (const Node& n : tree()) {
            out.push_back(std::get<0>(n));
        }
        return out;
    }
    Image compose() const {
        Image out(kBand);
        EXPECT_EQ(es_export_band(e(), 1.0f, 0, kH, out.data()), ES_OK);
        return out;
    }
    Image screen() {
        es_render_full(e(), kIdentity);
        return backend_->screen();
    }
    es_mem_stats stats() const {
        es_mem_stats st{};
        es_mem_stats_get(e(), &st);
        return st;
    }
    // Pose un masque de groupe uniforme (mask_default) : aucune API ne le crée avant l'étape 5.
    void forceGroupMask(int groupId, std::uint8_t value, bool enabled) {
        stop(true);
        DocState state;
        EXPECT_EQ(loadDocState(dir_.path(), state), DocStatus::Ok);
        for (LayerState& node : state.layers) {
            if (node.id == static_cast<std::uint32_t>(groupId)) {
                node.group_flags = static_cast<std::uint8_t>(kNodeFlagHasMask | (enabled ? kNodeFlagMaskEnabled : 0));
                node.mask_default = value;
            }
        }
        EXPECT_EQ(saveDocStateAtomic(dir_.path(), state), DocStatus::Ok);
        start();
    }

private:
    test::TempDir dir_;
    std::uint32_t maxDepth_;
    std::uint32_t maxLayers_;
    std::unique_ptr<CpuRenderBackend> backend_;
    es_engine* engine_ = nullptr;
};

// Fond, deux calques superposés : la scène commune à plusieurs tests (le calque 1 reste vide).
struct Scene {
    int low, mid, top;
};

Scene fill(Doc& doc) {
    Scene s{};
    s.low = doc.layer(rect(0, 0, 200, 128, 0xC83C28));
    s.mid = doc.layer(rect(40, 16, 280, 100, 0x2878C8, 180));
    s.top = doc.layer(rect(100, 0, 300, 90, 0x64B450, 210));
    return s;
}

// --- Composition ------------------------------------------------------------------------------------------------

TEST(GroupCompositionTest, NormalGroupWithOneLayerEqualsTheLayerAloneInEveryMode) {
    Doc doc;
    const Scene s = fill(doc);
    const int group = es_group_wrap(doc.e(), &s.top, 1);
    ASSERT_GT(group, 0);
    for (int mode = ES_BLEND_NORMAL; mode <= ES_BLEND_LUMINOSITY; ++mode) {
        ASSERT_EQ(es_group_ungroup(doc.e(), group), ES_OK);
        doc.props(s.top, 0.7f, mode);
        const Image alone = doc.compose();
        ASSERT_EQ(es_undo(doc.e()), 1);   // le réglage du calque
        ASSERT_EQ(es_undo(doc.e()), 1);   // le groupe revient
        doc.props(s.top, 1.0f, ES_BLEND_NORMAL);
        doc.props(group, 0.7f, mode);     // le mode et l'opacité passent au groupe
        EXPECT_EQ(doc.compose(), alone) << "mode " << mode;
    }
}

TEST(GroupCompositionTest, PassThroughGroupWithoutOpacityOrMaskEqualsTheFlatList) {
    Doc doc;
    const Scene s = fill(doc);
    doc.props(s.mid, 0.8f, ES_BLEND_MULTIPLY);
    doc.props(s.top, 1.0f, ES_BLEND_SCREEN);
    const Image flat = doc.compose();
    const std::int32_t ids[2] = {s.mid, s.top};
    const int group = es_group_wrap(doc.e(), ids, 2);
    ASSERT_GT(group, 0);
    EXPECT_EQ(doc.info(group).blend_mode, ES_BLEND_PASS_THROUGH);
    EXPECT_EQ(doc.compose(), flat);
    ASSERT_GT(es_group_wrap(doc.e(), &group, 1), 0);   // imbriqué : toujours identique
    EXPECT_EQ(doc.compose(), flat);
    EXPECT_EQ(doc.stats().group_buffer_bytes, 0u);     // Transmettre opaque : aucun tampon
}

TEST(GroupCompositionTest, IsolatedGroupDoesNotSeeWhatIsBelow) {
    Doc doc;
    const int red = doc.layer(rect(0, 0, 300, 128, 0xFF0000));
    const int gray = doc.layer(rect(0, 0, 150, 128, 0x808080));
    const Image grayAlone = [&] {
        doc.props(red, 1.0f, ES_BLEND_NORMAL, false);
        const Image img = doc.compose();
        doc.props(red, 1.0f, ES_BLEND_NORMAL, true);
        return img;
    }();
    doc.props(gray, 1.0f, ES_BLEND_MULTIPLY);
    const Image multiplied = doc.compose();
    const int group = es_group_wrap(doc.e(), &gray, 1);
    EXPECT_EQ(doc.compose(), multiplied);              // Transmettre : le Produit voit le rouge
    doc.props(group, 1.0f, ES_BLEND_NORMAL);
    const Image isolated = doc.compose();
    EXPECT_EQ(pixel(isolated, 10, 10), pixel(grayAlone, 10, 10));
    EXPECT_NE(pixel(isolated, 10, 10), pixel(multiplied, 10, 10));
    EXPECT_EQ(pixel(isolated, 200, 10), pixel(multiplied, 200, 10));
}

TEST(GroupCompositionTest, HalfOpacityPassThroughInterpolatesFromTheResumeBuffer) {
    Doc doc;
    const Scene s = fill(doc);
    doc.props(s.mid, 1.0f, ES_BLEND_MULTIPLY);
    doc.props(s.mid, 1.0f, ES_BLEND_MULTIPLY, false);
    doc.props(s.top, 1.0f, ES_BLEND_DIFFERENCE, false);
    const Image before = doc.compose();                // S : sans le contenu du groupe
    doc.props(s.mid, 1.0f, ES_BLEND_MULTIPLY);
    doc.props(s.top, 1.0f, ES_BLEND_DIFFERENCE);
    const Image after = doc.compose();                 // A : contenu composé à pleine opacité
    const std::int32_t ids[2] = {s.mid, s.top};
    const int group = es_group_wrap(doc.e(), ids, 2);
    doc.props(group, 0.5f, ES_BLEND_PASS_THROUGH);
    const std::uint8_t k = pixel_math::floatToByte(0.5f);
    Image expected = before;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        expected[i] = static_cast<std::uint8_t>(
            std::min(255, pixel_math::mul255(after[i], k) + pixel_math::mul255(before[i], 255 - k)));
    }
    EXPECT_EQ(doc.compose(), expected);
    EXPECT_EQ(doc.stats().group_buffer_bytes, kGroupBuffer);
}

TEST(GroupCompositionTest, ClippingNeverCrossesAGroupBoundary) {
    Doc doc;
    const int base = doc.layer(rect(0, 0, 100, 128, 0x303030));
    const int clipped = doc.layer(rect(0, 0, 300, 64, 0x20C0E0));
    const Image unclipped = doc.compose();
    doc.props(clipped, 1.0f, ES_BLEND_NORMAL, true, true);
    const Image onBase = doc.compose();
    ASSERT_NE(onBase, unclipped);

    // Base dans le même groupe : même résultat qu'à plat.
    const std::int32_t both[2] = {base, clipped};
    const int group = es_group_wrap(doc.e(), both, 2);
    EXPECT_EQ(doc.compose(), onBase);
    doc.props(group, 1.0f, ES_BLEND_NORMAL);
    EXPECT_EQ(doc.compose(), onBase);

    // Premier enfant d'un groupe : pas de base, il se comporte comme un calque normal.
    ASSERT_EQ(es_group_ungroup(doc.e(), group), ES_OK);
    const int alone = es_group_wrap(doc.e(), &clipped, 1);
    EXPECT_EQ(doc.compose(), unclipped);
    ASSERT_EQ(es_group_ungroup(doc.e(), alone), ES_OK);

    // Groupe isolé comme base : alpha du contenu, avant l'opacité du groupe.
    const int baseGroup = es_group_wrap(doc.e(), &base, 1);
    doc.props(baseGroup, 1.0f, ES_BLEND_NORMAL);
    EXPECT_EQ(doc.compose(), onBase);
    doc.props(baseGroup, 0.5f, ES_BLEND_NORMAL);
    const Image half = doc.compose();
    EXPECT_EQ(pixel(half, 10, 10), pixel(onBase, 10, 10));     // le calque écrêté reste opaque dans la forme
    EXPECT_EQ(pixel(half, 200, 10), pixel(onBase, 200, 10));   // et absent hors de la forme
    EXPECT_NE(pixel(half, 10, 100), pixel(onBase, 10, 100));   // la base, elle, est à 50 %
    doc.props(baseGroup, 1.0f, ES_BLEND_NORMAL, false);
    EXPECT_EQ(pixel(doc.compose(), 10, 10), pixel(unclipped, 200, 100));   // base masquée : écrêté masqué

    // Un groupe Transmettre n'est pas une base.
    doc.props(baseGroup, 1.0f, ES_BLEND_PASS_THROUGH);
    EXPECT_EQ(doc.compose(), unclipped);
}

TEST(GroupCompositionTest, HiddenGroupsHideTheirSubtreeAndSessionHidingAcceptsGroups) {
    Doc doc;
    const Scene s = fill(doc);
    const Image full = doc.compose();
    doc.props(s.mid, 1.0f, ES_BLEND_NORMAL, false);
    const Image withoutMid = doc.compose();
    doc.props(s.mid, 1.0f, ES_BLEND_NORMAL, true);
    const int inner = es_group_wrap(doc.e(), &s.mid, 1);
    const int outer = es_group_wrap(doc.e(), &inner, 1);
    doc.props(outer, 1.0f, ES_BLEND_PASS_THROUGH, false);
    EXPECT_EQ(doc.compose(), withoutMid);
    doc.props(outer, 1.0f, ES_BLEND_PASS_THROUGH, true);
    const std::int32_t hidden = outer;
    ASSERT_EQ(es_layer_set_group_hidden(doc.e(), &hidden, 1), ES_OK);
    EXPECT_EQ(doc.compose(), withoutMid);
    ASSERT_EQ(es_layer_set_group_hidden(doc.e(), nullptr, 0), ES_OK);
    EXPECT_EQ(doc.compose(), full);
}

TEST(GroupCompositionTest, EmptySubtreeAllocatesNoBuffer) {
    Doc doc;
    fill(doc);
    const int empty = es_group_add(doc.e(), 0, -1);
    const int inner = es_group_add(doc.e(), empty, -1);
    const int blank = es_layer_add(doc.e(), 0);
    ASSERT_EQ(es_layer_reparent(doc.e(), blank, inner, -1), ES_OK);
    doc.props(empty, 0.5f, ES_BLEND_MULTIPLY);
    doc.props(inner, 0.5f, ES_BLEND_PASS_THROUGH);
    doc.compose();
    doc.screen();
    EXPECT_EQ(doc.stats().group_buffer_bytes, 0u);
}

TEST(GroupCompositionTest, BuffersArePerLevelReusedAndReleasedByTrim) {
    Doc doc;
    const Scene s = fill(doc);
    const int inner = es_group_wrap(doc.e(), &s.top, 1);
    const int outer = es_group_wrap(doc.e(), &inner, 1);
    doc.props(inner, 1.0f, ES_BLEND_NORMAL);
    doc.props(outer, 0.9f, ES_BLEND_MULTIPLY);
    const Image first = doc.compose();
    EXPECT_EQ(doc.stats().group_buffer_bytes, 2u * kGroupBuffer);
    es_trim(doc.e(), 2);
    EXPECT_EQ(doc.stats().group_buffer_bytes, 0u);
    EXPECT_EQ(doc.compose(), first);
}

TEST(GroupCompositionTest, GroupMaskActsLikeACoverageBeforeOpacity) {
    for (const int mode : {static_cast<int>(ES_BLEND_NORMAL), static_cast<int>(ES_BLEND_PASS_THROUGH)}) {
        Doc doc;
        const Scene s = fill(doc);
        doc.props(s.top, 1.0f, ES_BLEND_MULTIPLY);
        const std::int32_t ids[2] = {s.mid, s.top};
        const int group = es_group_wrap(doc.e(), ids, 2);
        doc.props(group, 1.0f, mode);
        const Image opaque = doc.compose();
        doc.props(group, 0.5f, mode);
        const Image half = doc.compose();
        doc.props(group, 1.0f, mode, false);
        const Image hidden = doc.compose();
        doc.props(group, 1.0f, mode, true);

        doc.forceGroupMask(group, pixel_math::floatToByte(0.5f), true);
        EXPECT_EQ(doc.info(group).has_mask, 1);
        EXPECT_EQ(doc.compose(), half) << "mode " << mode;
        doc.forceGroupMask(group, 0, true);
        EXPECT_EQ(doc.compose(), hidden) << "mode " << mode;
        doc.forceGroupMask(group, 0, false);
        EXPECT_EQ(doc.info(group).mask_enabled, 0);
        EXPECT_EQ(doc.compose(), opaque) << "mode " << mode;
    }
}

TEST(GroupCompositionTest, PickerThumbnailAndExportShareTheSameComposition) {
    Doc doc;
    const Scene s = fill(doc);
    const std::int32_t ids[2] = {s.mid, s.top};
    const int group = es_group_wrap(doc.e(), ids, 2);
    doc.props(s.top, 1.0f, ES_BLEND_MULTIPLY);
    doc.props(group, 0.6f, ES_BLEND_SCREEN);
    const Image band = doc.compose();
    for (const int x : {10, 120, 270}) {
        std::uint32_t argb = 0;
        ASSERT_EQ(es_pick_color(doc.e(), static_cast<float>(x), 40.f, &argb), ES_OK);
        EXPECT_EQ((argb << 8) | (argb >> 24), pixel(band, x, 40)) << x;
    }
    Image thumb(kBand);
    int w = 0;
    int h = 0;
    ASSERT_EQ(es_render_thumbnail(doc.e(), kW, thumb.data(), &w, &h), ES_OK);
    EXPECT_EQ(thumb, band);

    // Vignette du groupe : son contenu isolé, sans son opacité ni son mode.
    ASSERT_EQ(es_layer_thumbnail(doc.e(), group, kW, thumb.data(), &w, &h), ES_OK);
    EXPECT_EQ(pixel(thumb, 10, 40), 0u);
    EXPECT_EQ(pixel(thumb, 290, 40) & 0xFFu, 210u);
}

// L'écran (below / actif / above ou mode final) suit la composition de référence quand le calque actif n'est pas
// dans un groupe isolé ou partiel. Le fond opaque neutralise un écart existant sans rapport avec les groupes : à
// l'écran les modes se fondent sur du transparent (le papier vient dessous), à l'export sur le papier.
TEST(GroupCompositionTest, ScreenMatchesExportAroundTheActiveLayer) {
    Doc doc;
    ASSERT_EQ(es_fill(doc.e(), 5.f, 5.f, 0xFFE0D0C0u, 0.f, 0, 0), ES_OK);
    const Scene s = fill(doc);
    const int below = es_group_wrap(doc.e(), &s.low, 1);
    const int above = es_group_wrap(doc.e(), &s.top, 1);
    doc.props(below, 0.6f, ES_BLEND_PASS_THROUGH);
    ASSERT_EQ(es_layer_set_active(doc.e(), s.mid), ES_OK);
    for (const int mode : {static_cast<int>(ES_BLEND_NORMAL), static_cast<int>(ES_BLEND_MULTIPLY),
                           static_cast<int>(ES_BLEND_PASS_THROUGH)}) {
        for (const float opacity : {1.0f, 0.5f}) {
            doc.props(above, opacity, mode);
            EXPECT_LE(maxDifference(doc.screen(), doc.compose()), 2) << mode << " " << opacity;
        }
    }
    // Transmettre opaque autour du calque actif : équivalent à la liste plate (cas 1 de la section 3.3).
    const int holder = es_group_wrap(doc.e(), &s.mid, 1);
    ASSERT_GT(holder, 0);
    doc.props(above, 1.0f, ES_BLEND_MULTIPLY);
    EXPECT_LE(maxDifference(doc.screen(), doc.compose()), 2);

    // Un trait sur ce calque, sous des groupes en mode final.
    const es_raw_sample first{20.f, 20.f, 0.0, 1.f, -1.f, 0.f, 0.f};
    ASSERT_EQ(es_stroke_begin(doc.e(), ES_BRUSH_PEN, 8.f, 0xFF102030u, 1.f, 1u, kIdentity, &first), ES_OK);
    const es_raw_sample more[2] = {{150.f, 60.f, 16.0, 1.f, -1.f, 0.f, 0.f}, {280.f, 70.f, 32.0, 1.f, -1.f, 0.f, 0.f}};
    ASSERT_EQ(es_stroke_add(doc.e(), more, 2), ES_OK);
    ASSERT_EQ(es_stroke_end(doc.e()), ES_OK);
    const Image shown = doc.screen();
    EXPECT_LE(maxDifference(shown, doc.compose()), 2);

    // Calque actif dans un groupe isolé : affichage de repli (étape 4), mais l'export reste exact.
    doc.props(holder, 0.5f, ES_BLEND_NORMAL);
    doc.screen();
    doc.props(holder, 1.0f, ES_BLEND_PASS_THROUGH, false);
    EXPECT_LE(maxDifference(doc.screen(), doc.compose()), 2);
}

// --- API : compatibilité et limites -------------------------------------------------------------------------------

TEST(GroupApiTest, FlatLayerCallsKeepTheirMeaningNextToGroups) {
    Doc doc;
    const Scene s = fill(doc);   // ordre : 1, low, mid, top
    const int group = es_group_wrap(doc.e(), &s.mid, 1);
    EXPECT_EQ(es_layer_count(doc.e()), 4);
    EXPECT_EQ(es_node_count(doc.e()), 5);
    es_layer_info flat{};
    ASSERT_EQ(es_layer_get(doc.e(), 2, &flat), ES_OK);
    EXPECT_EQ(flat.id, s.mid);
    EXPECT_EQ(doc.ids(), (std::vector<int>{1, s.low, group, s.mid, s.top}));
    EXPECT_EQ(doc.info(group).depth, 1);
    EXPECT_EQ(doc.info(s.mid).depth, 1);
    EXPECT_EQ(doc.info(s.mid).parent_id, group);

    EXPECT_EQ(es_layer_set_active(doc.e(), group), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_layer_remove(doc.e(), group), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_layer_clear(doc.e(), group), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_layer_flip(doc.e(), group, 1), ES_ERR_UNSUPPORTED);
    EXPECT_EQ(es_layer_set_props(doc.e(), s.mid, 1.f, ES_BLEND_PASS_THROUGH, 1, 0, 0), ES_ERR_ARGUMENT);
    ASSERT_EQ(es_layer_set_props(doc.e(), group, 1.f, ES_BLEND_PASS_THROUGH, 1, 1, 1), ES_OK);
    EXPECT_EQ(doc.info(group).alpha_lock, 0);
    EXPECT_EQ(doc.info(group).clip, 0);
    ASSERT_EQ(es_layer_set_name(doc.e(), group, "Personnage"), ES_OK);
    EXPECT_STREQ(doc.info(group).name, "Personnage");
    EXPECT_EQ(doc.info(group).expanded, 1);
    ASSERT_EQ(es_group_set_expanded(doc.e(), group, 0), ES_OK);
    EXPECT_EQ(doc.info(group).expanded, 0);

    // Fusion vers le bas : seulement avec un calque frère.
    EXPECT_EQ(es_layer_merge_down(doc.e(), s.mid), ES_ERR_STATE);
    EXPECT_EQ(es_layer_merge_down(doc.e(), s.top), ES_ERR_STATE);

    // es_layer_move : rang parmi les frères, le sous-arbre suit.
    ASSERT_EQ(es_layer_move(doc.e(), group, 0), ES_OK);
    EXPECT_EQ(doc.ids(), (std::vector<int>{group, s.mid, 1, s.low, s.top}));
    EXPECT_EQ(es_layer_move(doc.e(), s.mid, 1), ES_ERR_ARGUMENT);
    // es_layer_add : rang parmi les nœuds racine.
    const int added = es_layer_add(doc.e(), 1);
    EXPECT_EQ(doc.ids(), (std::vector<int>{group, s.mid, added, 1, s.low, s.top}));

    // Duplication, import et copie de sélection restent dans le groupe de la source.
    const int copy = es_layer_duplicate(doc.e(), s.mid);
    ASSERT_GT(copy, 0);
    EXPECT_EQ(doc.info(copy).parent_id, group);
    ASSERT_EQ(es_layer_set_active(doc.e(), s.mid), ES_OK);
    const int imported = es_import_image(doc.e(), rect(0, 0, 8, 8, 0x111111).data(), kW, kH, ES_IMPORT_NORMAL);
    EXPECT_EQ(doc.info(imported).parent_id, group);
    ASSERT_EQ(es_layer_set_active(doc.e(), s.mid), ES_OK);
    const float box[8] = {50.f, 20.f, 90.f, 20.f, 90.f, 60.f, 50.f, 60.f};
    ASSERT_EQ(es_selection_lasso(doc.e(), box, 4, 0), ES_OK);
    const int before = es_node_count(doc.e());
    ASSERT_GE(es_selection_to_new_layer(doc.e(), 0), 0);
    ASSERT_EQ(es_node_count(doc.e()), before + 1);
    int inside = 0;
    for (const Node& n : doc.tree()) {
        inside += std::get<1>(n) == group ? 1 : 0;
    }
    EXPECT_EQ(inside, 4);

    const Tree saved = doc.tree();
    const Image image = doc.compose();
    doc.restart(true, 4);
    EXPECT_EQ(doc.tree(), saved);
    EXPECT_EQ(doc.info(group).expanded, 0);
    EXPECT_EQ(doc.compose(), image);
}

TEST(GroupApiTest, DepthLimitRefusesCreationButNeverOpening) {
    Doc doc(4);
    const Scene s = fill(doc);
    int parent = 0;
    int groups[4] = {};
    for (int& g : groups) {
        g = es_group_add(doc.e(), parent, -1);
        ASSERT_GT(g, 0);
        parent = g;
    }
    EXPECT_EQ(es_group_add(doc.e(), parent, -1), ES_ERR_LIMIT);
    const std::int32_t deepest = groups[3];
    EXPECT_EQ(es_group_wrap(doc.e(), &deepest, 1), ES_ERR_LIMIT);
    const int other = es_group_add(doc.e(), 0, -1);
    EXPECT_EQ(es_layer_reparent(doc.e(), other, groups[3], -1), ES_ERR_LIMIT);
    EXPECT_EQ(es_layer_reparent(doc.e(), groups[0], groups[2], -1), ES_ERR_ARGUMENT);   // cycle
    EXPECT_EQ(es_layer_reparent(doc.e(), groups[1], s.mid, -1), ES_ERR_ARGUMENT);      // parent non groupe
    EXPECT_EQ(es_layer_reparent(doc.e(), s.mid, groups[3], -1), ES_OK);                // un calque y est permis

    doc.restart(true, 8);
    const int five = es_group_add(doc.e(), groups[3], -1);
    ASSERT_GT(five, 0);
    const int six = es_group_add(doc.e(), five, -1);
    ASSERT_GT(six, 0);
    ASSERT_EQ(es_layer_reparent(doc.e(), s.top, six, -1), ES_OK);
    doc.props(six, 0.5f, ES_BLEND_MULTIPLY);
    const Image deep = doc.compose();
    const Tree saved = doc.tree();

    doc.restart(true, 4);
    EXPECT_EQ(doc.tree(), saved);
    EXPECT_EQ(doc.compose(), deep);
    EXPECT_EQ(es_group_add(doc.e(), five, -1), ES_ERR_LIMIT);
}

TEST(GroupApiTest, LayerLimitCountsLayersOnly) {
    Doc doc(4, 3);
    ASSERT_GT(es_layer_add(doc.e(), 1), 0);
    const int third = es_layer_add(doc.e(), 2);
    ASSERT_GT(third, 0);
    EXPECT_GT(es_group_add(doc.e(), 0, -1), 0);
    EXPECT_EQ(es_layer_add(doc.e(), 0), ES_ERR_LIMIT);
    EXPECT_EQ(es_layer_duplicate(doc.e(), third), ES_ERR_LIMIT);
    const Image img = rect(0, 0, 8, 8, 0x111111);
    EXPECT_EQ(es_import_image(doc.e(), img.data(), kW, kH, ES_IMPORT_NORMAL), ES_ERR_LIMIT);
    EXPECT_EQ(es_selection_to_new_layer(doc.e(), 0), ES_ERR_LIMIT);
    EXPECT_EQ(es_layer_count(doc.e()), 3);
}

// --- Historique et journal ----------------------------------------------------------------------------------------

// Arbre de départ : low, [outer : [inner : mid], top].
struct Nested {
    Scene s;
    int inner, outer;
};

Nested nest(Doc& doc) {
    Nested n{};
    n.s = fill(doc);
    n.inner = es_group_wrap(doc.e(), &n.s.mid, 1);
    const std::int32_t ids[2] = {n.inner, n.s.top};
    n.outer = es_group_wrap(doc.e(), ids, 2);
    doc.props(n.inner, 0.8f, ES_BLEND_MULTIPLY);
    doc.props(n.outer, 0.7f, ES_BLEND_NORMAL);
    return n;
}

void expectUndoRedo(Doc& doc, const std::function<void()>& operation, const char* what) {
    const Tree before = doc.tree();
    const Image imageBefore = doc.compose();
    const Image shownBefore = doc.screen();
    operation();
    const Tree after = doc.tree();
    const Image imageAfter = doc.compose();
    for (int round = 0; round < 2; ++round) {
        ASSERT_EQ(es_undo(doc.e()), 1) << what;
        EXPECT_EQ(doc.tree(), before) << what << " annuler " << round;
        EXPECT_EQ(doc.compose(), imageBefore) << what << " annuler " << round;
        EXPECT_LE(maxDifference(doc.screen(), shownBefore), 0) << what << " écran, annuler " << round;
        es_trim(doc.e(), 2);   // l'historique passé sur disque se relit
        ASSERT_EQ(es_redo(doc.e()), 1) << what;
        EXPECT_EQ(doc.tree(), after) << what << " rétablir " << round;
        EXPECT_EQ(doc.compose(), imageAfter) << what << " rétablir " << round;
    }
}

TEST(GroupHistoryTest, EveryStructuralOperationCanBeUndoneAndRedone) {
    Doc doc;
    const Nested n = nest(doc);
    expectUndoRedo(doc, [&] { ASSERT_GT(es_group_add(doc.e(), n.outer, 0), 0); }, "GroupAdd");
    expectUndoRedo(doc, [&] {
        const std::int32_t ids[2] = {1, n.outer};
        ASSERT_GT(es_group_wrap(doc.e(), ids, 2), 0);
    }, "GroupWrap");
    ASSERT_EQ(es_undo(doc.e()), 1);
    expectUndoRedo(doc, [&] { ASSERT_EQ(es_layer_reparent(doc.e(), n.inner, 0, 0), ES_OK); }, "Reparent groupe");
    ASSERT_EQ(es_undo(doc.e()), 1);
    expectUndoRedo(doc, [&] { ASSERT_EQ(es_layer_reparent(doc.e(), n.s.low, n.inner, -1), ES_OK); },
                   "Reparent calque");
    ASSERT_EQ(es_undo(doc.e()), 1);
    expectUndoRedo(doc, [&] { ASSERT_EQ(es_group_ungroup(doc.e(), n.outer), ES_OK); }, "Ungroup");
    ASSERT_EQ(es_undo(doc.e()), 1);
    expectUndoRedo(doc, [&] { ASSERT_EQ(es_group_remove(doc.e(), n.outer), ES_OK); }, "GroupRemove");
    ASSERT_EQ(es_undo(doc.e()), 1);
    expectUndoRedo(doc, [&] { ASSERT_GT(es_group_flatten(doc.e(), n.outer), 0); }, "GroupFlatten");
}

// Ranger des frères à l'intérieur d'un groupe, avec un frère non rangé qui a lui-même des enfants.
TEST(GroupHistoryTest, WrappingInsideAGroupKeepsEveryNodeExactlyOnce) {
    Doc doc;
    const Nested n = nest(doc);   // outer : [inner : mid], top
    const int extra = es_layer_add(doc.e(), 0);
    ASSERT_EQ(es_layer_reparent(doc.e(), extra, n.outer, -1), ES_OK);
    const Image image = doc.compose();
    expectUndoRedo(doc, [&] {
        const std::int32_t ids[2] = {n.s.top, extra};
        const int group = es_group_wrap(doc.e(), ids, 2);
        ASSERT_GT(group, 0);
        EXPECT_EQ(doc.ids(), (std::vector<int>{1, n.s.low, n.outer, n.inner, n.s.mid, group, n.s.top, extra}));
        EXPECT_EQ(doc.info(group).parent_id, n.outer);
        EXPECT_EQ(doc.compose(), image);
    }, "GroupWrap imbriqué");
}

TEST(GroupHistoryTest, RemoveAndFlattenMoveTheActiveLayerAndKeepTheAppearance) {
    Doc doc;
    const Nested n = nest(doc);
    ASSERT_EQ(es_layer_set_active(doc.e(), n.s.mid), ES_OK);
    const Image image = doc.compose();
    const int flat = es_group_flatten(doc.e(), n.outer);
    ASSERT_GT(flat, 0);
    EXPECT_EQ(doc.compose(), image);               // groupe isolé : apparence identique au bit près
    EXPECT_EQ(es_layer_count(doc.e()), 3);
    EXPECT_EQ(es_node_count(doc.e()), 3);
    EXPECT_EQ(doc.info(flat).opacity, 0.7f);
    EXPECT_EQ(doc.info(flat).blend_mode, ES_BLEND_NORMAL);
    EXPECT_LE(maxDifference(doc.screen(), doc.compose()), 2);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), image);

    ASSERT_EQ(es_group_remove(doc.e(), n.outer), ES_OK);
    EXPECT_EQ(es_layer_count(doc.e()), 2);
    EXPECT_LE(maxDifference(doc.screen(), doc.compose()), 2);

    const int empty = es_group_add(doc.e(), 0, -1);
    EXPECT_EQ(es_group_flatten(doc.e(), empty), ES_ERR_STATE);
    // Le groupe qui contient tous les calques ne peut pas être supprimé.
    const std::int32_t all[2] = {1, n.s.low};
    const int everything = es_group_wrap(doc.e(), all, 2);
    ASSERT_GT(everything, 0);
    EXPECT_EQ(es_group_remove(doc.e(), everything), ES_ERR_STATE);
}

TEST(GroupHistoryTest, UndoKeepsSettingsChangedSinceAndNeverRevivesARemovedLayer) {
    Doc doc;
    const Scene s = fill(doc);
    const std::int32_t ids[2] = {s.low, s.top};
    const int group = es_group_wrap(doc.e(), ids, 2);   // frères non contigus
    EXPECT_EQ(doc.ids(), (std::vector<int>{1, s.mid, group, s.low, s.top}));
    ASSERT_EQ(es_layer_set_name(doc.e(), s.top, "Ombre"), ES_OK);
    doc.props(s.low, 0.25f, ES_BLEND_DARKEN);
    ASSERT_EQ(es_undo(doc.e()), 1);   // le réglage seul
    EXPECT_EQ(doc.info(s.low).opacity, 1.f);
    EXPECT_EQ(doc.info(s.low).parent_id, group);
    ASSERT_EQ(es_undo(doc.e()), 1);   // puis le regroupement ; le nom, lui, n'est pas annulable
    EXPECT_EQ(doc.ids(), (std::vector<int>{1, s.low, s.mid, s.top}));
    EXPECT_STREQ(doc.info(s.top).name, "Ombre");

    const int holder = es_group_add(doc.e(), 0, -1);
    ASSERT_EQ(es_layer_reparent(doc.e(), s.mid, holder, -1), ES_OK);
    ASSERT_EQ(es_layer_remove(doc.e(), s.mid), ES_OK);   // suppression non annulable
    while (es_undo(doc.e()) == 1) {
        for (const int id : doc.ids()) {
            ASSERT_NE(id, s.mid);
        }
    }
}

TEST(GroupHistoryTest, JournalReplayAfterACrashGivesTheSameTreeAndPixels) {
    Doc doc;
    const Nested n = nest(doc);
    const int extra = es_group_add(doc.e(), 0, -1);
    ASSERT_EQ(es_layer_reparent(doc.e(), n.s.low, extra, -1), ES_OK);
    ASSERT_EQ(es_group_ungroup(doc.e(), n.inner), ES_OK);
    ASSERT_GT(es_group_flatten(doc.e(), extra), 0);
    ASSERT_EQ(es_group_remove(doc.e(), n.outer), ES_OK);
    ASSERT_EQ(es_undo(doc.e()), 1);
    const Tree tree = doc.tree();
    const Image image = doc.compose();
    const Image shown = doc.screen();

    doc.restart(false, 4);
    EXPECT_EQ(doc.tree(), tree);
    EXPECT_EQ(doc.compose(), image);
    EXPECT_EQ(doc.screen(), shown);
    ASSERT_EQ(es_redo(doc.e()), 1);                  // la pile de rétablissement est rejouée aussi
    EXPECT_EQ(es_layer_count(doc.e()), 2);
    ASSERT_EQ(es_undo(doc.e()), 1);
    ASSERT_EQ(es_undo(doc.e()), 1);                  // aplatissement rejoué puis annulé
    EXPECT_EQ(doc.info(n.s.low).parent_id, extra);
}

// La frise rejoue le journal dans un moteur temporaire : mêmes groupes, mêmes pixels.
TEST(GroupHistoryTest, HistoryPreviewReplaysTheGroups) {
    Doc doc;
    const Nested n = nest(doc);
    ASSERT_GT(es_group_flatten(doc.e(), n.inner), 0);
    const int steps = es_history_count(doc.e());
    ASSERT_GT(steps, 0);
    Image expected(kBand);
    Image preview(kBand);
    int w = 0;
    int h = 0;
    ASSERT_EQ(es_render_thumbnail(doc.e(), kW, expected.data(), &w, &h), ES_OK);
    ASSERT_EQ(es_history_preview(doc.e(), steps, kW, preview.data(), &w, &h), ES_OK);
    EXPECT_EQ(preview, expected);
    ASSERT_EQ(es_history_preview(doc.e(), steps - 1, kW, preview.data(), &w, &h), ES_OK);   // avant l'aplatissement
    ASSERT_EQ(es_undo(doc.e()), 1);
    ASSERT_EQ(es_render_thumbnail(doc.e(), kW, expected.data(), &w, &h), ES_OK);
    EXPECT_EQ(preview, expected);
    es_history_preview_end(doc.e());
}

// --- Duplication et fusion d'un groupe (étape 6) ------------------------------------------------------------

TEST(GroupApiTest, DuplicatingAGroupCopiesItsSubtreePixelsAndMasks) {
    Doc doc(4, 24);
    const Scene s = fill(doc);
    const int inner = es_group_wrap(doc.e(), &s.mid, 1);
    const int outer = es_group_wrap(doc.e(), &inner, 1);
    ASSERT_EQ(es_layer_set_name(doc.e(), outer, "Personnage"), ES_OK);
    ASSERT_EQ(es_layer_mask_add(doc.e(), inner, ES_MASK_HIDE_ALL), ES_OK);
    ASSERT_EQ(es_layer_mask_invert(doc.e(), inner), ES_OK);
    const Image before = doc.compose();
    const Tree tree = doc.tree();

    const int copy = es_layer_duplicate(doc.e(), outer);
    ASSERT_GT(copy, 0);
    EXPECT_EQ(es_node_count(doc.e()), 9);
    EXPECT_STREQ(doc.info(copy).name, "Personnage (copie)");
    EXPECT_EQ(doc.info(copy).parent_id, 0);
    const std::vector<int> ids = doc.ids();
    EXPECT_EQ(ids, (std::vector<int>{1, s.low, outer, inner, s.mid, copy, copy + 1, copy + 2, s.top}));
    EXPECT_EQ(doc.info(copy + 1).parent_id, copy);
    EXPECT_EQ(doc.info(copy + 2).parent_id, copy + 1);
    EXPECT_EQ(doc.info(copy + 1).has_mask, 1);
    EXPECT_EQ(doc.info(copy + 1).mask_default, 255);
    const Image doubled = doc.compose();
    EXPECT_NE(doubled, before);
    EXPECT_LE(maxDifference(doc.screen(), doubled), 2);

    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.tree(), tree);
    EXPECT_EQ(doc.compose(), before);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), doubled);
    doc.restart(false, 4);
    EXPECT_EQ(doc.compose(), doubled);
    EXPECT_EQ(doc.ids(), ids);
}

TEST(GroupTest, CopySuffixRejectsEmptyAndDefaultsToCopie) {
    Doc doc(4, 24);
    const Scene s = fill(doc);
    EXPECT_EQ(es_set_copy_suffix(doc.e(), ""), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_set_copy_suffix(doc.e(), nullptr), ES_ERR_ARGUMENT);
    const int copy = es_layer_duplicate(doc.e(), s.mid);
    ASSERT_GT(copy, 0);
    EXPECT_STREQ(doc.info(copy).name, " (copie)");
}

TEST(GroupTest, CopySuffixIsConfigurable) {
    Doc doc(4, 24);
    const Scene s = fill(doc);
    ASSERT_EQ(es_layer_set_name(doc.e(), s.mid, "Encrage"), ES_OK);
    ASSERT_EQ(es_set_copy_suffix(doc.e(), "copy"), ES_OK);
    const int copy = es_layer_duplicate(doc.e(), s.mid);
    ASSERT_GT(copy, 0);
    EXPECT_STREQ(doc.info(copy).name, "Encrage (copy)");
}

TEST(GroupApiTest, DuplicatingAGroupRespectsTheDeviceLimits) {
    Doc doc(4, 5);
    const Scene s = fill(doc);
    const std::int32_t pair[] = {s.low, s.mid};
    const int group = es_group_wrap(doc.e(), pair, 2);
    ASSERT_GT(group, 0);
    const Tree tree = doc.tree();
    EXPECT_EQ(es_layer_duplicate(doc.e(), group), ES_ERR_LIMIT);   // 4 + 2 calques > 5
    EXPECT_EQ(doc.tree(), tree);
}

TEST(GroupApiTest, MergingAGroupDownKeepsItsExactAppearance) {
    for (const int mode : {static_cast<int>(ES_BLEND_PASS_THROUGH), static_cast<int>(ES_BLEND_NORMAL),
                           static_cast<int>(ES_BLEND_MULTIPLY)}) {
        // Receveur opaque sur toute la toile : un mode non Normal fondu sur de la transparence ne pourrait pas tenir
        // dans un seul calque (limite propre à toute fusion vers le bas).
        Doc doc;
        Scene s{};
        s.low = doc.layer(rect(0, 0, 300, 128, 0xC83C28));
        s.mid = doc.layer(rect(40, 16, 280, 100, 0x2878C8, 180));
        s.top = doc.layer(rect(100, 0, 300, 90, 0x64B450, 210));
        ASSERT_EQ(es_layer_set_props(doc.e(), s.top, 1.f, ES_BLEND_MULTIPLY, 1, 0, 0), ES_OK);
        const std::int32_t pair[] = {s.mid, s.top};
        const int group = es_group_wrap(doc.e(), pair, 2);
        ASSERT_GT(group, 0);
        doc.props(group, 0.6f, mode);
        ASSERT_EQ(es_layer_set_active(doc.e(), s.mid), ES_OK);
        const Image before = doc.compose();
        const Tree tree = doc.tree();

        ASSERT_EQ(es_layer_merge_down(doc.e(), group), ES_OK) << mode;
        EXPECT_EQ(es_node_count(doc.e()), 2) << mode;
        const Image merged = doc.compose();
        EXPECT_LE(maxDifference(merged, before), 2) << mode;
        EXPECT_LE(maxDifference(doc.screen(), merged), 1) << mode;
        ASSERT_EQ(es_undo(doc.e()), 1);
        EXPECT_EQ(doc.tree(), tree) << mode;
        EXPECT_EQ(doc.compose(), before) << mode;
        ASSERT_EQ(es_redo(doc.e()), 1);
        EXPECT_EQ(doc.compose(), merged) << mode;
        doc.restart(false, 4);
        EXPECT_EQ(doc.compose(), merged) << mode;
    }
}

TEST(GroupApiTest, MergingDownRefusesAHiddenGroupOrAnAlphaLockedTarget) {
    Doc doc;
    const Scene s = fill(doc);
    const int group = es_group_wrap(doc.e(), &s.top, 1);
    doc.props(group, 1.f, ES_BLEND_NORMAL, false);
    EXPECT_EQ(es_layer_merge_down(doc.e(), group), ES_ERR_STATE);
    doc.props(group, 1.f, ES_BLEND_NORMAL, true);
    ASSERT_EQ(es_layer_set_props(doc.e(), s.mid, 1.f, ES_BLEND_NORMAL, 1, 1, 0), ES_OK);
    EXPECT_EQ(es_layer_merge_down(doc.e(), group), ES_ERR_STATE);
}

} // namespace
} // namespace esquisse
