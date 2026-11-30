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

    // Fin du trait : renvoie la liste complète et définitive des tampons du trait, effilement de fin compris.
    void finish(std::vector<Dab>& all);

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

    // Mine couchée : étire le tampon sur son grand axe (angle = azimut), garde le petit axe au rayon d'origine
    // et réduit le dépôt. tiltK = 0 : tampon inchangé.
    static Dab applyTilt(const Dab& dab, float tiltK) noexcept;
    static void applyJitter(const BrushParams& params, Rng& rng, float radius,
                            float& x, float& y, float& angle) noexcept;
    void evaluateSegment(std::size_t segIndex, bool useEndPhantom, SegmentState& state,
                         std::vector<InternalDab>* outInternal,
                         std::vector<Dab>* outDabs) const;

    BrushParams params_;
    std::vector<BrushSample> samples_;
    std::vector<InternalDab> committedDabs_;
    SegmentState state_;
    std::size_t nextSegmentToCommit_ = 0;

    // Attaque du trait selon la vitesse de départ (3 premiers échantillons) : un départ rapide donne une pointe
    // longue et fine, un départ lent un bout rond et modéré (sans « tas » au début). Ne sert qu'aux styles de
    // début Legacy et Tapered (Round et Soft ont une attaque fixe, cf. EdgeStyle).
    void updateAttackFromStart() noexcept;
    float attackLenPx_ = 0.0f;
    float attackMin_ = 0.25f;
    bool attackKnown_ = false;
};

/**
 * Fonction pure équivalente à begin + add(tout) + finish : sert au rejeu du journal.
 */
std::vector<Dab> buildStroke(const BrushParams& params, std::uint64_t seed,
                             const BrushSample* samples, int n);

} // namespace esquisse
