#include "doc/crc32.hpp"
#include "doc/doc_state.hpp"
#include "doc/posix_io.hpp"
#include "doc/tile_pack.hpp"
#include "test_temp_dir.hpp"

#include <cstdint>
#include <fcntl.h>
#include <gtest/gtest.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace esquisse {
namespace {

std::vector<std::uint8_t> makeBlock(std::uint8_t seed, std::size_t len) {
    std::vector<std::uint8_t> out(len);
    for (std::size_t i = 0; i < len; ++i) {
        out[i] = static_cast<std::uint8_t>((seed + i * 13) & 0xFFu);
    }
    return out;
}

TEST(TilePackTest, PutGetAppendAndCorruptionDetection) {
    test::TempDir dir;
    const std::string pack_path = dir.file("tiles.pack");

    const std::vector<std::uint8_t> b1 = makeBlock(1, 128);
    const std::vector<std::uint8_t> b2; // bloc vide autorisé
    const std::vector<std::uint8_t> b3 = makeBlock(99, 4096);

    ColdHandle h1 = 0;
    ColdHandle h2 = 0;
    ColdHandle h3 = 0;

    {
        TilePack pack;
        ASSERT_EQ(pack.open(pack_path), DocStatus::Ok);
        ColdStorage& storage = pack;
        h1 = storage.put(makeTileKey(1, 2, 3), b1);
        h2 = storage.put(makeTileKey(1, 2, 4), b2);
        ASSERT_EQ(pack.flush(), DocStatus::Ok);
    }

    {
        // Réouverture en mode ajout : l'ancien contenu reste intact.
        TilePack pack;
        ASSERT_EQ(pack.open(pack_path), DocStatus::Ok);
        h3 = pack.put(makeTileKey(2, 0, 1), b3);
        ASSERT_EQ(pack.flush(), DocStatus::Ok);

        std::vector<std::uint8_t> read_back;
        EXPECT_TRUE(pack.get(h1, read_back));
        EXPECT_EQ(read_back, b1);

        EXPECT_TRUE(pack.get(h2, read_back));
        EXPECT_EQ(read_back, b2);

        EXPECT_TRUE(pack.get(h3, read_back));
        EXPECT_EQ(read_back, b3);

        // Handle invalide hors fichier.
        EXPECT_FALSE(pack.get(pack.fileSize() + 8, read_back));
    }

    // Corrompt un octet du premier bloc et vérifie que get renvoie false.
    const int fd = ::open(pack_path.c_str(), O_RDWR);
    ASSERT_GE(fd, 0);
    std::uint8_t byte = 0;
    ASSERT_EQ(::pread(fd, &byte, 1, static_cast<off_t>(h1 + TilePack::kHeaderSize + 10)), 1);
    byte ^= 0xFFu;
    ASSERT_EQ(::pwrite(fd, &byte, 1, static_cast<off_t>(h1 + TilePack::kHeaderSize + 10)), 1);
    ::close(fd);

    TilePack pack;
    ASSERT_EQ(pack.open(pack_path), DocStatus::Ok);
    std::vector<std::uint8_t> out = {42};
    EXPECT_FALSE(pack.get(h1, out));
    EXPECT_EQ(out, std::vector<std::uint8_t>({42}));
    EXPECT_TRUE(pack.get(h3, out));
    EXPECT_EQ(out, b3);
}

TEST(DocStateTest, RoundTripsRasterLinksAndRejectsBrokenReferences) {
    DocState state;
    state.canvas_width = 256;
    state.canvas_height = 256;
    state.pack_filename = "tiles.pack";
    LayerState source;
    source.id = 1;
    LayerState linked;
    linked.id = 2;
    linked.order = 1;
    linked.linked_raster_id = source.id;
    state.layers = {source, linked};

    auto bytes = serializeDocState(state);
    DocState decoded;
    ASSERT_EQ(deserializeDocState(bytes.data(), bytes.size(), decoded), DocStatus::Ok);
    EXPECT_EQ(decoded.layers, state.layers);

    state.layers[1].linked_raster_id = 3;
    bytes = serializeDocState(state);
    EXPECT_EQ(deserializeDocState(bytes.data(), bytes.size(), decoded), DocStatus::Corrupted);

    state.layers[0].linked_raster_id = 2;
    state.layers[1].linked_raster_id = 1;
    bytes = serializeDocState(state);
    EXPECT_EQ(deserializeDocState(bytes.data(), bytes.size(), decoded), DocStatus::Corrupted);
}

TEST(DocStateTest, RoundTripsRasterAffineAndRejectsSingularMatrices) {
    DocState state;
    state.canvas_width = 256;
    state.canvas_height = 256;
    state.pack_filename = "tiles.pack";
    LayerState layer;
    layer.id = 1;
    layer.has_raster_affine = true;
    layer.raster_affine = {0.f, 1.f, -1.f, 0.f, 120.f, 8.f};
    state.layers.push_back(layer);

    auto bytes = serializeDocState(state);
    DocState decoded;
    ASSERT_EQ(deserializeDocState(bytes.data(), bytes.size(), decoded), DocStatus::Ok);
    EXPECT_EQ(decoded.layers, state.layers);
    EXPECT_EQ(
        deserializeDocState(bytes.data(), bytes.size(), decoded, kDocStateVersionWithVector),
        DocStatus::UnsupportedVersion
    );

    state.layers[0].raster_affine.fill(0.f);
    bytes = serializeDocState(state);
    EXPECT_EQ(deserializeDocState(bytes.data(), bytes.size(), decoded), DocStatus::Corrupted);
}

TEST(DocStateTest, FullRoundTripAndInvalidCrcRejected) {
    test::TempDir dir;

    // Écrit quelques entrées dans undo.pack pour vérifier la cohérence complète.
    TilePack undo_pack;
    ASSERT_EQ(undo_pack.open(dir.file("undo.pack")), DocStatus::Ok);
    const ColdHandle u1 = undo_pack.put(makeTileKey(0, 1, 1), makeBlock(7, 64));
    const ColdHandle u2 = undo_pack.put(makeTileKey(0, 1, 2), makeBlock(8, 32));
    ASSERT_EQ(undo_pack.flush(), DocStatus::Ok);

    DocState expected;
    expected.canvas_width = 2048;
    expected.canvas_height = 1536;
    expected.seq = 123456789ull;
    expected.pack_filename = "tiles.pack";
    expected.layers = {
        LayerState{1, 0, 1.0f, 0, true, false, false, "Fond"},
        LayerState{2, 1, 0.75f, 3, true, true, false, "Encrage"},
        LayerState{5, 2, 0.25f, 1, false, false, true, "Ombre portée"},
    };
    expected.tile_index[makeTileKey(1, 0, 0)] = 0;
    expected.tile_index[makeTileKey(2, 4, 7)] = 512;
    expected.undo_history = {
        UndoEntryIndex{{UndoTileRef{makeTileKey(0, 1, 1), u1}, UndoTileRef{makeTileKey(0, 1, 2), u2}}},
        UndoEntryIndex{{UndoTileRef{makeTileKey(0, 1, 1), u1}}},
    };

    ASSERT_EQ(saveDocStateAtomic(dir.path(), expected), DocStatus::Ok);

    DocState loaded;
    ASSERT_EQ(loadDocState(dir.path(), loaded), DocStatus::Ok);
    EXPECT_EQ(loaded, expected);

    // Corrompt un octet de state.bin : doit renvoyer Corrupted sans planter.
    const std::string state_path = dir.file(kStateFileName);
    struct stat st {};
    ASSERT_EQ(::stat(state_path.c_str(), &st), 0);
    ASSERT_GT(st.st_size, 10);

    const int fd = ::open(state_path.c_str(), O_RDWR);
    ASSERT_GE(fd, 0);
    std::uint8_t byte = 0;
    ASSERT_EQ(::pread(fd, &byte, 1, st.st_size / 2), 1);
    byte ^= 0x01u;
    ASSERT_EQ(::pwrite(fd, &byte, 1, st.st_size / 2), 1);
    ::close(fd);

    DocState rejected;
    EXPECT_EQ(loadDocState(dir.path(), rejected), DocStatus::Corrupted);

    // Vérifie le rejet d'une version inconnue même avec un CRC valide.
    std::vector<std::uint8_t> raw = serializeDocState(expected);
    raw[0] = 99;
    const std::uint32_t new_crc = crc32(raw.data(), raw.size() - 4);
    raw[raw.size() - 4] = static_cast<std::uint8_t>(new_crc & 0xFFu);
    raw[raw.size() - 3] = static_cast<std::uint8_t>((new_crc >> 8) & 0xFFu);
    raw[raw.size() - 2] = static_cast<std::uint8_t>((new_crc >> 16) & 0xFFu);
    raw[raw.size() - 1] = static_cast<std::uint8_t>((new_crc >> 24) & 0xFFu);
    DocState unsupported;
    EXPECT_EQ(deserializeDocState(raw.data(), raw.size(), unsupported), DocStatus::UnsupportedVersion);
}

// Ancien encodeur v1 conservé pour vérifier la rétrocompatibilité de lecture de state.bin v1.
std::vector<std::uint8_t> serializeDocStateV1Fixture(const DocState& state) {
    std::vector<std::uint8_t> buf;
    detail::appendU8(buf, 1u);
    detail::appendU32Le(buf, state.canvas_width);
    detail::appendU32Le(buf, state.canvas_height);
    detail::appendU64Le(buf, state.seq);
    detail::appendU32Le(buf, static_cast<std::uint32_t>(state.pack_filename.size()));
    buf.insert(buf.end(), state.pack_filename.begin(), state.pack_filename.end());
    detail::appendU32Le(buf, static_cast<std::uint32_t>(state.layers.size()));
    for (const auto& layer : state.layers) {
        detail::appendU32Le(buf, layer.id);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(layer.order));
        detail::appendF32Le(buf, layer.opacity);
        detail::appendU32Le(buf, static_cast<std::uint32_t>(layer.blend_mode));
        const std::uint8_t flags =
            (layer.visible ? 1u : 0u) |
            (layer.alpha_lock ? 2u : 0u) |
            (layer.clip ? 4u : 0u);
        detail::appendU8(buf, flags);
    }
    detail::appendU32Le(buf, static_cast<std::uint32_t>(state.tile_index.size()));
    for (const auto& [key, handle] : state.tile_index) {
        detail::appendU64Le(buf, key);
        detail::appendU64Le(buf, handle);
    }
    detail::appendU32Le(buf, static_cast<std::uint32_t>(state.undo_history.size()));
    for (const auto& entry : state.undo_history) {
        detail::appendU32Le(buf, static_cast<std::uint32_t>(entry.tiles.size()));
        for (const auto& ref : entry.tiles) {
            detail::appendU64Le(buf, ref.key);
            detail::appendU64Le(buf, ref.handle);
        }
    }
    const std::uint32_t crc = crc32(buf.data(), buf.size());
    detail::appendU32Le(buf, crc);
    return buf;
}

TEST(DocStateTest, ReadsLegacyV1StateBinWithEmptyLayerNames) {
    DocState v1State;
    v1State.canvas_width = 1024;
    v1State.canvas_height = 768;
    v1State.seq = 42ull;
    v1State.pack_filename = "tiles.pack";
    v1State.layers = {
        LayerState{1, 0, 1.0f, 0, true, false, false, ""},
        LayerState{2, 1, 0.5f, 1, false, true, true, ""},
    };
    v1State.tile_index[makeTileKey(1, 0, 0)] = 128;

    const std::vector<std::uint8_t> v1Bytes = serializeDocStateV1Fixture(v1State);
    ASSERT_EQ(v1Bytes[0], 1u);

    DocState decoded;
    ASSERT_EQ(deserializeDocState(v1Bytes.data(), v1Bytes.size(), decoded), DocStatus::Ok);
    EXPECT_EQ(decoded, v1State);
    EXPECT_TRUE(decoded.layers[0].name.empty());
    EXPECT_TRUE(decoded.layers[1].name.empty());
}

} // namespace
} // namespace esquisse
