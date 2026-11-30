#include <gtest/gtest.h>

#include "brush/BrushParams.hpp"
#include "brush/StrokeBuilder.hpp"
#include "core/RecordCodec.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace esquisse {
namespace {

constexpr float kNominal = 10.0f;

// Brosse à rayon indépendant de la pression : le rayon nominal vaut baseRadius, ce qui isole l'effet des styles.
BrushParams flatParams(EdgeStyle start, EdgeStyle end) {
    BrushParams p;
    p.baseRadius = kNominal;
    p.minRadiusFactor = 1.0f;
    p.maxRadiusFactor = 1.0f;
    p.taperLengthPx = 20.0f;
    p.startStyle = start;
    p.endStyle = end;
    return p;
}

// Trait droit échantillonné toutes les 8 ms : `slowMs` ms à `startSpeed` px/ms, puis `bodySpeed` px/ms jusqu'à
// `totalMs`.
std::vector<BrushSample> makeProfileStroke(float startSpeed, float slowMs, float bodySpeed, float totalMs,
                                           float pressure = 0.7f) {
    std::vector<BrushSample> out;
    float x = 20.0f;
    for (float t = 0.0f; t <= totalMs + 1e-3f; t += 8.0f) {
        out.push_back(BrushSample{x, 50.0f, t, pressure, 0.0f, 0.0f});
        x += ((t < slowMs) ? startSpeed : bodySpeed) * 8.0f;
    }
    return out;
}

struct NamedStroke {
    const char* name;
    std::vector<BrushSample> samples;
};

// Vitesse constante 0,5 px/ms, et départ lent (0,05 px/ms pendant 60 ms puis 0,8 px/ms).
std::vector<NamedStroke> startProfiles() {
    return {
        {"constante", makeProfileStroke(0.5f, 0.0f, 0.5f, 600.0f)},
        {"depart_lent", makeProfileStroke(0.05f, 60.0f, 0.8f, 480.0f)},
    };
}

float distFromFirst(const std::vector<Dab>& dabs, const Dab& d) {
    return std::hypot(d.x - dabs.front().x, d.y - dabs.front().y);
}

TEST(EdgeStyleTest, RoundStartIsNominalAndNoBulge) {
    for (const NamedStroke& st : startProfiles()) {
        SCOPED_TRACE(st.name);
        const auto dabs = buildStroke(flatParams(EdgeStyle::Round, EdgeStyle::Round), 1ULL,
                                      st.samples.data(), static_cast<int>(st.samples.size()));
        ASSERT_GT(dabs.size(), 20u);
        EXPECT_GE(dabs.front().radius, 0.95f * kNominal);
        for (const Dab& d : dabs) {
            if (distFromFirst(dabs, d) <= 3.0f * kNominal) {
                EXPECT_LE(d.radius, 1.02f * kNominal);
            }
        }
        // Fin Round : aucun effilement, dernier tampon au rayon nominal.
        EXPECT_GE(dabs.back().radius, 0.95f * kNominal);
    }
}

TEST(EdgeStyleTest, SoftStartRampsFromSeventyPercentWithoutBulge) {
    for (const NamedStroke& st : startProfiles()) {
        SCOPED_TRACE(st.name);
        const auto dabs = buildStroke(flatParams(EdgeStyle::Soft, EdgeStyle::Soft), 1ULL,
                                      st.samples.data(), static_cast<int>(st.samples.size()));
        ASSERT_GT(dabs.size(), 20u);
        EXPECT_GE(dabs.front().radius, 0.65f * kNominal);
        EXPECT_LE(dabs.front().radius, 0.75f * kNominal);
        // Nominal atteint en au plus 1,2 rayon.
        bool checked = false;
        for (const Dab& d : dabs) {
            if (distFromFirst(dabs, d) >= 1.2f * kNominal) {
                EXPECT_GE(d.radius, 0.98f * kNominal);
                checked = true;
                break;
            }
        }
        EXPECT_TRUE(checked);
        for (const Dab& d : dabs) {
            if (distFromFirst(dabs, d) <= 3.0f * kNominal) {
                EXPECT_LE(d.radius, 1.02f * kNominal);
            }
        }
        // Fin Soft : rampe vers 0,7 du rayon, sans pointe.
        EXPECT_GE(dabs.back().radius, 0.65f * kNominal);
        EXPECT_LE(dabs.back().radius, 0.75f * kNominal);
    }
}

TEST(EdgeStyleTest, TaperedStartIsBoundedByNominal) {
    for (const NamedStroke& st : startProfiles()) {
        SCOPED_TRACE(st.name);
        const auto dabs = buildStroke(flatParams(EdgeStyle::Tapered, EdgeStyle::Tapered), 1ULL,
                                      st.samples.data(), static_cast<int>(st.samples.size()));
        ASSERT_GT(dabs.size(), 20u);
        EXPECT_LE(dabs.front().radius, 0.35f * kNominal);   // pointe : attackMin <= 0,30
        for (const Dab& d : dabs) {
            if (distFromFirst(dabs, d) <= 3.0f * kNominal) {
                EXPECT_LE(d.radius, 1.02f * kNominal);
            }
        }
    }
}

// Départ lent : la pression simulée est haute au début (le doigt ralentit) puis baisse. Sans bourrelet, aucun
// tampon des 3 premiers rayons ne dépasse celui du point de pose, pour tous les styles.
TEST(EdgeStyleTest, HighStartPressureDoesNotMakeBulge) {
    std::vector<BrushSample> samples = makeProfileStroke(0.05f, 60.0f, 0.8f, 480.0f);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        samples[i].pressure = std::max(0.4f, 0.9f - 0.1f * static_cast<float>(i));
    }
    for (EdgeStyle style : {EdgeStyle::Round, EdgeStyle::Soft, EdgeStyle::Tapered}) {
        BrushParams params = flatParams(style, style);
        params.minRadiusFactor = 0.3f;
        params.maxRadiusFactor = 1.0f;
        const auto dabs = buildStroke(params, 1ULL, samples.data(), static_cast<int>(samples.size()));
        ASSERT_GT(dabs.size(), 20u);
        for (const Dab& d : dabs) {
            if (distFromFirst(dabs, d) <= 3.0f * kNominal) {
                EXPECT_LE(d.radius, std::max(dabs.front().radius, 0.93f * kNominal) * 1.001f);
                EXPECT_LE(d.radius, 1.02f * kNominal);
            }
        }
    }
}

// Anciens enregistrements : styles Legacy = comportement d'avant (premier tampon à attackMin = 0,30 du rayon, départ
// lent provisoire), identique d'un rejeu à l'autre et à celui d'une charge STROKE_BEGIN v3.
TEST(EdgeStyleTest, LegacyReplayKeepsPreviousBehaviour) {
    BrushParams legacy = presetParams(BrushPreset::Pencil);
    legacy.startStyle = EdgeStyle::Legacy;
    legacy.endStyle = EdgeStyle::Legacy;

    StrokeBeginPayload payload{};
    payload.params = legacy;
    auto bytes = encodeStrokeBegin(payload);
    bytes.resize(bytes.size() - 6);   // charge v3 : sans les deux octets de style ni la réponse à l'inclinaison
    bytes[0] = 3;
    StrokeBeginPayload decoded{};
    ASSERT_TRUE(decodeStrokeBegin(bytes, decoded));
    EXPECT_EQ(decoded.params.startStyle, EdgeStyle::Legacy);
    EXPECT_EQ(decoded.params.endStyle, EdgeStyle::Legacy);

    const auto samples = makeProfileStroke(0.05f, 60.0f, 0.8f, 480.0f);
    const auto a = buildStroke(legacy, 7ULL, samples.data(), static_cast<int>(samples.size()));
    const auto b = buildStroke(decoded.params, 7ULL, samples.data(), static_cast<int>(samples.size()));
    ASSERT_EQ(a.size(), b.size());
    ASSERT_FALSE(a.empty());
    for (std::size_t i = 0; i < a.size(); ++i) {
        EXPECT_EQ(a[i].x, b[i].x);
        EXPECT_EQ(a[i].y, b[i].y);
        EXPECT_EQ(a[i].radius, b[i].radius);
        EXPECT_EQ(a[i].flow, b[i].flow);
    }
    const float factor = legacy.minRadiusFactor + (legacy.maxRadiusFactor - legacy.minRadiusFactor) * 0.7f;
    EXPECT_NEAR(a.front().radius, std::max(1.0f, legacy.baseRadius * factor * 0.30f), 1e-4f);
}

TEST(EdgeStyleTest, PresetsUseDecidedStyles) {
    struct Row { BrushPreset preset; EdgeStyle start; EdgeStyle end; };
    const Row rows[] = {
        {BrushPreset::Pencil, EdgeStyle::Soft, EdgeStyle::Soft},
        {BrushPreset::Pen, EdgeStyle::Tapered, EdgeStyle::Tapered},
        {BrushPreset::Brush, EdgeStyle::Soft, EdgeStyle::Tapered},
        {BrushPreset::Eraser, EdgeStyle::Round, EdgeStyle::Round},
        {BrushPreset::Marker, EdgeStyle::Round, EdgeStyle::Round},
        {BrushPreset::Soft, EdgeStyle::Round, EdgeStyle::Round},
        {BrushPreset::Watercolor, EdgeStyle::Round, EdgeStyle::Round},
        {BrushPreset::Smudge, EdgeStyle::Round, EdgeStyle::Round},
    };
    for (const Row& r : rows) {
        const BrushParams p = presetParams(r.preset);
        EXPECT_EQ(p.startStyle, r.start) << static_cast<int>(r.preset);
        EXPECT_EQ(p.endStyle, r.end) << static_cast<int>(r.preset);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Images de contrôle : écrites seulement si ESQUISSE_CONTROL_DIR est défini (ex. engine/build-host-at/controle),
// sinon le test est ignoré. Un PNG gris par style et par profil de départ (lent / rapide).

std::uint32_t pngCrc32(const std::uint8_t* data, std::size_t n, std::uint32_t crc = 0xFFFFFFFFu) {
    for (std::size_t i = 0; i < n; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return crc;
}

void appendBe32(std::vector<std::uint8_t>& v, std::uint32_t x) {
    v.push_back(static_cast<std::uint8_t>(x >> 24));
    v.push_back(static_cast<std::uint8_t>(x >> 16));
    v.push_back(static_cast<std::uint8_t>(x >> 8));
    v.push_back(static_cast<std::uint8_t>(x));
}

void appendChunk(std::vector<std::uint8_t>& png, const char type[4], const std::vector<std::uint8_t>& data) {
    appendBe32(png, static_cast<std::uint32_t>(data.size()));
    std::vector<std::uint8_t> body(type, type + 4);
    body.insert(body.end(), data.begin(), data.end());
    png.insert(png.end(), body.begin(), body.end());
    appendBe32(png, pngCrc32(body.data(), body.size()) ^ 0xFFFFFFFFu);
}

// PNG 8 bits niveaux de gris, flux zlib « stored » (sans compression).
bool writeGrayPng(const std::string& path, int w, int h, const std::vector<std::uint8_t>& pixels) {
    std::vector<std::uint8_t> raw;
    raw.reserve(static_cast<std::size_t>(h) * (static_cast<std::size_t>(w) + 1));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);   // filtre « None »
        raw.insert(raw.end(), pixels.begin() + static_cast<std::ptrdiff_t>(y) * w,
                   pixels.begin() + static_cast<std::ptrdiff_t>(y + 1) * w);
    }
    std::vector<std::uint8_t> z{0x78, 0x01};
    std::size_t pos = 0;
    do {
        const std::size_t len = std::min<std::size_t>(65535, raw.size() - pos);
        const bool last = (pos + len == raw.size());
        z.push_back(last ? 1 : 0);
        z.push_back(static_cast<std::uint8_t>(len & 0xFF));
        z.push_back(static_cast<std::uint8_t>(len >> 8));
        z.push_back(static_cast<std::uint8_t>(~len & 0xFF));
        z.push_back(static_cast<std::uint8_t>((~len >> 8) & 0xFF));
        z.insert(z.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos),
                 raw.begin() + static_cast<std::ptrdiff_t>(pos + len));
        pos += len;
    } while (pos < raw.size());
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    for (std::uint8_t byte : raw) {
        a = (a + byte) % 65521u;
        b = (b + a) % 65521u;
    }
    appendBe32(z, (b << 16) | a);

    std::vector<std::uint8_t> png{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<std::uint8_t> ihdr;
    appendBe32(ihdr, static_cast<std::uint32_t>(w));
    appendBe32(ihdr, static_cast<std::uint32_t>(h));
    ihdr.push_back(8);   // profondeur
    ihdr.push_back(0);   // gris
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    appendChunk(png, "IHDR", ihdr);
    appendChunk(png, "IDAT", z);
    appendChunk(png, "IEND", {});

    std::ofstream f(path, std::ios::binary);
    if (!f) {
        return false;
    }
    f.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    return static_cast<bool>(f);
}

TEST(EdgeStyleTest, WriteControlImages) {
    const char* dir = std::getenv("ESQUISSE_CONTROL_DIR");
    if (dir == nullptr || dir[0] == '\0') {
        GTEST_SKIP() << "ESQUISSE_CONTROL_DIR non défini : images de contrôle ignorées";
    }
    struct StyleRow { const char* name; EdgeStyle style; };
    const StyleRow styles[] = {{"round", EdgeStyle::Round}, {"soft", EdgeStyle::Soft}, {"tapered", EdgeStyle::Tapered}};
    struct Profile { const char* name; std::vector<BrushSample> samples; };
    const Profile profiles[] = {
        {"lent", makeProfileStroke(0.05f, 60.0f, 0.8f, 440.0f)},
        {"rapide", makeProfileStroke(1.5f, 0.0f, 1.5f, 200.0f)},
    };
    constexpr int kW = 360;
    constexpr int kH = 60;
    for (const StyleRow& st : styles) {
        for (const Profile& pr : profiles) {
            BrushParams params = flatParams(st.style, st.style);
            params.minRadiusFactor = 0.3f;   // pression simulée par la vitesse, comme sur l'appli
            const auto dabs = buildStroke(params, 1ULL, pr.samples.data(), static_cast<int>(pr.samples.size()));
            std::vector<std::uint8_t> px(static_cast<std::size_t>(kW) * kH, 255);
            for (const Dab& d : dabs) {
                const int x0 = std::max(0, static_cast<int>(std::floor(d.x - d.radius)));
                const int x1 = std::min(kW - 1, static_cast<int>(std::ceil(d.x + d.radius)));
                const int y0 = std::max(0, static_cast<int>(std::floor(d.y - d.radius)));
                const int y1 = std::min(kH - 1, static_cast<int>(std::ceil(d.y + d.radius)));
                for (int y = y0; y <= y1; ++y) {
                    for (int x = x0; x <= x1; ++x) {
                        const float dx = static_cast<float>(x) + 0.5f - d.x;
                        const float dy = static_cast<float>(y) + 0.5f - d.y;
                        if (dx * dx + dy * dy <= d.radius * d.radius) {
                            px[static_cast<std::size_t>(y) * kW + static_cast<std::size_t>(x)] = 0;
                        }
                    }
                }
            }
            const std::string path = std::string(dir) + "/" + st.name + "_" + pr.name + ".png";
            EXPECT_TRUE(writeGrayPng(path, kW, kH, px)) << path;
        }
    }
}

} // namespace
} // namespace esquisse
