// Calques de texte rééditables (Jalon 4/5). Aucune police n'est fournie par le dépôt : les tests de métadonnées utilisent
// un faux fichier de police (le calque reste alors vide, le moteur le prévoit) ; les tests de pixels cherchent une police
// du système (variable ESQUISSE_TEST_FONT, sinon DejaVu) et sont ignorés s'il n'y en a pas.
#include <gtest/gtest.h>

#include <sys/stat.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include "FxDoc.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

constexpr int kW = 320;
constexpr int kH = 200;

void installFont(const FxDoc& doc, const std::string& id, const std::vector<char>& bytes) {
    const std::string dir = doc.path() + "/fonts";
    ::mkdir(dir.c_str(), 0700);
    std::ofstream f(dir + "/" + id, std::ios::binary);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    ASSERT_TRUE(static_cast<bool>(f));
}

// Faux fichier de police : assez long pour être lu, illisible pour le rastériseur.
void installFakeFont(const FxDoc& doc, const std::string& id = "fake.ttf") {
    installFont(doc, id, std::vector<char>(64, 'x'));
}

// Vraie police du système, ou faux si introuvable (chaîne vide).
bool installRealFont(const FxDoc& doc, const std::string& id) {
    std::vector<std::string> candidates;
    if (const char* env = std::getenv("ESQUISSE_TEST_FONT"); env != nullptr && *env != '\0') {
        candidates.push_back(env);
    }
    candidates.push_back("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf");
    candidates.push_back("/usr/share/fonts/dejavu/DejaVuSans.ttf");
    candidates.push_back("/usr/share/fonts/TTF/DejaVuSans.ttf");
    candidates.push_back("/system/fonts/Roboto-Regular.ttf");
    for (const std::string& path : candidates) {
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in) {
            continue;
        }
        const std::streamsize size = in.tellg();
        if (size < 1024 || size > 8 * 1024 * 1024) {
            continue;
        }
        std::vector<char> bytes(static_cast<std::size_t>(size));
        in.seekg(0);
        in.read(bytes.data(), size);
        installFont(doc, id, bytes);
        return true;
    }
    return false;
}

es_text_layer_info info(const char* text, const char* font = "fake.ttf", float x = 30.0f, float y = 40.0f,
                        float px = 36.0f) {
    es_text_layer_info t{};
    t.struct_size = sizeof(t);
    t.x = x;
    t.y = y;
    t.font_px = px;
    t.angle_deg = 0.0f;
    t.argb = 0xFF204080u;
    t.align = 0;
    std::snprintf(t.font_id, sizeof(t.font_id), "%s", font);
    std::snprintf(t.utf8_text, sizeof(t.utf8_text), "%s", text);
    return t;
}

es_text_layer_info getText(es_engine* e, int id, int* rc = nullptr) {
    es_text_layer_info out{};
    out.struct_size = sizeof(out);
    const int r = es_text_layer_get(e, id, &out);
    if (rc != nullptr) {
        *rc = r;
    }
    return out;
}

::testing::AssertionResult sameText(const es_text_layer_info& a, const es_text_layer_info& b) {
    if (a.x != b.x || a.y != b.y || a.font_px != b.font_px || a.angle_deg != b.angle_deg || a.argb != b.argb ||
        a.align != b.align || std::strcmp(a.font_id, b.font_id) != 0 || std::strcmp(a.utf8_text, b.utf8_text) != 0) {
        return ::testing::AssertionFailure() << "\"" << a.utf8_text << "\" ≠ \"" << b.utf8_text << "\"";
    }
    return ::testing::AssertionSuccess();
}

std::string layerName(es_engine* e, int id) {
    const int n = es_layer_count(e);
    for (int i = 0; i < n; ++i) {
        es_layer_info li{};
        if (es_layer_get(e, i, &li) == ES_OK && li.id == id) {
            return li.name;
        }
    }
    return "<absent>";
}

// --- Métadonnées (faux fichier de police) --------------------------------------------------------------------------

TEST(TextLayerTest, AddGetAndUpdateRoundTripEveryField) {
    FxDoc doc(kW, kH);
    installFakeFont(doc);
    es_text_layer_info in = info("Bonjour\nle monde été");
    in.angle_deg = -12.5f;
    in.align = 2;
    in.argb = 0x80FF8040u;
    const int id = es_text_layer_add(doc.e(), 0, -1, &in);
    ASSERT_GT(id, 0);
    int rc = -99;
    EXPECT_TRUE(sameText(getText(doc.e(), id, &rc), in));
    EXPECT_EQ(rc, ES_OK);
    EXPECT_EQ(layerName(doc.e(), id), "Bonjour");   // nom = première ligne

    es_text_layer_info next = info("Autre texte", "fake.ttf", 100.5f, 77.25f, 20.0f);
    next.align = 1;
    ASSERT_EQ(es_text_layer_update(doc.e(), id, &next), ES_OK);
    EXPECT_TRUE(sameText(getText(doc.e(), id), next));
}

TEST(TextLayerTest, UpdateWithIdenticalValuesAddsNoHistoryStep) {
    FxDoc doc(kW, kH);
    installFakeFont(doc);
    const es_text_layer_info in = info("Texte");
    const int id = es_text_layer_add(doc.e(), 0, -1, &in);
    ASSERT_GT(id, 0);
    ASSERT_EQ(es_undo(doc.e()), 1);   // l'ajout
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_EQ(es_text_layer_update(doc.e(), id, &in), ES_OK);
    ASSERT_EQ(es_undo(doc.e()), 1);   // défait l'ajout, pas une mise à jour fantôme
    int rc = 0;
    getText(doc.e(), id, &rc);
    EXPECT_EQ(rc, ES_ERR_ARGUMENT);
}

TEST(TextLayerTest, UndoOfUpdateRestoresTheOldText) {
    FxDoc doc(kW, kH);
    installFakeFont(doc);
    const es_text_layer_info first = info("Premier");
    const int id = es_text_layer_add(doc.e(), 0, -1, &first);
    ASSERT_GT(id, 0);
    const es_text_layer_info second = info("Second", "fake.ttf", 60.0f, 90.0f, 28.0f);
    ASSERT_EQ(es_text_layer_update(doc.e(), id, &second), ES_OK);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_TRUE(sameText(getText(doc.e(), id), first));
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_TRUE(sameText(getText(doc.e(), id), second));
    ASSERT_EQ(es_undo(doc.e()), 1);
    ASSERT_EQ(es_undo(doc.e()), 1);   // l'ajout
    int rc = 0;
    getText(doc.e(), id, &rc);
    EXPECT_EQ(rc, ES_ERR_ARGUMENT);
}

TEST(TextLayerTest, MissingOrUnsafeFontIsRefusedWithIoError) {
    FxDoc doc(kW, kH);
    installFakeFont(doc);
    const int layersBefore = es_layer_count(doc.e());
    const int state = es_history_state(doc.e());

    EXPECT_EQ(es_text_layer_add(doc.e(), 0, -1, &(const es_text_layer_info&)info("a", "absente.ttf")), ES_ERR_IO);
    EXPECT_EQ(es_text_layer_add(doc.e(), 0, -1, &(const es_text_layer_info&)info("a", "../fake.ttf")), ES_ERR_IO);
    EXPECT_EQ(es_text_layer_add(doc.e(), 0, -1, &(const es_text_layer_info&)info("a", "a/b")), ES_ERR_IO);
    EXPECT_EQ(es_text_layer_add(doc.e(), 0, -1, &(const es_text_layer_info&)info("a", "")), ES_ERR_IO);
    // Fichier trop court pour être une police.
    installFont(doc, "court.ttf", std::vector<char>(4, 'x'));
    EXPECT_EQ(es_text_layer_add(doc.e(), 0, -1, &(const es_text_layer_info&)info("a", "court.ttf")), ES_ERR_IO);
    EXPECT_EQ(es_layer_count(doc.e()), layersBefore);
    EXPECT_EQ(es_history_state(doc.e()), state);

    const es_text_layer_info ok = info("ok");
    const int id = es_text_layer_add(doc.e(), 0, -1, &ok);
    ASSERT_GT(id, 0);
    EXPECT_EQ(es_text_layer_update(doc.e(), id, &(const es_text_layer_info&)info("b", "absente.ttf")), ES_ERR_IO);
    EXPECT_TRUE(sameText(getText(doc.e(), id), ok));   // la mise à jour refusée ne change rien
}

TEST(TextLayerTest, RefusesBadArgumentsAndNonTextLayers) {
    FxDoc doc(kW, kH);
    installFakeFont(doc);
    const int pixels = doc.patternLayer();
    es_text_layer_info bad = info("a");
    bad.struct_size = 8;
    EXPECT_EQ(es_text_layer_add(doc.e(), 0, -1, &bad), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_text_layer_add(doc.e(), 0, -1, nullptr), ES_ERR_ARGUMENT);
    bad = info("a");
    bad.font_px = 0.0f;
    EXPECT_EQ(es_text_layer_add(doc.e(), 0, -1, &bad), ES_ERR_ARGUMENT);
    bad.font_px = 5000.0f;
    EXPECT_EQ(es_text_layer_add(doc.e(), 0, -1, &bad), ES_ERR_ARGUMENT);
    bad = info("a");
    bad.align = 3;
    EXPECT_EQ(es_text_layer_add(doc.e(), 0, -1, &bad), ES_ERR_ARGUMENT);
    bad = info("a");
    bad.x = std::nanf("");
    EXPECT_EQ(es_text_layer_add(doc.e(), 0, -1, &bad), ES_ERR_ARGUMENT);
    bad = info("a");
    std::memset(bad.utf8_text, 'z', sizeof(bad.utf8_text));   // pas de terminateur
    EXPECT_EQ(es_text_layer_add(doc.e(), 0, -1, &bad), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_text_layer_add(doc.e(), 999, -1, &(const es_text_layer_info&)info("a")), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_text_layer_add(doc.e(), 0, 99, &(const es_text_layer_info&)info("a")), ES_ERR_ARGUMENT);

    const es_text_layer_info ok = info("a");
    EXPECT_EQ(es_text_layer_update(doc.e(), pixels, &ok), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_text_layer_update(doc.e(), 4242, &ok), ES_ERR_ARGUMENT);
    es_text_layer_info out{};
    out.struct_size = sizeof(out);
    EXPECT_EQ(es_text_layer_get(doc.e(), pixels, &out), ES_ERR_ARGUMENT);
    EXPECT_EQ(es_text_layer_get(doc.e(), 0, &out), ES_ERR_ARGUMENT);
    out.struct_size = 8;
    const int id = es_text_layer_add(doc.e(), 0, -1, &ok);
    ASSERT_GT(id, 0);
    EXPECT_EQ(es_text_layer_get(doc.e(), id, &out), ES_ERR_ARGUMENT);
}

TEST(TextLayerTest, ReplayAfterCrashAndAfterCheckpointKeepsTheMetadata) {
    FxDoc doc(kW, kH);
    installFakeFont(doc);
    const es_text_layer_info first = info("Un");
    const int id = es_text_layer_add(doc.e(), 0, -1, &first);
    ASSERT_GT(id, 0);
    const es_text_layer_info second = info("Deux\nlignes", "fake.ttf", 12.0f, 18.0f, 24.0f);
    ASSERT_EQ(es_text_layer_update(doc.e(), id, &second), ES_OK);

    doc.restart(false);
    EXPECT_TRUE(sameText(getText(doc.e(), id), second));

    const es_text_layer_info third = info("Trois", "fake.ttf", 5.0f, 6.0f, 18.0f);
    ASSERT_EQ(es_text_layer_update(doc.e(), id, &third), ES_OK);
    ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
    doc.restart(true);
    EXPECT_TRUE(sameText(getText(doc.e(), id), third));
}

// --- Pixels (police du système) ------------------------------------------------------------------------------------

TEST(TextLayerPixelsTest, TextDrawsAndUpdateUndoRestoresTextAndPixels) {
    FxDoc doc(kW, kH);
    if (!installRealFont(doc, "reelle.ttf")) {
        GTEST_SKIP() << "aucune police de test disponible (ESQUISSE_TEST_FONT)";
    }
    const FxImage blank = doc.compose();
    const es_text_layer_info first = info("Hello", "reelle.ttf", 20.0f, 30.0f, 48.0f);
    const int id = es_text_layer_add(doc.e(), 0, -1, &first);
    ASSERT_GT(id, 0);
    const FxImage withFirst = doc.compose();
    ASSERT_NE(fxHash(withFirst), fxHash(blank)) << "le texte n'a laissé aucun pixel";

    // Le texte reste dans la zone attendue : le coin opposé de la toile est intact.
    for (int y = kH - 20; y < kH; ++y) {
        for (int x = kW - 40; x < kW; ++x) {
            const std::size_t i = (static_cast<std::size_t>(y) * kW + x) * 4u;
            ASSERT_EQ(withFirst[i], blank[i]);
        }
    }

    const es_text_layer_info second = info("Bye Bye", "reelle.ttf", 40.0f, 90.0f, 30.0f);
    ASSERT_EQ(es_text_layer_update(doc.e(), id, &second), ES_OK);
    const FxImage withSecond = doc.compose();
    ASSERT_NE(fxHash(withSecond), fxHash(withFirst));
    EXPECT_TRUE(sameText(getText(doc.e(), id), second));

    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_TRUE(sameText(getText(doc.e(), id), first));
    EXPECT_EQ(doc.compose(), withFirst);
    ASSERT_EQ(es_redo(doc.e()), 1);
    EXPECT_TRUE(sameText(getText(doc.e(), id), second));
    EXPECT_EQ(doc.compose(), withSecond);
    ASSERT_EQ(es_undo(doc.e()), 1);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_EQ(doc.compose(), blank);
}

TEST(TextLayerPixelsTest, ReplayAfterCrashRebuildsTheSamePixels) {
    FxDoc doc(kW, kH);
    if (!installRealFont(doc, "reelle.ttf")) {
        GTEST_SKIP() << "aucune police de test disponible (ESQUISSE_TEST_FONT)";
    }
    const es_text_layer_info first = info("Esquisse", "reelle.ttf", 15.0f, 20.0f, 40.0f);
    const int id = es_text_layer_add(doc.e(), 0, -1, &first);
    ASSERT_GT(id, 0);
    es_text_layer_info second = info("Dessin\nhors ligne", "reelle.ttf", 160.0f, 100.0f, 26.0f);
    second.align = 1;
    second.angle_deg = 15.0f;
    ASSERT_EQ(es_text_layer_update(doc.e(), id, &second), ES_OK);
    const FxImage expected = doc.compose();
    doc.restart(false);
    EXPECT_EQ(doc.compose(), expected);
    EXPECT_TRUE(sameText(getText(doc.e(), id), second));
}

TEST(TextLayerPixelsTest, CanvasOperationsKeepPixelsButEndEditability) {
    FxDoc doc(kW, kH);
    if (!installRealFont(doc, "reelle.ttf")) {
        GTEST_SKIP() << "aucune police de test disponible (ESQUISSE_TEST_FONT)";
    }
    const es_text_layer_info in = info("Rogner", "reelle.ttf", 20.0f, 30.0f, 48.0f);
    const int id = es_text_layer_add(doc.e(), 0, -1, &in);
    ASSERT_GT(id, 0);
    ASSERT_EQ(es_canvas_transform(doc.e(), 0), ES_OK);   // miroir horizontal
    int rc = 0;
    getText(doc.e(), id, &rc);
    EXPECT_EQ(rc, ES_ERR_ARGUMENT);   // les pixels ne correspondent plus au texte d'origine
    const es_text_layer_info again = info("Autre", "reelle.ttf");
    EXPECT_EQ(es_text_layer_update(doc.e(), id, &again), ES_ERR_ARGUMENT);
}

// Annuler l'opération de toile rend le calque de texte modifiable (en mémoire : l'historique relu de state.bin ne porte pas
// les métadonnées) ; la rétablir le fige de nouveau.
TEST(TextLayerTest, UndoOfACanvasOperationRestoresTheTextMetadata) {
    FxDoc doc(kW, kH);
    installFakeFont(doc);
    const es_text_layer_info in = info("Rogner");
    const int id = es_text_layer_add(doc.e(), 0, -1, &in);
    ASSERT_GT(id, 0);
    ASSERT_EQ(es_canvas_transform(doc.e(), 0), ES_OK);
    int rc = 0;
    getText(doc.e(), id, &rc);
    EXPECT_EQ(rc, ES_ERR_ARGUMENT);
    ASSERT_EQ(es_undo(doc.e()), 1);
    EXPECT_TRUE(sameText(getText(doc.e(), id, &rc), in));
    EXPECT_EQ(rc, ES_OK);
    ASSERT_EQ(es_redo(doc.e()), 1);
    getText(doc.e(), id, &rc);
    EXPECT_EQ(rc, ES_ERR_ARGUMENT);
}

// Un identifiant de calque annulé avant l'instantané ne doit pas être réattribué après la réouverture.
TEST(TextLayerTest, LayerIdsOfUndoneLayersAreNotReusedAfterCleanReopen) {
    FxDoc doc(kW, kH);
    installFakeFont(doc);
    const es_text_layer_info in = info("Un");
    const int first = es_text_layer_add(doc.e(), 0, -1, &in);
    ASSERT_GT(first, 0);
    ASSERT_EQ(es_undo(doc.e()), 1);
    ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);
    doc.restart(true);
    installFakeFont(doc);
    const int second = es_text_layer_add(doc.e(), 0, -1, &in);
    ASSERT_GT(second, 0);
    EXPECT_NE(second, first);
}

TEST(TextLayerPixelsTest, ForkedDocumentKeepsItsFontAndPixels) {
    FxDoc doc(kW, kH);
    if (!installRealFont(doc, "reelle.ttf")) {
        GTEST_SKIP() << "aucune police de test disponible (ESQUISSE_TEST_FONT)";
    }
    const es_text_layer_info in = info("Variante", "reelle.ttf", 20.0f, 30.0f, 48.0f);
    ASSERT_GT(es_text_layer_add(doc.e(), 0, -1, &in), 0);
    const FxImage expected = doc.compose();
    EXPECT_EQ(es_history_count(doc.e()), 1);

    const std::string fork = doc.path() + "/variante";
    ASSERT_EQ(es_history_fork(doc.e(), es_history_count(doc.e()), fork.c_str()), ES_OK);
    EXPECT_TRUE(static_cast<bool>(std::ifstream(fork + "/fonts/reelle.ttf")));

    ASSERT_EQ(es_doc_close(doc.e()), ES_OK);
    ASSERT_EQ(es_doc_open(doc.e(), fork.c_str()), ES_OK);
    EXPECT_EQ(doc.compose(), expected);
}

TEST(TextLayerTest, CheckpointAndUndoOfCanvasOperationRestoresTextMetadata) {
    for (const bool cleanClose : {true, false}) {
        FxDoc doc(kW, kH);
        installFakeFont(doc);
        const es_text_layer_info in = info("Rogner et annuler");
        const int id = es_text_layer_add(doc.e(), 0, -1, &in);
        ASSERT_GT(id, 0);
        ASSERT_EQ(es_canvas_crop(doc.e(), 10, 10, 180, 140), ES_OK);
        ASSERT_EQ(es_doc_checkpoint(doc.e()), ES_OK);

        doc.restart(cleanClose);
        installFakeFont(doc);

        int rc = 0;
        getText(doc.e(), id, &rc);
        EXPECT_EQ(rc, ES_ERR_ARGUMENT);

        ASSERT_EQ(es_undo(doc.e()), 1);
        const es_text_layer_info restored = getText(doc.e(), id, &rc);
        EXPECT_EQ(rc, ES_OK);
        EXPECT_TRUE(sameText(restored, in));
    }
}

} // namespace
} // namespace esquisse::test
