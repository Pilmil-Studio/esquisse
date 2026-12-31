// Espacement des lettres d'un calque texte (issue #51) : octets du journal et de state.bin inchangés sans espacement.
#include <gtest/gtest.h>

#include <sys/stat.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "FxDoc.hpp"
#include "core/RecordCodec.hpp"
#include "doc/crc32.hpp"
#include "doc/doc_state.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

constexpr int kW = 320;
constexpr int kH = 120;

// Police livrée avec l'appli : le test ne dépend pas des polices de la machine.
void installFont(const FxDoc& doc) {
    namespace fs = std::filesystem;
    const fs::path source = fs::path(__FILE__).parent_path() / "../../../app/src/main/assets/fonts/mono.ttf";
    fs::create_directories(fs::path(doc.path()) / "fonts");
    fs::copy_file(source, fs::path(doc.path()) / "fonts" / "mono.ttf");
}

es_text_layer_info textInfo(float spacing) {
    es_text_layer_info t{};
    t.struct_size = sizeof(t);
    t.x = 10.0f;
    t.y = 20.0f;
    t.font_px = 32.0f;
    t.argb = 0xFF000000u;
    std::snprintf(t.font_id, sizeof(t.font_id), "mono.ttf");
    std::snprintf(t.utf8_text, sizeof(t.utf8_text), "IIII");
    t.letter_spacing = spacing;
    return t;
}

float spacingOf(es_engine* e, int id) {
    es_text_layer_info out{};
    out.struct_size = sizeof(out);
    EXPECT_EQ(es_text_layer_get(e, id, &out), ES_OK);
    return out.letter_spacing;
}

int rightmostInk(const FxImage& image, const FxImage& blank) {
    int right = -1;
    for (std::size_t i = 0; i < image.size(); i += 4) {
        if (image[i] != blank[i]) {
            right = std::max(right, static_cast<int>((i / 4) % kW));
        }
    }
    return right;
}

TEST(TextSpacingTest, RecordOnlyCarriesSpacingWhenItDiffersFromZero) {
    TextLayerRecord rec{};
    rec.op = 1;
    rec.layerId = 2;
    rec.fontId = "mono.ttf";
    rec.utf8Text = "ab";
    const std::vector<std::uint8_t> plain = encodeTextLayer(rec);
    // version, op, 3 u32, 4 f32, 2 u32, deux chaînes précédées de leur longueur : le format d'avant.
    EXPECT_EQ(plain.size(), 2u + 12u + 16u + 8u + 4u + 8u + 4u + 2u);

    rec.letterSpacing = 0.25f;
    const std::vector<std::uint8_t> spaced = encodeTextLayer(rec);
    ASSERT_EQ(spaced.size(), plain.size() + 4u);
    EXPECT_TRUE(std::equal(plain.begin(), plain.end(), spaced.begin()));

    TextLayerRecord back{};
    ASSERT_TRUE(decodeTextLayer(spaced, back));
    EXPECT_EQ(back.letterSpacing, 0.25f);
    ASSERT_TRUE(decodeTextLayer(plain, back));
    EXPECT_EQ(back.letterSpacing, 0.0f);

    std::vector<std::uint8_t> trailing = spaced;
    trailing.push_back(0);
    EXPECT_FALSE(decodeTextLayer(trailing, back));
    rec.letterSpacing = 50.0f;
    EXPECT_FALSE(decodeTextLayer(encodeTextLayer(rec), back));
}

TEST(TextSpacingTest, SpacingWidensTheTextAndSurvivesUndoReplayAndCheckpoint) {
    FxDoc doc(kW, kH);
    installFont(doc);
    const FxImage blank = doc.compose();
    const es_text_layer_info tight = textInfo(0.0f);
    const int id = es_text_layer_add(doc.e(), 0, -1, &tight);
    ASSERT_GT(id, 0);
    const FxImage withTight = doc.compose();
    const es_text_layer_info wide = textInfo(0.5f);
    ASSERT_EQ(es_text_layer_update(doc.e(), id, &wide), ES_OK);
    const FxImage withWide = doc.compose();
    // Trois intervalles d'un demi-cadratin de 32 px.
    EXPECT_NEAR(rightmostInk(withWide, blank) - rightmostInk(withTight, blank), 48, 1);

    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(spacingOf(doc.e(), id), 0.0f);
    EXPECT_EQ(doc.compose(), withTight);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(spacingOf(doc.e(), id), 0.5f);

    doc.restart(false);
    EXPECT_EQ(spacingOf(doc.e(), id), 0.5f);
    EXPECT_EQ(doc.compose(), withWide);
    ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
    doc.restart(true);
    EXPECT_EQ(spacingOf(doc.e(), id), 0.5f);
}

TEST(TextSpacingTest, RefusesSpacingOutOfRange) {
    FxDoc doc(kW, kH);
    installFont(doc);
    for (const float bad : {-1.0f, 5.0f, 0.0f / 0.0f}) {
        const es_text_layer_info t = textInfo(bad);
        EXPECT_EQ(es_text_layer_add(doc.e(), 0, -1, &t), ES_ERR_ARGUMENT);
    }
}

DocState textState(float spacing, bool inHistory) {
    DocState state;
    state.canvas_width = 640;
    state.canvas_height = 480;
    LayerState layer;
    layer.id = 1;
    layer.has_text = true;
    layer.text.font_id = "mono.ttf";
    layer.text.utf8_text = "ab";
    layer.text.letter_spacing = inHistory ? 0.0f : spacing;
    state.layers.push_back(layer);
    if (inHistory) {
        UndoEntryIndex entry;
        TextLayerMeta meta = layer.text;
        meta.letter_spacing = spacing;
        entry.canvas_text_metas.emplace_back(1u, meta);
        state.undo_history.push_back(entry);
    }
    return state;
}

TEST(TextSpacingTest, StateVersionThirteenOnlyWithSpacing) {
    for (const bool inHistory : {false, true}) {
        const DocState plain = textState(0.0f, inHistory);
        const std::vector<std::uint8_t> before = serializeDocState(plain);
        EXPECT_LE(before[0], kDocStateVersionWithSheetLinks);

        const DocState spaced = textState(-0.1f, inHistory);
        const std::vector<std::uint8_t> bytes = serializeDocState(spaced);
        ASSERT_EQ(bytes[0], kDocStateVersionWithTextSpacing);
        EXPECT_EQ(bytes[0], 13);
        DocState back;
        ASSERT_EQ(deserializeDocState(bytes.data(), bytes.size(), back), DocStatus::Ok);
        EXPECT_EQ(back, spaced);
        DocState old;
        EXPECT_EQ(deserializeDocState(bytes.data(), bytes.size(), old, kDocStateVersionWithSheetLinks),
                  DocStatus::UnsupportedVersion);
    }
}

TEST(TextSpacingTest, StateRefusesSpacingTheJournalWouldRefuse) {
    for (const bool inHistory : {false, true}) {
        for (const float bad : {3.0f, -0.5f}) {
            const std::vector<std::uint8_t> bytes = serializeDocState(textState(bad, inHistory));
            DocState back;
            EXPECT_EQ(deserializeDocState(bytes.data(), bytes.size(), back), DocStatus::Corrupted);
        }
    }
}

}  // namespace
}  // namespace esquisse::test
