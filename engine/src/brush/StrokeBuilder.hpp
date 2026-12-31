#pragma once

#include "brush/BrushParams.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace esquisse {

/**
 * Constructeur incrémental et déterministe de tampons le long d'une spline Catmull-Rom centripète.
 */
class StrokeBuilder {
public:
    void begin(const BrushParams& params, std::uint64_t seed);

    // Ajoute des échantillons. `committed` reçoit les tampons définitifs de la partie du trait déjà sûre ;
    // `provisional` est vidé puis rempli avec les tampons du dernier segment encore ouvert.
    void add(const BrushSample* samples, int n,
             std::vector<Dab>& committed, std::vector<Dab>& provisional);

    // Aperçu sans modifier le constructeur : produit exactement les tampons que
    // `copie.add(extra, n, outCommitted, outProvisional)` donnerait sur une copie complète, sans rien copier
    // de proportionnel au trait (état de segment, compteurs et attaque seulement ; les échantillons déjà reçus
    // sont lus en place, les `extra` sont ajoutés virtuellement). Les sorties sont vidées (capacité conservée).
    void preview(const BrushSample* extra, int n,
                 std::vector<Dab>& outCommitted, std::vector<Dab>& outProvisional) const;

    // Fin du trait : renvoie la liste complète et définitive des tampons du trait, effilement de fin compris.
    void finish(std::vector<Dab>& all);

    const Dab* lastCommittedDab() const noexcept {
        return committedDabs_.empty() ? nullptr : &committedDabs_.back().dab;
    }

    std::uint64_t seed() const noexcept { return seed_; }

    // Calcule la couleur ARGB d'un tampon avec gigue H/S/L déterministe (seed + indice de tampon).
    static std::uint32_t jitterColor(std::uint32_t baseArgb, const BrushParams& params,
                                     std::uint64_t seed, std::uint32_t dabIndex) noexcept;

    // Applique des tirages signés [-1, 1] (teinte, saturation, clarté) à la couleur de base ; chaque amplitude
    // est bornée à [0, 1] par les paramètres. Sert à jitterColor et au rendu (tirages quantifiés dans Dab).
    static std::uint32_t shiftColour(std::uint32_t baseArgb, const BrushParams& params,
                                     float rH, float rS, float rL) noexcept;

private:
    struct InternalDab {
        Dab dab;
        float arcPos = 0.0f;
        float timeMs = 0.0f;
        float tiltK = 0.0f; // tiltResponse * sin(inclinaison) au tampon ; appliqué à la sortie (applyTilt)
    };

    struct Rng {
        std::uint64_t state = 0;

        Rng() noexcept = default;
        explicit Rng(std::uint64_t seed) noexcept : state(seed) {}
        std::uint64_t nextU64() noexcept;
        float nextFloat01() noexcept;
        float nextSigned() noexcept;
    };

    struct SegmentState {
        float arcLen = 0.0f;
        float phase = 0.0f;
        Rng rng;
    };

    // Échantillons vus comme une suite unique : `a` (déjà reçus) suivis de `b` (extra d'un aperçu), sans copie.
    struct SampleView {
        const BrushSample* a = nullptr;
        std::size_t na = 0;
        const BrushSample* b = nullptr;
        std::size_t nb = 0;
        std::size_t size() const noexcept { return na + nb; }
        const BrushSample& operator[](std::size_t i) const noexcept { return i < na ? a[i] : b[i - na]; }
    };

    // Attaque du trait (cf. le commentaire de attack_), calculée sur les échantillons 1 et 2.
    struct Attack {
        float lenPx = 0.0f;
        float minF = 0.25f;
        bool known = false;
    };

    // Mine couchée : étire le tampon sur son grand axe (angle = azimut), garde le petit axe au rayon d'origine
    // et réduit le dépôt. tiltK = 0 : tampon inchangé.
    static Dab applyTilt(const Dab& dab, float tiltK) noexcept;
    // Tire les trois octets de gigue de couleur dans le même flux que applyJitter ; ne tire rien sans gigue H/S/L.
    static void colourJitterBytes(const BrushParams& params, Rng& rng, std::uint8_t out[3]) noexcept;
    // Octets de couleur d'un tampon ; sans dynamique (hasColourDynamics), exactement colourJitterBytes.
    void dabColour(Rng& rng, float pressure, float tilt, float speed, std::uint8_t out[3]) const noexcept;
    bool colourDynamics_ = false;
    std::array<float, 3> strokeShift_{};   // tirage du trait, fixé à begin()
    std::array<float, 3> colourAmps_{};    // voir colourAmplitudes, fixé à begin()
    static void applyJitter(const BrushParams& params, Rng& rng, float& radius, float& flow,
                            float& x, float& y, float& angle) noexcept;
    void evaluateSegment(const SampleView& samples, const Attack& attack, std::size_t segIndex,
                         bool useEndPhantom, SegmentState& state,
                         std::vector<InternalDab>* outInternal,
                         std::vector<Dab>* outDabs) const;
    void updateAttack(const SampleView& samples, Attack& attack) const noexcept;
    void applyLiftTaper(std::vector<InternalDab>& dabs) const;
    // Tampon du tout premier échantillon (point de pose).
    Dab firstDab(const BrushSample& s0, const Attack& attack, Rng& rng, float& tiltK) const noexcept;

    BrushParams params_;
    std::uint64_t seed_ = 0;
    std::vector<BrushSample> samples_;
    std::vector<InternalDab> committedDabs_;
    SegmentState state_;
    std::size_t nextSegmentToCommit_ = 0;

    // Attaque du trait selon la vitesse de départ (3 premiers échantillons) : un départ rapide donne une pointe
    // longue et fine, un départ lent un bout rond et modéré (sans « tas » au début). Ne sert qu'aux styles de
    // début Legacy et Tapered (Round et Soft ont une attaque fixe, cf. EdgeStyle).
    Attack attack_;
};

/**
 * Fonction pure équivalente à begin + add(tout) + finish : sert au rejeu du journal.
 */
std::vector<Dab> buildStroke(const BrushParams& params, std::uint64_t seed,
                             const BrushSample* samples, int n);

} // namespace esquisse
