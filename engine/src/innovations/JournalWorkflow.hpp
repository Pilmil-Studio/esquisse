#pragma once

#include "doc/journal.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace esquisse {

/// Piste 2 : Journal vivant & historique non linéaire.
struct LivingStrokeEditResult {
    bool applied = false;
    std::uint64_t replayFromSeq = 0;
    std::vector<JournalRecord> records;
};

struct JournalBranchRef {
    std::string name;
    std::uint64_t forkSeq = 0;
    std::uint64_t headSeq = 0;
};

struct JournalLivingOps {
    static LivingStrokeEditResult restyleStrokeBegin(const std::vector<JournalRecord>& records,
                                                     std::uint64_t targetSeq,
                                                     const std::vector<std::uint8_t>& newPayload);
    static LivingStrokeEditResult removeStepBySeq(const std::vector<JournalRecord>& records,
                                                  std::uint64_t targetBeginSeq);
    static std::vector<std::uint8_t> encodeBranchRef(const JournalBranchRef& ref);
    static bool decodeBranchRef(const std::vector<std::uint8_t>& bytes, JournalBranchRef& out);
};

/// Piste 3 : Timelapse sans nausée (« caméra d'atelier ») & process-book.
struct WorkshopCameraPlan {
    int frameWidth = 0;
    int frameHeight = 0;
    std::vector<std::uint64_t> keyframeSeqs;
    std::vector<std::uint32_t> paletteArgb;
};

struct WorkshopCamera {
    static WorkshopCameraPlan planFixedFrame(int canvasW, int canvasH,
                                             const std::vector<JournalRecord>& records,
                                             int maxKeyframes = 5);
};

/// Piste 13 : Atelier partagé local hors-ligne (protocole delta `.esqpatch`, 0 socket).
struct TandemPatch {
    std::uint32_t peerId = 0;
    std::uint64_t baseSeq = 0;
    std::vector<JournalRecord> records;
};

struct TandemSession {
    static std::vector<std::uint8_t> encodeDeltaPatch(std::uint32_t peerId, std::uint64_t baseSeq,
                                                      const std::vector<JournalRecord>& delta);
    static bool decodeDeltaPatch(const std::vector<std::uint8_t>& bytes, TandemPatch& out);
    /// Union par `seq` : à numéro égal, l'enregistrement local gagne. Deux copies dessinées chacune de leur côté
    /// réutilisent les mêmes numéros : à ne pas raccorder sans renumérotation, le travail distant serait perdu.
    static std::vector<JournalRecord> mergePatches(const std::vector<JournalRecord>& localRecords,
                                                   const TandemPatch& remotePatch);
};

/// Piste 15 : Symétrie organique (variation déterministe par branche).
struct BranchVariation {
    float pressureMult = 1.0f;
    float widthMult = 1.0f;
    float grainMult = 1.0f;
};

struct OrganicSymmetry {
    static BranchVariation branchVariation(int branchIndex, std::uint64_t strokeSeed,
                                           float pressureJitter, float widthJitter, float grainJitter);
};

} // namespace esquisse
