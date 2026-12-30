// Sur un calque vectoriel, aucun réglage de la version 11 n'est journalisé : la charge utile reste celle que d'autres
// branches étendent (version 10 réservée à la gomme vectorielle). Données fabriquées.
#include <gtest/gtest.h>

#include "FxDoc.hpp"
#include "doc/journal.hpp"
#include "esquisse_engine.h"

namespace esquisse::test {
namespace {

TEST(StudioJournalTest, AVectorLayerStrokeNeverUsesTheOptionalVersion) {
    FxDoc doc;
    ASSERT_GT(es_vector_layer_add(doc.e(), 0, -1), 0);
    ASSERT_EQ(es_set_symmetry_organic(doc.e(), 1.0f), ES_OK);
    ASSERT_EQ(es_set_symmetry(doc.e(), ES_SYM_VERTICAL, 150.0f, 100.0f, 0), ES_OK);
    ASSERT_EQ(doc.stroke(ES_BRUSH_KNEADED_ERASER, 0xFF000000u, 30.0f, 100.0f, 100.0f, 16.0f, 3), ES_OK);
    const auto read = JournalReader::readFrom(doc.path() + "/journal.bin", 0);
    int begins = 0;
    for (const auto& r : read.records) {
        if (r.type != RecordType::STROKE_BEGIN) continue;
        ++begins;
        // Gomme sur calque vectoriel : coupe (v10), jamais les réglages facultatifs (v11).
        EXPECT_EQ(r.payload.at(0), kStrokeBeginVersionVectorCut);
    }
    EXPECT_EQ(begins, 1);
}

}  // namespace
}  // namespace esquisse::test
