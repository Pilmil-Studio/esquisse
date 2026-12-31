#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

#include "../doc/test_temp_dir.hpp"
#include "core/JournalVectorPaths.hpp"
#include "core/RecordCodec.hpp"
#include "doc/journal.hpp"
#include "esquisse_engine.h"
#include "render_cpu/CpuRenderBackend.hpp"

namespace esquisse {
namespace {

class JournalVectorPathsTest : public testing::Test {
protected:
    void SetUp() override { source.id = 1; }

    template <typename WriteRecords>
    void write(WriteRecords writeRecords) {
        JournalWriter writer;
        ASSERT_EQ(writer.open(dir.file("journal.bin")), DocStatus::Ok);
        writeRecords(writer);
    }

    void record(JournalWriter& writer, RecordType type, const std::vector<std::uint8_t>& payload) {
        ASSERT_EQ(writer.append(type, ++seq, payload), DocStatus::Ok);
    }

    void genesis(JournalWriter& writer, GenesisMode mode = GenesisMode::Blank) {
        ProvenanceGenesisPayload p;
        p.mode = mode;
        p.canvasW = 128;
        p.canvasH = 128;
        record(writer, RecordType::PROVENANCE_GENESIS, encodeProvenanceGenesis(p));
    }

    StrokeBeginPayload pen() const {
        StrokeBeginPayload p;
        p.layerId = source.id;
        p.preset = ES_BRUSH_PEN;
        p.params = presetParams(BrushPreset::Pen);
        p.params.baseRadius = 4;
        return p;
    }

    void stroke(JournalWriter& writer, const StrokeBeginPayload& p,
                RecordType finish = RecordType::STROKE_END, std::size_t count = 2) {
        record(writer, RecordType::STROKE_BEGIN, encodeStrokeBegin(p));
        std::vector<StrokeSample> samples;
        samples.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            samples.push_back(StrokeSample{10.0f + i, 20.0f, static_cast<float>(i), 0.7f, 0.0f, 0.0f});
        }
        record(writer, RecordType::STROKE_SAMPLES, encodeStrokeSamples(samples));
        record(writer, finish, encodeEmptyRecordPayload());
    }

    void expectRefused(int expected) {
        VectorLayerData out;
        out.next_path_id = 42;
        EXPECT_EQ(reconstructJournalVectorLayer(dir.path(), seq, source, out), expected);
        EXPECT_EQ(out.next_path_id, 42u);
        EXPECT_TRUE(out.paths.empty());
    }

    test::TempDir dir;
    LayerState source;
    std::uint64_t seq = 0;
};

TEST_F(JournalVectorPathsTest, RealPenStrokeAfterCheckpointAndReopen) {
    es_config cfg{32u * 1024u * 1024u, 128u, 128u, 1.0f};
    CpuRenderBackend cpu;
    std::unique_ptr<es_engine, decltype(&es_engine_destroy)> engine(es_engine_create(&cfg, &cpu), &es_engine_destroy);
    ASSERT_EQ(es_doc_open(engine.get(), dir.path().c_str()), ES_OK);
    ASSERT_EQ(es_gl_init(engine.get()), ES_OK);
    const float identity[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    const es_raw_sample a{20, 40, 0.0, 0.5f, -1.0f, 0.0f, 0.0f};
    const es_raw_sample b{60, 90, 50.0, 0.5f, -1.0f, 0.0f, 0.0f};
    ASSERT_EQ(es_stroke_begin(engine.get(), ES_BRUSH_PEN, 5, 0xFF112233u, 1, 7ull, identity, &a), ES_OK);
    ASSERT_EQ(es_stroke_add(engine.get(), &b, 1), ES_OK);
    ASSERT_EQ(es_stroke_end(engine.get()), ES_OK);
    ASSERT_EQ(es_doc_close(engine.get()), ES_OK);
    ASSERT_EQ(es_doc_open(engine.get(), dir.path().c_str()), ES_OK);
    ASSERT_EQ(JournalReader::forEach(dir.file("journal.bin"), [&](const JournalRecord& r) { seq = r.seq; }).status, DocStatus::Ok);
    VectorLayerData out;
    ASSERT_EQ(reconstructJournalVectorLayer(dir.path(), seq, source, out), ES_OK);
    ASSERT_EQ(out.paths.size(), 1u);
    EXPECT_EQ(out.paths[0].stroke_argb, 0xFF112233u);
    EXPECT_EQ(out.paths[0].id, 1u);
    EXPECT_EQ(out.next_path_id, 2u);
    ASSERT_EQ(es_doc_close(engine.get()), ES_OK);
}

TEST_F(JournalVectorPathsTest, OneLayerWithSymmetryAndCancelledEraser) {
    write([&](JournalWriter& w) {
        genesis(w);
        auto p = pen();
        p.preset = ES_BRUSH_ERASER;
        stroke(w, p, RecordType::STROKE_CANCEL);
        p = pen();
        p.symmetryMode = ES_SYM_VERTICAL;
        p.symmetryCx = 50;
        stroke(w, p);
        p.layerId = 2;
        p.preset = ES_BRUSH_CLONE;
        stroke(w, p);
        FillPayload fill;
        fill.layerId = 2;
        record(w, RecordType::FILL, encodeFill(fill));
    });
    VectorLayerData out;
    ASSERT_EQ(reconstructJournalVectorLayer(dir.path(), seq, source, out), ES_OK);
    ASSERT_EQ(out.paths.size(), 2u);
    EXPECT_FLOAT_EQ(out.paths[0].nodes.front().x, 10.0f);
    EXPECT_FLOAT_EQ(out.paths[1].nodes.front().x, 90.0f);
    EXPECT_EQ(out.paths[1].id, 2u);
    EXPECT_EQ(out.next_path_id, 3u);
}

TEST_F(JournalVectorPathsTest, ExplicitlyAddedLayerInLegacyJournal) {
    source.id = 19;
    write([&](JournalWriter& w) {
        LayerOpPayload add;
        add.layerId = source.id;
        record(w, RecordType::LAYER_OP, encodeLayerOp(add));
        stroke(w, pen());
    });
    VectorLayerData out;
    EXPECT_EQ(reconstructJournalVectorLayer(dir.path(), seq, source, out), ES_OK);
}

TEST_F(JournalVectorPathsTest, DestructiveOperationsAreRejected) {
    write([&](JournalWriter& w) {
        genesis(w);
        stroke(w, pen());
        LayerExtraRecord merge{1, 2};
        record(w, RecordType::LAYER_EXTRA, encodeLayerExtra(merge));
    });
    expectRefused(ES_ERR_UNSUPPORTED);
}

TEST_F(JournalVectorPathsTest, UndoIsRejected) {
    write([&](JournalWriter& w) {
        genesis(w);
        stroke(w, pen());
        record(w, RecordType::UNDO, encodeEmptyRecordPayload());
    });
    expectRefused(ES_ERR_UNSUPPORTED);
}

TEST_F(JournalVectorPathsTest, RedoAloneIsRejected) {
    write([&](JournalWriter& w) {
        genesis(w);
        stroke(w, pen());
        record(w, RecordType::REDO, encodeEmptyRecordPayload());
    });
    expectRefused(ES_ERR_UNSUPPORTED);
}

TEST_F(JournalVectorPathsTest, CompletedEraserIsRejected) {
    write([&](JournalWriter& w) {
        genesis(w);
        auto p = pen();
        p.params.erase = true;
        stroke(w, p);
    });
    expectRefused(ES_ERR_UNSUPPORTED);
}

TEST_F(JournalVectorPathsTest, ClearOnSourceIsRejected) {
    write([&](JournalWriter& w) {
        genesis(w);
        stroke(w, pen());
        LayerExtraRecord clear{2, source.id};
        record(w, RecordType::LAYER_EXTRA, encodeLayerExtra(clear));
    });
    expectRefused(ES_ERR_UNSUPPORTED);
}

TEST_F(JournalVectorPathsTest, ExcessiveSpacingIsRejected) {
    write([&](JournalWriter& w) {
        genesis(w);
        auto p = pen();
        p.params.spacingRatio = 4.0f;
        stroke(w, p);
    });
    expectRefused(ES_ERR_UNSUPPORTED);
}

TEST_F(JournalVectorPathsTest, LowHardnessIsRejected) {
    write([&](JournalWriter& w) {
        genesis(w);
        auto p = pen();
        p.params.hardness = 0.0f;
        stroke(w, p);
    });
    expectRefused(ES_ERR_UNSUPPORTED);
}

TEST_F(JournalVectorPathsTest, MarkerLowPressurePreservesMinRadius) {
    write([&](JournalWriter& w) {
        genesis(w);
        StrokeBeginPayload m = pen();
        m.preset = ES_BRUSH_MARKER;
        m.params = presetParams(BrushPreset::Marker);
        m.params.baseRadius = 8.0f;
        std::vector<StrokeSample> samples;
        for (std::size_t i = 0; i < 6; ++i) {
            samples.push_back(StrokeSample{10.0f + static_cast<float>(i) * 4.0f, 20.0f,
                                           static_cast<float>(i), 0.2f, 0.0f, 0.0f});
        }
        record(w, RecordType::STROKE_BEGIN, encodeStrokeBegin(m));
        record(w, RecordType::STROKE_SAMPLES, encodeStrokeSamples(samples));
        record(w, RecordType::STROKE_END, encodeEmptyRecordPayload());
    });
    VectorLayerData out;
    ASSERT_EQ(reconstructJournalVectorLayer(dir.path(), seq, source, out), ES_OK);
    ASSERT_EQ(out.paths.size(), 1u);
    ASSERT_FALSE(out.paths[0].nodes.empty());
    EXPECT_NEAR(out.paths[0].nodes.front().width, 12.8f, 0.1f);
}

TEST_F(JournalVectorPathsTest, CustomBitmapTipIsRejected) {
    write([&](JournalWriter& w) {
        genesis(w);
        auto p = pen();
        p.params.bitmapTipId = 3;
        stroke(w, p);
    });
    expectRefused(ES_ERR_UNSUPPORTED);
}

TEST_F(JournalVectorPathsTest, TileableStrokeIsRejected) {
    write([&](JournalWriter& w) {
        genesis(w);
        auto p = pen();
        p.tileableMode = 1;
        stroke(w, p);
    });
    expectRefused(ES_ERR_UNSUPPORTED);
}

TEST_F(JournalVectorPathsTest, RemainderOfCompactedJournalIsRejected) {
    seq = 5;
    write([&](JournalWriter& w) { stroke(w, pen()); });
    expectRefused(ES_ERR_UNSUPPORTED);
}

TEST_F(JournalVectorPathsTest, ImportedBaseWithOnlyLaterStrokesIsRejected) {
    write([&](JournalWriter& w) {
        genesis(w, GenesisMode::ImportedOra);
        stroke(w, pen());
    });
    expectRefused(ES_ERR_UNSUPPORTED);
}

TEST_F(JournalVectorPathsTest, MissingTailOrIncompleteStrokeIsRejected) {
    write([&](JournalWriter& w) {
        genesis(w);
        stroke(w, pen());
    });
    ++seq;
    expectRefused(ES_ERR_UNSUPPORTED);
    --seq;
    write([&](JournalWriter& w) {
        record(w, RecordType::STROKE_BEGIN, encodeStrokeBegin(pen()));
    });
    expectRefused(ES_ERR_UNSUPPORTED);
}

TEST_F(JournalVectorPathsTest, TruncatedFrameIsRejected) {
    write([&](JournalWriter& w) {
        genesis(w);
        stroke(w, pen());
    });
    std::ofstream(dir.file("journal.bin"), std::ios::app).put('A');
    expectRefused(ES_ERR_CORRUPTED);
}

TEST_F(JournalVectorPathsTest, OversizeSamplesAndFileAreRejected) {
    write([&](JournalWriter& w) {
        genesis(w);
        stroke(w, pen(), RecordType::STROKE_END, 2049u);
    });
    expectRefused(ES_ERR_LIMIT);
    std::filesystem::resize_file(dir.file("journal.bin"), 8u * 1024u * 1024u + 1u);
    expectRefused(ES_ERR_LIMIT);
}

TEST_F(JournalVectorPathsTest, RadialExpansionIsBounded) {
    write([&](JournalWriter& w) {
        genesis(w);
        auto p = pen();
        p.symmetryMode = ES_SYM_RADIAL;
        p.symmetryRadialCount = 16;
        for (int i = 0; i < 513; ++i) stroke(w, p);
    });
    expectRefused(ES_ERR_LIMIT);
}

TEST_F(JournalVectorPathsTest, TotalSamplesAreBoundedAcrossStrokes) {
    write([&](JournalWriter& w) {
        genesis(w);
        for (int i = 0; i < 17; ++i) stroke(w, pen(), RecordType::STROKE_END, 2048u);
    });
    expectRefused(ES_ERR_LIMIT);
}

TEST_F(JournalVectorPathsTest, TotalNodesAreBoundedAfterSymmetry) {
    write([&](JournalWriter& w) {
        genesis(w);
        auto p = pen();
        p.symmetryMode = ES_SYM_RADIAL;
        p.symmetryRadialCount = 16;
        std::vector<StrokeSample> samples;
        for (int i = 0; i < 160; ++i) {
            samples.push_back(StrokeSample{10.0f + i * 2.0f, 20.0f + (i % 2) * 10.0f,
                                           static_cast<float>(i), 0.7f, 0.0f, 0.0f});
        }
        for (int i = 0; i < 13; ++i) {
            record(w, RecordType::STROKE_BEGIN, encodeStrokeBegin(p));
            record(w, RecordType::STROKE_SAMPLES, encodeStrokeSamples(samples));
            record(w, RecordType::STROKE_END, encodeEmptyRecordPayload());
        }
    });
    expectRefused(ES_ERR_LIMIT);
}

} // namespace
} // namespace esquisse
