#pragma once

#include <array>
#include <map>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "brush/BrushParams.hpp"
#include "brush/QuickShape.hpp"
#include "brush/StrokeBuilder.hpp"
#include "core/RecordCodec.hpp"
#include "core/RenderBackend.hpp"
#include "core/SnapshotWorker.hpp"
#include "doc/async_tile_pack.hpp"
#include "doc/doc_state.hpp"
#include "doc/SheetRasterSource.hpp"
#include "doc/io_worker.hpp"
#include "doc/journal.hpp"
#include "esquisse_engine.h"
#include "input/InputStage.hpp"
#include "input/ShadingStage.hpp"
#include "selection/SelectionMask.hpp"
#include "selection/TransformSampler.hpp"
#include "tiles/TileStore.hpp"

namespace esquisse {

struct FlatIndexHeader;

struct FlatSeed;
namespace formats {
struct PngProvenanceDigest;
struct OraLayerExport;
class TileSource;
}

int inspectPngProvenanceJson(const char* path, std::string& outJson);
int inspectOraProvenanceJson(const char* path, std::string& outJson);
int replayVerifyProvenance(const es_provenance_replay_params* params, es_provenance_replay_result* out);

class HistoryPreviewCache;

struct HistoryPreviewStats {
    std::size_t snapshotBytes = 0;
    std::size_t thumbBytes = 0;
    std::size_t peakBytes = 0;
    std::size_t snapshotCount = 0;
    int stride = 0;
    std::uint32_t enginePoolBytes = 0;
};

class Engine {
public:
    static constexpr std::size_t kMaxUndoRamBytes = 8u * 1024u * 1024u;
    static constexpr std::size_t kMaxUndoSteps = 200u;
    // Géométrie vectorielle gardée par l'historique : elle ne se déverse pas sur disque. Valeur fixe, pour que le rejeu
    // du journal abandonne les mêmes étapes que le direct.
    static constexpr std::size_t kMaxUndoVectorBytes = 32u * 1024u * 1024u;
    static constexpr std::uint32_t kCheckpointStrokeInterval = 50u;
    // Relectures rangées dans l'historique par image (dessin) ; le reste passe par es_idle.
    static constexpr std::size_t kMaxReadbackTilesPerFrame = 2u;
    // Au-delà, les relectures en attente (256 Ko chacune côté rendu) sont relevées plus vite.
    static constexpr std::size_t kReadbackHighWater = 96u;
    // Taille par défaut de l'anneau de relecture du rendu (emplacements PBO).
    static constexpr std::uint32_t kDefaultPboRing = 8u;

    // Profil d'appareil (évolution 17, phase 1) : bornes appliquées en silence ; ES_ERR_STATE après le premier glInit.
    int setPerfProfile(const es_perf_profile& p);

    Engine(const es_config& cfg, RenderBackend* backend);
    ~Engine();

    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    // --- Cycle de vie du document ---
    int openDocument(const char* dir);
    int checkpoint();
    int closeDocument();

    // --- Travail de fond (es_idle) : renvoie 1 s'il reste du travail ---
    int idle(int budgetUs);

    // --- Calques ---
    int addLayer(int index);
    int addLinkedRasterLayer(int sourceId, int index);
    int addSheetRasterLink(const std::string& sheet, int sourceId, int index);
    int sheetRasterLink(int id, std::string& sheet, bool& readable) const;
    int linkedRasterSource(int id) const;
    int detachLinkedRasterLayer(int id);
    int recolorFlat(int id, std::uint8_t label, std::uint32_t from, std::uint32_t to);
    int removeLayer(int id);
    int setActiveLayer(int id);
    int setLayerRasterAffine(int id, const std::array<float, 6>& matrix);
    int layerRasterAffine(int id, std::array<float, 6>& matrix) const;
    int setLayerVisibility(const std::map<std::uint32_t, bool>& visibility);
    int setLayerProps(int id, float opacity, int blendMode, bool visible, bool alphaLock, bool clip);
    int setLayerOpacityPreview(std::uint32_t layerId, float opacity);
    int setGroupHiddenLayers(const std::int32_t* ids, int count);
    // Évolution 25 : relief d'empâtement. ES_ERR_MEMORY au-delà du budget de hauteur, ES_ERR_ARGUMENT si le nœud
    // n'est pas un calque de pixels.
    int setLayerRelief(int id, bool enabled);
    int layerRelief(int id) const noexcept;   // 1, 0 ou ES_ERR_ARGUMENT
    int layerCount() const noexcept;
    int getLayerInfo(int index, es_layer_info* out) const noexcept;
    int moveLayer(int id, int newIndex);
    int setLayerName(int id, const char* utf8);

    // --- Groupes (évolution 19) ---
    int setLimits(const es_limits& limits);
    int nodeCount() const noexcept;
    int getNodeInfo(int flatIndex, es_node_info* out) const noexcept;
    int groupAdd(int parentId, int indexInParent);
    int groupWrap(const std::int32_t* ids, int count);
    int reparentLayer(int id, int newParentId, int indexInParent);
    int ungroup(int groupId);
    int removeGroup(int groupId);
    int flattenGroup(int groupId);
    int setGroupExpanded(int id, bool expanded);
    bool isGroupNode(int id) const noexcept;
    // selectionToNewLayer, puis rangement du nouveau calque à côté de sa source dans l'arbre.
    int selectionToNewLayerInTree(bool cut);
    int layerThumbnail(int id, int maxSide, std::uint8_t* out, int* outW, int* outH);

    // --- Options de trait et d'affichage ---
    int setSymmetry(int mode, float cx, float cy, int radialCount);
    int setSymmetryOrganic(float amount);
    int setFillUnder(int px) noexcept;
    int setInputOptions(float stringPullDp, bool quickshape);
    int setStabilization(float amount);
    int setSimSpeed(float minDpPerMs, float rangeDpPerMs);
    // Mode ombrage : au doigt (sans inclinaison réelle), le tampon reçoit une inclinaison virtuelle `tiltRad`
    // (0 < tiltRad <= pi/2) et un azimut simulé le long du trait. Sans effet sur les brosses à tiltResponse = 0.
    int setShading(bool on, float tiltRad);
    // Affichage seul : queue vive dès le début du trait, avant l'émission du premier point (défaut : activée).
    void setTailFromPendingStart(bool on) noexcept { tailFromPendingStart_ = on; }
    int setPresentOptions(std::uint32_t paperColor, float paperGrain, bool grayscale,
                          int grid, float gridSpacing, std::uint32_t gridColor, bool negative = false);
    int setGridSnap(bool enabled, int gridType, float spacingPx);
    void setImportedPaper(std::uint32_t argb, float strength, const std::string& grainId);
    int getImportedPaper(std::uint32_t* outArgb, float* outStrength, char* outGrainId,
                         std::size_t grainCap, int* outHasPaper) const noexcept;

    // --- Pipette, loupe, remplissage, import (v2) ---
    int pickColor(float cx, float cy, std::uint32_t* outArgb);
    int pickColorLayer(float cx, float cy, int layerId, std::uint32_t* outArgb);
    int readCompositePatch(int x, int y, int w, int h, std::uint8_t* out);
    int fill(float cx, float cy, std::uint32_t argb, float tolerance, int gapPx, bool referenceAll);
    int importImage(const std::uint8_t* rgba, int w, int h, int mode, int x = -1, int y = -1,
                    const FlatIndexHeader* indexHeader = nullptr,
                    const std::vector<std::uint8_t>* labels = nullptr);

    // --- Sélection et transformation (v3, voir esquisse_engine.h) ---
    int selectionLasso(const float* xy, int nPoints, int mode);
    int selectionMagicWand(float cx, float cy, float tolerance, int gapPx, bool referenceAll, int mode);
    int selectionFromLayerAlpha(int layerId, int mode);
    int selectionFeather(float radiusPx);
    int selectionExpand(float deltaPx);
    int selectionAll();
    int selectionInvert();
    int selectionClear();
    int generateGuidedFlats(int referenceId, const std::vector<FlatSeed>& seeds,
                            const std::array<std::uint32_t, 256>& palette, std::size_t workingBytes, int gapPx = 0);
    int prepareGuidedFlats(int referenceId, const std::vector<FlatSeed>& canvasSeeds,
                           std::size_t workingBytes, CanvasRect& region, std::vector<std::uint8_t>& labels, int gapPx = 0);
    int saveNamedSelection(std::vector<std::uint8_t>& bytes) const;
    int restoreNamedSelection(const std::vector<std::uint8_t>& bytes);
    int selectionBounds(float outXywh[4]) const;
    int selectionErase();
    int setLayerMask(int id, bool fromSelection);
    int hasLayerMask(int id) const noexcept;

    // --- Masques 8 bits et cible d'édition (évolution 19, EngineMask.cpp) ---
    int setEditTarget(int target);
    int editTarget();
    int setEditTargetNode(int nodeId);
    int maskAdd(int nodeId, int mode);
    int maskRemove(int nodeId, bool apply);
    int maskInvert(int nodeId);
    int maskSetEnabled(int nodeId, bool enabled);
    int maskInfo(int nodeId, es_mask_info* out) const noexcept;
    int maskThumbnail(int nodeId, int maxSide, std::uint8_t* out, int* outW, int* outH);
    int selectionToNewLayer(bool cut);
    int transformBegin();
    int transformUpdate(const float m[6]);
    int transformUpdateMesh(const float xy18[18]);
    int transformCommit();
    int transformCancel();
    int transformActive() const noexcept { return transform_.active ? 1 : 0; }
    // Voile hors sélection (affichage seul, jamais exporté) : alpha dans [0, 1], 0 = sans voile. Il utilise la couverture
    // réelle de la sélection (contour progressif compris) et suit la transformation en cours, affine ou par maillage.
    int setSelectionVeil(float alpha);
    float selectionVeil() const noexcept { return veilAlpha_; }
    const SelectionDesc& selection() const noexcept { return selection_; }

    // --- Fichiers et rendu hors écran (v2) ---
    int exportOra(const char* path);
    int exportPsd(const char* path);
    int exportPng(const char* path, bool withPaper);
    int exportPngRegion(const char* path, bool withPaper, CanvasRect region, int outputWidth = 0, int outputHeight = 0);
    int exportJpg(const char* path, int quality);
    static int importDocument(const char* srcPath, const char* destDir, int canvasMaxSide,
                              char* warnings, int warningsSize);
    int exportBand(float scale, int y0, int h, std::uint8_t* outRgba);
    int renderThumbnail(int maxSide, std::uint8_t* out, int* outW, int* outH);
    int thumbnailStep(int maxSide, bool restart, int budgetUs, std::uint8_t* out, int* outW, int* outH);

    // --- Historique non linéaire et timelapse (v2) ---
    int historyCount();
    int historyFork(int step, const char* destDir);
    int historyPreview(int step, int maxSide, std::uint8_t* out, int* outW, int* outH);
    void historyPreviewEnd();
    // Mémoire de la prévisualisation (instantanés + vignettes), pour les tests ; zéros si fermée.
    HistoryPreviewStats historyPreviewStats() const;
    // Ancienne implémentation (rejeu complet à chaque appel), gardée comme référence pour les tests.
    int historyPreviewReference(int step, int maxSide, std::uint8_t* out, int* outW, int* outH);
    int timelapseOpen(int maxSide, int strokesPerFrame);
    /// Calques à masquer dans les timelapse ouverts ensuite (identifiants ; liste vide = tout montrer).
    int setTimelapseHiddenLayers(const std::int32_t* ids, int count);
    int timelapseOpenRange(int maxSide, int strokesPerFrame, int startStep, int endStep);
    int timelapseNext(std::uint8_t* out, int* outW, int* outH);
    void timelapseClose();

    // --- Frise enrichie & annulation sélective (v2.6) ---
    int historyMarkers(es_history_marker* out, int maxCount);
    int historyForkLayer(int step, int layerId);
    int historyRestyleFork(int step, std::uint32_t argb, float baseRadius, float opacity, const char* destDir);
    int mergePeerDocument(const char* peerDir, const char* label, es_peer_merge_report* out);
    int historyStrokeAt(float x, float y, float tolerance);
    int historyCanSelectiveUndo(int step);
    int historyStepLayer(int step);   // calque que le retrait de l’étape modifierait, 0 si aucun
    int historySelectiveUndo(int step, float keep = 0.f);
    int historySelectivePreview(int step, float keep, int maxSide, std::uint8_t* out, int* outW, int* outH);

    // --- Animation image par image (v2.6) ---
    struct AnimationOptions {
        bool animationMode = false;
        std::int32_t activeFrameLayer = -1;
        std::int32_t prevFrameLayer = -1;
        std::int32_t nextFrameLayer = -1;
        float onionPrevAlpha = 0.30f;
        float onionNextAlpha = 0.15f;
        std::int32_t bgLayerId = -1;
    };
    int setAnimationOptions(const es_animation_options& opt);
    int renderAnimationFrame(int frameId, int bgLayerId, int maxSide, std::uint8_t* out, int* outW, int* outH);
    int exportAnimationGif(const char* path, int maxSide, const std::int32_t* frameLayerIds,
                           int frameCount, int bgLayerId, int fps, const std::int32_t* frameHolds = nullptr);

    // --- Actions complémentaires sur les calques (v2.6) ---
    int duplicateLayer(int id);
    /* Suffixe des copies de calques (« nom (suffixe) ») ; « copie » par défaut. */
    int setCopySuffix(const char* utf8);
    int copyLayerGroup(const std::int32_t* ids, int count, const char* name, float opacity, int blendMode);
    int mergeLayerDown(int id);
    int clearLayer(int id);
    int flipLayer(int id, bool horizontal);
    int setReferenceLayer(int id);

    // --- Réglages de couleur et flou (v2.6, spec 02) ---
    int adjustCommit(const es_adjust& adj);

    // --- Jalon 4/5 : réglages v2, calques de réglage, clonage, tuile, toile, texte rééditable ---
    int adjustPreview(const es_adjust_v2* adj);
    int adjustV2Commit(const es_adjust_v2* adj);
    int adjustLayerAdd(int parentId, int indexInParent, const es_adjust_v2* adj);
    int adjustLayerSet(int id, const es_adjust_v2* adj);
    int adjustLayerGet(int id, es_adjust_v2* out) const;
    int setCloneSource(float srcX, float srcY, int layerId, bool aligned);
    int clearCloneSource();
    int setTileablePreview(int mode);
    int canvasSize(int* outWidth, int* outHeight) const noexcept;
    int canvasCrop(int x, int y, int width, int height);
    int canvasResize(int newWidth, int newHeight, int anchor, int resample);
    int canvasTransform(int op);
    int textLayerAdd(int parentId, int indexInParent, const es_text_layer_info* info);
    int textLayerUpdate(int id, const es_text_layer_info* info);
    int textLayerGet(int id, es_text_layer_info* out) const;

    // --- Calques vectoriels et SVG hybride (évolution 21) ---
    int vectorLayerAdd(int parentId, int indexInParent);
    int vectorPathCount(int layerId) const noexcept;
    int vectorPathGet(int layerId, int pathIndex,
                      es_vector_path_header* outHeader, es_vector_node* outNodes, int maxNodes) const noexcept;
    int vectorPathHit(int layerId, float cx, float cy, float tolerancePx) const noexcept;
    int vectorPathAdd(int layerId, const es_vector_path_header* header, const es_vector_node* nodes, int nodeCount);
    int vectorPathUpdate(int layerId, int pathIndex,
                         const es_vector_path_header* header, const es_vector_node* nodes, int nodeCount);
    int vectorPathRemove(int layerId, int pathIndex);
    int vectorPathTranslate(int layerId, int pathIndex, float dx, float dy);
    int vectorLayerRasterize(int layerId);
    /// Chemins que la dernière gomme vectorielle n'a pas pu couper (calcul trop lourd) : à signaler.
    int vectorEraserSkipped() const noexcept { return vectorEraserSkipped_; }
    int vectorEraseIntersection(int layerId, float cx, float cy, float tolerancePx);
    int shadingPass(int sourceId, float lightDirX, float lightDirY, int distancePx, std::uint32_t argb);
    int exportSvg(const char* path, int flags);
    int importSvgLayer(const char* path);
    static int importSvgDocument(const char* srcPath, const char* destDir, int canvasMaxSide);
    // La pointe est gardée par le moteur : rendue à chaque glInit et transmise aux moteurs temporaires de rejeu.
    int registerBrushTip(int tipId, const std::uint8_t* alpha, int w, int h);
    bool findBrushTip(int tipId, const std::uint8_t*& outAlpha, int& outW, int& outH) const noexcept;

    // --- Guides de perspective (v2.6, spec 08-A) ---
    int setPerspectiveGuides(int vpCount, const float* vpXy, bool snap);
    int setShapeGuide(int type, float cx, float cy, float rx, float ry, float angleDeg, bool snap);

    // --- Dégradés et trames/motifs (v2.6, spec 07) ---
    int fillGradient(float x0, float y0, float x1, float y1, std::uint32_t color0, std::uint32_t color1, int type);
    int fillPattern(int patternId, float scale, float angleDeg, std::uint32_t argb);

    // --- Outil Texte (v2.6, spec 08-B) ---
    int renderText(const std::uint8_t* fontTtf, std::size_t fontSize,
                   const char* utf8Text, float x, float y, float fontPx,
                   std::uint32_t argb, int align, float angleDeg);
    int liquifyBeginSession();
    int liquifyEndSession();
    int liquifyStroke(int mode, float radiusPx, float strength, const float* xy, int nPoints,
                      const float* pressure = nullptr);
    // Aperçu du geste en cours : rien n'est écrit. [xy] tient tout le geste ; seuls les points nouveaux sont calculés.
    int liquifyPreview(int mode, float radiusPx, float strength, const float* xy, const float* pressure, int nPoints);
    int liquifyPreviewCancel();
    // Pic des tampons de tuiles de l'aperçu (sorties et sources), pour vérifier sa borne.
    std::size_t liquifyPreviewPeakBytes() const noexcept { return liquifyPreviewPeak_; }

    // --- Trait ---
    int beginStroke(int brush, float baseRadius, std::uint32_t color, float opacity,
                    std::uint64_t seed, const float viewScreenToCanvas[9],
                    const es_raw_sample* first, const es_brush_overrides* overrides = nullptr,
                    float wetPickup = 0.f, const es_brush_dynamics* dynamics = nullptr);
    int addStrokeSamples(const es_raw_sample* samples, int n);
    int cancelStroke();
    int endStroke();
    int strokeConstrain(bool constrained);
    int strokeShapeState() const noexcept { return (strokeActive_ && strokeQuickShapeApplied_) ? 1 : 0; }

    // --- Authenticité hors ligne (évolution 20, voir esquisse_engine.h) ---
    int setNextStrokeInputMeta(std::uint8_t flags, std::uint32_t monoDurationMs, std::uint32_t interStrokePauseMs);
    int recordProvenanceSession(int event, std::uint64_t activeSessionMs, std::int64_t wallUtcEpochS,
                                const char* engineVersion, const char* platform);
    int getProvenanceSummary(es_provenance_summary* out);
    int prepareProvenanceManifest(const es_provenance_manifest_params* params, std::string& outManifest);
    int exportPngWithProvenance(const char* path, const es_provenance_export_params* params);
    int exportOraWithProvenance(const char* path, const es_provenance_export_params* params);
    int computeProvenanceDigest(bool withPaper, formats::PngProvenanceDigest& outDigest,
                                const std::function<void(int y, const std::uint8_t* row, int bytesPerRow)>& rowCb = {});
    int replayJournalRecords(const std::vector<JournalRecord>& records) { return replayJournal(records); }
    // Chaîne à jour jusqu'au dernier enregistrement écrit ; inactive pour un document sans genèse.
    ProvenanceChain provenanceChain() { return journal_.provenanceChain(); }

    // --- Historique ---
    int undo();
    int redo();
    int historyState() const noexcept;
    /// Identifiant de l'étape que undo() retirerait, 0 si la pile est vide. Ne relit ni n'alloue rien.
    std::uint64_t historyTopId() const noexcept;

    // --- Rendu et mémoire ---
    int glInit();
    void glRelease();
    bool renderFront(const float viewCanvasToScreen[9], const es_raw_sample* predicted, int n,
                     float* outTip = nullptr);
    void renderFull(const float viewCanvasToScreen[9]);
    void trim(int level);
    void memStats(es_mem_stats* out) const noexcept;

    struct TimelapseStats {
        std::uint64_t openNs = 0;
        std::uint64_t replayNs = 0;
        std::uint64_t composeNs = 0;
        std::uint64_t downscaleNs = 0;
        std::uint64_t closeNs = 0;
        int frames = 0;
    };

    // --- État humide unifié (indépendant du rendu) ---
    static constexpr std::size_t kMaxWetTiles = 256u;
    float sampleWetPickup(int layerId, float x, float y, float radius,
                          std::uint32_t* outPickedArgb = nullptr);
    float sampleWetPickupAt(int layerId, float x, float y, float radius,
                            double timestampMs, std::uint32_t* outPickedArgb = nullptr);
    void touchWetTile(int layerId, int tx, int ty, float wetness, std::uint32_t pigmentArgb,
                      double timestampMs = 0.0, bool hasTimestamp = false);
    void dryWetTiles(float decayFactor);
    void clearWetTiles();
    std::size_t wetTileCount() const noexcept { return wetTiles_.size(); }

    // --- Accesseurs internes pour tests ---
    static const TimelapseStats& lastGlobalTimelapseStats() noexcept;
    bool isDocumentOpen() const noexcept { return docOpen_; }
    std::uint32_t activeLayerId() const noexcept { return activeLayerId_; }
    const std::vector<LayerState>& layers() const noexcept { return layers_; }
    std::uint32_t treeRepairs() const noexcept { return treeRepairs_; }
    const TileStore* tileStore() const noexcept { return tileStore_.get(); }
    TileStore* tileStore() noexcept { return tileStore_.get(); }
    std::size_t readbackQueueSize() const noexcept { return readbackQueue_.size(); }
    // Capacité cumulée des tampons scratch de l'aperçu de la queue vive (tests : ne doit plus bouger en régime établi).
    std::size_t previewScratchCapacity() const noexcept {
        return scratchPreviewCommitted_.capacity() + scratchPreviewProvisional_.capacity() +
               scratchRawScreen_.capacity() + scratchScreenOnly_.capacity();
    }
    IoWorker& ioWorker() noexcept { return ioWorker_; }
    AsyncTilePack& tilesPack() noexcept { return tilesPack_; }
    AsyncTilePack& undoPack() noexcept { return undoPack_; }

    /// Expérimentations A/B (ES_EXPERIMENT_*), voir EngineExperiments.cpp.
    int setExperiments(std::uint32_t flags);
    /// Tuiles de calques projetés (liés ou transformés) calculées depuis la création : sert aux tests d'export.
    std::uint64_t rasterProjectionCount() const noexcept { return rasterProjectionCount_; }

private:
    bool compressInactiveLayers(std::chrono::steady_clock::time_point deadline);
    void presentFront(const float view[9], CanvasRect dirty, const Dab* screenOnly, int count);

    std::uint32_t experiments_ = 0;
    mutable std::uint64_t rasterProjectionCount_ = 0;
    CanvasRect lodDirty_{}; // zone affichée sans grain, à redessiner au lever
    struct UndoTileSnapshot {
        // Gpu (évolution 17, phase 4) : contenu gardé dans l'emplacement gpuSlot de l'atlas du rendu.
        enum class Kind : std::uint8_t { Empty, Uniform, Compressed, Raw, Spilled, Gpu };
        TileKey key = 0;
        Kind kind = Kind::Empty;
        std::uint32_t uniformColor = 0;
        std::vector<std::uint8_t> data;
        ColdHandle coldHandle = 0;
        std::int32_t gpuSlot = -1;
        std::uint64_t gpuToken = 0;   // != 0 : relecture vers le CPU en cours (éviction)
    };

    // Dans UndoEntryIndex, un couple dont la clé porte ce bit n'est pas une tuile : clé = nœud << 32, « poignée » =
    // drapeaux | (mask_default << 8). Les opérations de masque restent ainsi annulables après un checkpoint.
    static constexpr TileKey kMaskPropsPlane = TileKey{1} << 50;

    // Drapeaux et valeur par défaut d'un masque, tels qu'à restaurer par une étape d'historique.
    struct MaskProps {
        std::uint32_t id = 0;
        std::uint8_t flags = 0;          // kNodeFlagHasMask | kNodeFlagMaskEnabled
        std::uint8_t maskDefault = 255;
    };

    // Changement de structure porté par une étape (v3 : « copier / couper vers un nouveau calque »).
    // Remove : appliquer l'entrée retire le calque layerState.id ; Insert : elle le réinsère à layerIndex.
    // Les entrées avec changement de calque ne sont pas persistées dans state.bin (voir runCheckpointInternal).
    // Structure : opération de groupe (évolution 19), décrite par TreeChange et les images de tuiles d'avant.
    // Mask : seuls les drapeaux d'un masque (et ses tuiles) changent ; persistée (kMaskPropsPlane), contrairement aux
    // autres changements.
    // Props : seuls les réglages d'un calque changent (UndoEntry::props) ; persistée (state.bin v14).
    enum class LayerChange : std::uint8_t { None, Remove, Insert, Structure, Mask, Props };

    // Retour à l'arbre d'avant une opération : retirer les nœuds de `takeOut` et de `nodes`, puis replacer `nodes`
    // après `anchorId`. Les propriétés courantes d'un nœud toujours présent sont conservées (seul son parent et sa
    // place reviennent) : les réglages non annulables faits depuis ne sont pas perdus.
    struct TreeChange {
        std::vector<LayerState> nodes;
        std::vector<std::uint32_t> takeOut;
        std::uint32_t anchorId = 0;        // nœud qui précède le bloc (0 = début de liste)
        std::int32_t anchorIndex = 0;      // repli si anchorId n'existe plus
        // Calque actif d'avant, repris seulement si le calque actif est toujours celui laissé par l'opération.
        std::uint32_t activeLayerId = 0;
        std::uint32_t activeAfterId = 0;
    };

    static std::uint64_t nextStepId() noexcept {
        static std::atomic<std::uint64_t> last{0};
        return last.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    struct UndoEntry {
        // Suit l'entrée dans ses déplacements (attente de relecture, pile, échange GPU) : voir historyTopId().
        std::uint64_t stepId = nextStepId();
        std::vector<UndoTileSnapshot> tiles;
        bool spilled = false;
        bool persistedBeforeCheckpoint = false;
        std::size_t ramBytes = 0;
        LayerChange layerChange = LayerChange::None;
        LayerState layerState;
        std::int32_t layerIndex = 0;
        TreeChange tree;
        LayerPropsStep props;
        // Rejeu seulement : rétablissement abandonné par un réglage, gardé pour un REDO écrit par une ancienne appli.
        bool replayOnlyRedo = false;
        // Rejeu seulement : évincée de l'historique en direct, gardée pour les commandes d'une ancienne appli.
        bool evicted = false;
        std::vector<MaskProps> maskProps;
        bool hasCanvasResize = false;
        std::uint32_t prevCanvasW = 0;
        std::uint32_t prevCanvasH = 0;
        std::uint32_t nextCanvasW = 0;
        std::uint32_t nextCanvasH = 0;
        // Calques de texte rastérisés par l'opération de toile : métadonnées rendues à l'annulation (en mémoire
        // seulement ; un historique relu depuis state.bin ne les porte pas).
        std::vector<std::pair<std::uint32_t, TextLayerMeta>> canvasTextMetas;
        struct VectorLayerBackup {
            std::uint32_t id = 0;
            std::uint8_t kind = kNodeVector;
            bool hasVector = false;
            VectorLayerData data;
        };
        // Calques vectoriels modifiés par une opération de toile ou fusion vers le bas : état d'avant pour annulation exacte.
        std::vector<VectorLayerBackup> canvasVectorMetas;
    };

    static bool isUndoEntryPersistableInState(const UndoEntry& e) noexcept;

    // Transformation en cours (aperçu GPU, rien n'est écrit dans le magasin avant commit).
    struct TransformSession {
        bool active = false;
        std::uint32_t layerId = 0;
        SelectionDesc desc;
        CanvasRect liftBox{};        // zone soulevée (tuiles non vides ∩ sélection), en pixels de toile
        Affine m{};
        bool isMesh = false;
        MeshGrid3x3 mesh{};
        std::vector<std::uint32_t> meshPreviewTiles;
        int texel = 1;               // pixels de toile par texel de la texture d'aperçu
        bool previewReady = false;   // texture d'aperçu et tuiles vidées envoyées au rendu
    };

    struct PendingUndoEntry {
        std::uint64_t id = 0;
        std::size_t remainingTiles = 0;
        std::size_t pendingJobs = 0;   // tuiles confiées au travailleur de compression, résultat pas encore reçu
        UndoEntry entry;
    };

    struct ReadbackItem {
        ReadbackTicket ticket = 0;
        TileKey key = 0;
        std::uint64_t undoEntryId = 0;
        std::uint64_t gpuToken = 0;   // != 0 : relecture d'un emplacement de l'atlas (éviction), pas du calque actif
    };

    struct SymmetryOptions {
        int mode = ES_SYM_NONE;
        float cx = 0.0f;
        float cy = 0.0f;
        int radialCount = 0;
        float organic = 0.0f;      // variation des branches reflétées (0 = copies exactes)
        std::uint64_t seed = 0;    // graine du trait : mêmes variations en direct, en prédiction et au rejeu
    };

    // --- Helpers internes ---
    // --- Relief d'empâtement (EngineRelief.cpp) ---
    static bool reliefShown(const LayerState& layer) noexcept {
        return layer.relief && layer.kind == kNodeLayer && !layer.has_text && !layer.requiresRasterProjection();
    }
    bool activeReliefShown() const noexcept;
    void refreshReliefTiles(const std::vector<Dab>& dabs);   // mode final, après le lever
    bool reliefFits(std::uint32_t ignoredId) const noexcept;
    // Faux si une toile width × height, plus grande en tuiles, porterait les reliefs actifs au-delà du budget.
    bool reliefAllowsCanvas(int width, int height) const noexcept;
    // Après annuler / rétablir (toile ou calques revenus) : éteint les reliefs du haut qui dépassent le budget.
    bool clampReliefBudget() noexcept;
    // Hauteurs présentes, que le relief soit affiché ou non.
    bool layerHasHeights(std::uint32_t layerId) const;
    // Vrai si la tuile porte un éclairage (hauteur dans la tuile ou au bord d'une voisine) ; écrit alors 256 × 256 parts.
    bool reliefFactors(std::uint32_t layerId, int tx, int ty, std::int16_t* out) const;
    // Éclaire les octets [pStart, pEnd) de la tuile RGBA d'un calque. Sans effet si le calque n'a pas de relief.
    void applyRelief(const LayerState& layer, int tx, int ty, std::uint8_t* px,
                     std::size_t pStart = 0, std::size_t pEnd = 256u * 256u * 4u) const;
    // Mode final : le calque actif est dans la texture du rendu, son éclairage lui est superposé.
    // opacity < 0 : celle du calque et de ses groupes.
    void applyActiveReliefOverlay(int tx, int ty, int activeIdx, float opacity = -1.0f);
    // Ajoute (ou retire, à la gomme) l'épaisseur d'un trait aux tuiles touchées, avant la relecture des pixels :
    // le magasin doit porter l'état d'avant le trait. Les anciennes hauteurs rejoignent `entry`.
    void depositRelief(std::uint32_t layerId, const std::vector<Dab>& dabs, const StrokeStyle& style,
                       int tileableMode, const std::vector<std::uint32_t>& touched, UndoEntry& entry);
    bool strokeUsesRelief(std::uint32_t layerId, int preset, bool targetMask) const noexcept;

    int docStatusToEs(DocStatus s) const noexcept;
    bool backendReady() const noexcept;
    int findLayerIndex(std::uint32_t id) const noexcept;
    // Base d'écrêtage parmi les frères ; peut être un groupe isolé, jamais un groupe Transmettre.
    int findClipBaseIndex(int layerIndex) const noexcept;
    static bool isValidBlendMode(int mode) noexcept;
    static bool isValidNodeBlendMode(const LayerState& node, int mode) noexcept;
    // Visibilité effective : le nœud, ses ancêtres et les masquages de session.
    bool layerVisible(const LayerState& layer) const noexcept;

    // --- Arbre des calques (évolution 19, EngineV2.cpp) ---
    bool hasGroups() const noexcept;
    int subtreeEnd(int index) const noexcept;
    bool hasRasterLinkOutsideRange(int first, int end) const noexcept;
    // Calque lié ou transformé : ses tuiles locales ne sont pas ce qui est affiché, aucune écriture de pixels.
    bool isProjectedLayer(std::uint32_t id) const noexcept;
    // Pixels d'un calque modifiés : si des calques liés le reflètent, l'affichage sera recomposé au prochain rendu.
    void noteSourceEdit(std::uint32_t layerId) noexcept;
    int ancestorCount(int index) const noexcept;
    int groupLevels(int index) const noexcept;       // niveaux de groupes dans le sous-arbre, lui compris
    int maxGroupDepthInDocument() const noexcept;
    int pixelLayerCount() const noexcept;
    int findPixelLayerFrom(int index) const noexcept;  // premier calque à partir de index, sinon le précédent
    std::vector<int> childIndices(std::uint32_t parentId) const;
    int flatPositionForChild(std::uint32_t parentId, int rank) const;
    float ancestorOpacity(int index, bool previewOpacity = false) const noexcept;
    float effectiveLayerOpacity(const LayerState& layer, bool previewOpacity = false) const noexcept;
    void moveSubtree(int index, std::uint32_t newParentId, int rank);
    void placeBesideSource(std::uint32_t newId, std::uint32_t sourceId);
    int applyGroupOp(const LayerOpPayload& op, bool updateBackend);
    int commitGroupOp(const LayerOpPayload& op);
    int checkGroupOpState() const noexcept;
    void applyTreeChange(const TreeChange& change, TreeChange& inverse);
    void scrubLayerFromStructureHistory(std::deque<UndoEntry>& stack, std::uint32_t layerId);

    // --- Composition récursive (évolution 19, EngineV2.cpp) ---
    struct ComposeJob {
        int tx = 0;
        int ty = 0;
        std::size_t pStart = 0;          // octets de la tuile à composer : [pStart, pEnd)
        std::size_t pEnd = 0;
        int lo = 0;                      // fenêtre d'indices plats composés : [lo, hi)
        int hi = 0;
        bool filters = true;             // masquages de session, timelapse et animation ; false : document seul
        std::uint8_t* layerTile = nullptr;
        std::uint8_t* clipTile = nullptr;
        bool touched = false;
        bool previewOpacity = false;
        int activeOverrideIdx = -1;
        const std::uint8_t* activeOverrideTile = nullptr;
    };
    bool nodeShown(const ComposeJob& job, const LayerState& node) const noexcept;
    bool subtreeHasPixels(const ComposeJob& job, int groupIndex) const noexcept;
    bool subtreeAllNormal(int groupIndex) const noexcept;
    static bool hasActiveMask(const LayerState& node) noexcept;
    static bool hasMask(const LayerState& node) noexcept;
    std::uint8_t* groupBuffer(int level) const;
    void releaseGroupBuffers() const noexcept;
    const std::uint8_t* readGroupMask(const LayerState& group, int tx, int ty) const;   // 65 536 octets

    // --- Masques 8 bits (évolution 19, EngineMask.cpp) ---
    const LayerState* findNode(std::uint32_t id) const noexcept;
    // Valeurs du masque du nœud sur la tuile (65 536 octets), mask_default si la tuile est absente.
    void readMaskTile(const LayerState& node, int tx, int ty, std::uint8_t* out) const;
    // Écrit (nullptr : retire) une tuile et tient le compte des tuiles de masque.
    void storeTile(TileKey key, const std::uint8_t* pixels);
    // Écrit une tuile de masque ; retirée si elle vaut partout maskDefault.
    void writeMaskTile(TileKey key, const std::uint8_t* values, std::uint8_t maskDefault);
    // Ajoute à l'entrée l'instantané de la tuile telle qu'elle est.
    void captureInto(UndoEntry& entry, TileKey key);
    // Retire toutes les tuiles de masque du nœud, en les gardant dans l'entrée si elle est fournie.
    void eraseNodeMaskTiles(std::uint32_t nodeId, UndoEntry* entry);
    void applyAncestorMasks(TileKey colorKey, std::uint8_t* pixels) const;
    bool hasAncestorMask(int index) const noexcept;
    void convertLegacyMaskTile(const std::uint8_t* legacy, std::uint8_t* out) const noexcept;
    int applyMaskOp(const LayerOpPayload& op, bool updateBackend);
    void refreshEditTarget() noexcept;
    std::uint32_t editCarrier() const noexcept { return maskNodeId_ != 0 ? maskNodeId_ : activeLayerId_; }
    bool editingMask();
    static StrokeStyle makeMaskStrokeStyle(StrokeStyle style) noexcept;
    static std::uint32_t maskLevelColor(std::uint32_t argb, bool erase) noexcept;
    void uploadMaskSurfaceTile(const LayerState& node, int tx, int ty);
    void enterMaskSurface(std::uint32_t nodeId);
    void leaveMaskSurface();
    // Tampons (déjà dans le masque humide de l'appelant ou non) fusionnés dans le masque du nœud, une étape.
    void commitMaskStroke(std::uint32_t nodeId, const std::vector<Dab>& dabs, const CanvasRect& bounds);
    void refreshAfterMaskEdit(std::uint32_t nodeId, const std::vector<std::uint32_t>& touched,
                              const CanvasRect& bounds);
    // m' = m + (level − m) × alpha × coverage (65 536 octets) ; vrai si la tuile a changé (instantané dans entry).
    bool blendMaskTile(const LayerState& node, int tx, int ty, const std::uint8_t* coverage, std::uint8_t level,
                       std::uint8_t alpha, UndoEntry& entry);
    int executeDuplicate(const LayerOpPayload& op, bool updateBackend);
    int executeGroupMergeDown(int index, bool updateBackend);
    void flipMask(std::uint32_t nodeId, bool horizontal, UndoEntry& entry);
    void expandOriginalMask(UndoEntry& entry, const std::unordered_map<TileKey, std::size_t>& captured,
                            std::uint32_t nodeId, int tx, int ty, std::uint8_t* out);
    std::vector<std::uint8_t> originalMaskTile(UndoEntry& entry,
                                               const std::unordered_map<TileKey, std::size_t>& captured,
                                               const LayerState& node, int tx, int ty);
    template <class Renderer>
    void transformMaskTiles(std::uint32_t nodeId, Renderer& renderer, SelectionMaskCache& cache,
                            const CanvasRect& liftBox, const CanvasRect& dstRect, UndoEntry& entry,
                            std::unordered_map<TileKey, std::size_t>& captured);
    void composeSiblings(ComposeJob& job, int first, int last, std::uint8_t* acc, float opacityMul) const;
    void composeNode(ComposeJob& job, int index, std::uint8_t* acc, float opacityMul) const;
    void composeLeaf(ComposeJob& job, int index, std::uint8_t* acc, float opacityMul) const;
    void composeGroup(ComposeJob& job, int index, std::uint8_t* acc, float opacityMul) const;
    // Contenu isolé du groupe (enfants sur transparent, puis masque), dans out.
    void composeGroupContent(ComposeJob& job, int index, std::uint8_t* out) const;
    void composeGroupedRows(int tx, int ty, std::size_t pStart, std::size_t pEnd, std::uint8_t* acc,
                            std::uint8_t* layerTile, std::uint8_t* clipTile, int lo, int hi, bool filters,
                            int activeOverrideIdx = -1, const std::uint8_t* activeOverrideTile = nullptr,
                            bool previewOpacity = false) const;
    void rebuildGroupedComposite(RenderBackend::Composite which, int activeIdx);
    void applyGroupedFinalTile(ComposeJob& job, int first, int last, int activeIdx, float opacityMul,
                               const std::uint8_t* activePreviewTile, bool exact);
    bool needsFinalMode(int activeIdx, bool previewOpacity = false) const noexcept;
    bool needsGroupedFinal(int activeIdx, bool previewOpacity = false) const noexcept;
    bool hasVisibleAdjustAbove(int activeIdx) const noexcept;
    // Vrai si les tuiles finales sont composées par le moteur depuis le magasin (calque de réglage au-dessus du calque
    // actif, ou groupes sans rendu exact) : elles suivent alors les relectures, pas la texture active.
    bool finalComposedFromStore() const noexcept;
    void renumberLayers() noexcept;

    int appendJournal(RecordType type, const std::vector<std::uint8_t>& payload, std::uint64_t* outSeq = nullptr);
    // Journal d'un document neuf : PROVENANCE_GENESIS en seq = 1, sur disque avant state.bin.
    int startProvenance(const std::string& journalPath);
    // Chaîne d'un document existant, avancée sur les enregistrements postérieurs à state.bin.
    ProvenanceChain resumeProvenance(const std::vector<JournalRecord>& pending) const;
    StrokeEndPayload finishStrokeMeta();
    std::size_t collectReadyReadbacks(std::size_t maxTiles = static_cast<std::size_t>(-1));
    void collectFrameReadbacks();
    void flushAndCollectReadbacks();
    void enqueueTileReadback(TileKey key, std::uint64_t undoEntryId, ReadbackTicket ticket);

    // asyncBuffer non nul : une tuile HOT peut être confiée au travailleur ; *asyncBuffer reçoit alors le tampon
    // (à soumettre par l'appelant) et l'instantané rendu n'est qu'une place réservée.
    UndoTileSnapshot captureSnapshotFromStore(TileKey key, std::uint8_t** asyncBuffer = nullptr);
    // Travailleur de compression (évolution 17, phase 3).
    SnapshotWorker* snapshotWorker();
    void drainSnapshotWorker();
    void finishSnapshotWorker();
    void promoteCompletedUndoEntries();
    // Historique récent sur le GPU (évolution 17, phase 4).
    bool gpuHistoryUsable() const;
    bool gpuFreeSlots(std::size_t want, std::vector<int>& out);
    void syncGpuDirtyToStore(std::size_t maxTiles = static_cast<std::size_t>(-1));
    // Historique des réglages de calque (journal : voir RecordCodec.hpp, section 10).
    static LayerSettings layerSettings(const LayerState& node) noexcept;
    void pushPropsStep(const LayerPropsStep& step);
    void appendPropsEntry(const LayerPropsStep& step);
    bool movePropsStep(bool isUndo, std::uint32_t layerId);
    void finishReplay();
    int undoRedoProps(bool isUndo);
    void dropStalePropsSteps(bool isUndo);
    void applyPropsMark(const PropsMarkRecord& mark);
    bool materializeGpuEntry(UndoEntry& entry);
    bool materializeAllGpuHistory();
    static bool entryHasGpu(const UndoEntry& entry) noexcept;
    bool undoStackHasGpu() const noexcept;
    UndoTileSnapshot* findGpuSnapshotByToken(std::uint64_t token, UndoEntry** owner);
    std::size_t evictGpuHistory(bool all, std::size_t maxTiles);
    int tryGpuUndoRedo(bool isUndo);   // -1 : non applicable (chemin de référence)
    void snapshotFromPixels(const std::uint8_t* pixels, UndoTileSnapshot& snap);
    bool decodeSnapshotToPixels(const UndoTileSnapshot& snap, std::vector<std::uint8_t>& outPixels, bool& outIsEmpty);
    void enforceStepLimit(std::deque<UndoEntry>& stack) const;
    void enforceUndoLimits();
    bool spillUndoEntry(UndoEntry& entry);
    void spillAllUndoToDisk();
    void purgeLayerHistory(std::uint32_t layerId);
    void recomputeUndoRamBytes() noexcept;

    void uploadActiveLayerToBackend(bool clearEmptyTiles);
    // only : tuiles (ty << 16 | tx) à renvoyer quand seule leur découpe a changé ; nullptr = toutes.
    void syncActiveClipBase(const std::vector<std::uint32_t>* only = nullptr);
    int detachSheetRasterLink(std::uint32_t id);
    int applySheetRasterDetach(const LayerOpPayload& op, bool updateBackend);
    SheetRasterSource* sheetRasterSource(const std::string& sheet, std::uint32_t id) const;
    void projectRasterLayerTile(const LayerState& layer, int tx, int ty, std::uint8_t* output) const;
    std::function<void(int, int, std::uint8_t*)> exportProjection(const LayerState* layer) const;
    std::vector<formats::OraLayerExport> buildOraLayers(std::vector<std::unique_ptr<formats::TileSource>>& sources);
    void applyLayerMask(TileKey colorKey, std::uint8_t* pixels) const;
    // Rejeu de l'ancien LAYER_OP SetMask : même étape d'historique qu'à l'époque, masque 8 bits.
    int executeLayerMask(std::uint32_t layerId, const SelectionDesc& desc, bool updateBackend);
    mutable std::vector<std::uint8_t> layerMaskTile_;
    void rebuildComposite(RenderBackend::Composite which);
    void updateFinalTile(int tx, int ty, const std::uint8_t* activePreviewTile = nullptr);
    void composeFinalTileFromStore(int tx, int ty, int activeIdx, const std::uint8_t* activePreviewTile);
    // Relecture immédiate (bloquante) de la texture active pendant un trait que composeActiveTileWithWet ne sait pas
    // reproduire. Le magasin n'est pas modifié : il garde l'état d'avant le trait.
    bool readStrokeTileNow(int tx, int ty, std::uint8_t* out);
    bool strokePreviewIsApproximate() const noexcept;
    void updateFinalTilesForRect(const CanvasRect& r);
    void syncBackendLayersAndComposites();
    void restoreActiveTilesInRect(const CanvasRect& r);

    static int symmetryBranchCount(const SymmetryOptions& sym) noexcept;
    static SymmetryOptions symmetryOf(const StrokeBeginPayload& stroke) noexcept;
    static Dab transformDabForBranch(const Dab& d, const SymmetryOptions& sym, int branch) noexcept;
    static void expandSymmetryDabs(const std::vector<Dab>& in, const SymmetryOptions& sym, std::vector<Dab>& out);
    static void collectTouchedTiles(const std::vector<Dab>& dabs, std::uint32_t canvasW, std::uint32_t canvasH,
                                        std::vector<std::uint32_t>& out, int tileableMode = 0);
    static std::vector<std::uint32_t> collectTouchedTiles(const std::vector<Dab>& dabs, std::uint32_t canvasW, std::uint32_t canvasH,
                                                            int tileableMode = 0);
    bool tryApplyQuickShape();
    void renderQuickShapeSamples(const std::vector<BrushSample>& gen);
    void refreshQuickShape();

    int applyLayerOp(const LayerOpPayload& op, bool updateBackend);
    int applyUndoRedo(bool isUndo);
    int replayJournal(const std::vector<JournalRecord>& records);
    // Rejeu incrémental de records[begin, end) sans réinitialiser (fin sur une frontière d'étape).
    int writeVariant(std::vector<JournalRecord> records, const Digest256& parentHead, const char* destDir);
    int replayRecords(const std::vector<JournalRecord>& records, std::size_t begin, std::size_t end);
    int replaySingleStroke(const StrokeBeginPayload& beginData, const std::vector<StrokeSample>& samples);
    int replaySingleRecord(const JournalRecord& rec, bool& inStroke, StrokeBeginPayload& strokeBegin,
                           std::vector<StrokeSample>& strokeSamples, bool& outStepCompleted);

    void composeTile(int tx, int ty, std::uint8_t* outPremul, bool withPaper) const;
    void composeTileRowsWithScratch(int tx, int ty, int ly0, int ly1,
                                    std::uint8_t* outPremul, bool withPaper,
                                    std::vector<std::uint8_t>& layerTile,
                                    std::vector<std::uint8_t>& clipTile,
                                    int firstLayer = 0, int endLayer = -1,
                                    int activeOverrideIdx = -1,
                                    const std::uint8_t* activeOverrideTile = nullptr,
                                    bool previewOpacity = false) const;
    void composeStripRows(int cy0, int rows, bool withPaper, std::uint8_t* stripPremul,
                          std::vector<std::uint8_t>& compTile,
                          std::vector<std::uint8_t>& layerTile,
                          std::vector<std::uint8_t>& clipTile) const;
    struct LiveThumbnail {
        int maxSide = 0;   // côté demandé au départ : le tampon de l'appelant est dimensionné sur lui
        int width = 0;
        int height = 0;
        int canvasW = 0;
        int canvasH = 0;
        int nextTile = 0;
        std::vector<std::uint64_t> acc;
        std::vector<std::uint8_t> compTile, layerTile, clipTile;
    };
    std::unique_ptr<LiveThumbnail> liveThumbnail_;
    void accumulateScaledTile(const std::uint8_t* compTile, int tx, int ty, int rStart, int rEnd, int scaledW,
                              int scaledH, int y0, int h, std::uint64_t* acc) const;
    static void resolveScaledPixels(const std::uint64_t* acc, std::size_t pixels, std::uint8_t* outRgba);
    int renderScaledBand(int scaledW, int scaledH, int y0, int h, std::uint8_t* outRgba,
                         std::uint64_t* outComposeNs = nullptr,
                         std::uint64_t* outDownscaleNs = nullptr) const;
    int executeFill(std::uint32_t layerId, float cx, float cy, std::uint32_t argb,
                    float tolerance, int gapPx, bool referenceAll,
                    bool recordUndo, bool updateBackend, const SelectionDesc& sel, bool targetMask = false,
                    int underPx = 0);
    int executeImportImage(const std::uint8_t* rgba, int w, int h, int mode,
                           std::uint32_t layerId, std::int32_t insertIndex, bool updateBackend, int x, int y,
                           std::uint64_t flatIndexSeq = 0);
    int applyFlatRecolor(const LayerOpPayload& op, bool updateBackend, bool record = false);
    int replayImportRecord(const ImportPayload& imp, std::uint64_t seq);

    // --- v3 : sélection et transformation (EngineSelection.cpp) ---
    int executeSelectionErase(std::uint32_t layerId, const SelectionDesc& desc, bool updateBackend,
                              bool targetMask = false);
    int executeSelectionToLayer(std::uint32_t layerId, std::uint32_t newLayerId, bool cut,
                                const SelectionDesc& desc, bool updateBackend);
    int executeTransform(std::uint32_t layerId, const Affine& m, const SelectionDesc& desc, bool updateBackend,
                         std::vector<std::uint32_t>* outTouched, bool withMask = false);
    int executeTransformMesh(std::uint32_t layerId, const MeshGrid3x3& mesh, const SelectionDesc& desc, bool updateBackend,
                             std::vector<std::uint32_t>* outTouched, bool preview = false, bool withMask = false);
    CanvasRect computeLiftBox(std::uint32_t layerId, const SelectionDesc& desc, SelectionMaskCache& cache);
    void spillGrowingEntry(UndoEntry& entry);
    void refreshBackendAfterTileEdits(std::uint32_t layerId, const std::vector<std::uint32_t>& packedTiles);
    void uploadTilesFromStore(std::uint32_t layerId, const std::vector<std::uint32_t>& packedTiles);
    bool transformSetupPreview();
    // Voile hors sélection (EngineSelection.cpp)
    void refreshSelectionVeil(bool force = false);
    void veilUploadTile(int tx, int ty, SelectionMaskCache& cache);
    void veilWarpMesh();
    void veilFollowTransform();
    void transformRenderMeshPreview();
    void transformRestoreMeshPreview();
    void transformTeardownPreview();
    CanvasRect transformPreviewDirty() const;
    bool guardNoTransform() const noexcept { return !transform_.active; }

    void abortProvisionalStroke(bool writeJournal);
    int runCheckpointInternal();
    void resetDocumentState(bool resetBackend = true) noexcept;

    CanvasRect computeDabBounds(const Dab* dabs, int n) const noexcept;
    CanvasRect computeDabBoundsForMode(const Dab* dabs, int n, int tileableMode) const noexcept;
    static CanvasRect unionRect(const CanvasRect& a, const CanvasRect& b) noexcept;
    CanvasRect clipToCanvas(const CanvasRect& r) const noexcept;
    void flushPendingWetDabs();
    void composeActiveTileWithWet(int tx, int ty, const std::uint8_t* activePreviewTile,
                                  std::uint8_t* outTile) const;
    void clearLiquifySession() noexcept;
    void populateCloneSourceTiles();

    // --- v3 partie C : peindre dans la sélection (EngineSelection.cpp) ---
    // La sélection active au début d'un trait le limite jusqu'à sa fin (elle ne peut pas changer pendant un trait).
    // Le rendu multiplie le masque humide (fusion et aperçu) et l'estompe par la couverture, tuile par tuile.
    void beginSelectionPaint(const SelectionDesc& desc);
    void ensureSelectionTiles(const CanvasRect& r);          // envoie au rendu la couverture des tuiles de r
    void ensureSelectionTilesForDabs(const Dab* dabs, int n);
    void endSelectionPaint();

    es_config cfg_{};
    RenderBackend* backend_ = nullptr;
    std::uint16_t tilesX_ = 0;
    std::uint16_t tilesY_ = 0;

    // Budgets de travail de fond, réglés par setPerfProfile (valeurs par défaut = constantes ci-dessus).
    std::size_t readbackPerFrame_ = kMaxReadbackTilesPerFrame;
    std::size_t readbackHighWater_ = kReadbackHighWater;
    std::size_t undoRamBytesMax_ = kMaxUndoRamBytes;
    std::uint32_t pboRing_ = kDefaultPboRing;
    std::uint32_t workerBuffers_ = 0;   // phase 3 : sans effet pour l'instant
    std::uint32_t gpuUndoTiles_ = 0;    // phase 4 : sans effet pour l'instant
    std::unique_ptr<SnapshotWorker> snapshotWorker_;
    std::unordered_set<TileKey> gpuDirtyKeys_;   // tuiles du calque actif dont le magasin a du retard sur le GPU
    std::uint64_t nextGpuToken_ = 1;
    std::vector<int> scratchGpuSlots_;
    std::vector<char> scratchGpuSlotUsed_;
    std::vector<SnapshotWorker::Result> scratchWorkerResults_;
    bool glInitDone_ = false;           // vrai dès le premier glInit réussi : le profil n'est plus modifiable

    bool docOpen_ = false;
    std::string docDir_;
    mutable std::map<std::pair<std::string, std::uint32_t>, std::unique_ptr<SheetRasterSource>> sheetRasterSources_;
    // Un seul thread d'écriture par document, un seul écrivain par fichier (checkpoint compris).
    IoWorker ioWorker_;
    AsyncTilePack tilesPack_{ioWorker_};
    AsyncTilePack undoPack_{ioWorker_};
    bool checkpointDue_ = false;
    JournalWriter journal_;
    std::unique_ptr<TileStore> tileStore_;
    std::atomic<const TileStore*> atomicTileStore_{nullptr};

    DocState committedState_{};
    std::vector<LayerState> layers_;
    std::vector<std::uint32_t> groupHidden_;
    // Calques à ne pas composer (rendu du timelapse seulement) ; recopiés dans le moteur temporaire du rejeu.
    std::vector<std::uint32_t> composeHidden_;
    std::vector<std::uint32_t> timelapseHidden_;
    std::uint32_t nextLayerId_ = 1;
    std::string copySuffix_ = "copie";
    std::uint32_t activeLayerId_ = 1;

    // Groupes (évolution 19) : limites de l'appareil et tampons de composition, un par niveau de groupe, alloués à la
    // première tuile qui en a besoin puis réutilisés (libérés par trim(2) et à la fermeture).
    es_limits limits_{4u, 24u};
    std::uint32_t treeRepairs_ = 0;
    mutable std::array<std::vector<std::uint8_t>, kGroupDepthHardMax> groupBuffers_;
    mutable std::vector<std::uint8_t> groupMaskTile_;
    mutable std::vector<std::uint8_t> groupLayerScratch_;
    mutable std::vector<std::uint8_t> groupClipScratch_;
    mutable std::atomic<std::uint32_t> groupBufferBytes_{0};
    std::atomic<std::uint32_t> maskTiles_{0};
    mutable std::vector<std::uint8_t> reliefWindow_;    // hauteurs d'une tuile et de sa bordure
    mutable std::vector<std::uint8_t> reliefSource_;    // tuile de hauteur lue
    mutable std::vector<std::int16_t> reliefFactors_;
    // Voiles du calque actif gardés pendant un trait (les hauteurs ne changent qu'au lever), 16 au plus.
    std::unordered_map<std::uint32_t, std::vector<std::uint8_t>> reliefOverlayCache_;
    std::vector<std::uint8_t> reliefOverlay_;
    bool reliefLift_ = false;   // passe unique au lever : pas de rafraîchissement tuile par tuile

    // Cible d'édition (état de session, évolution 19).
    int editTarget_ = ES_TARGET_PIXELS;
    std::uint32_t maskNodeId_ = 0;       // porteur choisi par es_edit_target_set_node (0 = calque actif)
    std::uint32_t targetActiveId_ = 0;   // calque actif au moment du réglage
    bool maskSurfaceLive_ = false;       // le rendu affiche lui-même la cible Masque (texture `active` = masque)
    bool strokeTargetMask_ = false;
    bool strokeDeferred_ = false;        // trait dans un masque sans affichage en direct : rien au rendu avant le lever
    std::vector<std::uint8_t> maskScratch_;

    std::uint64_t nextSeq_ = 1;
    std::uint64_t lastCompletedSeq_ = 0;

    // Authenticité (évolution 20). La chaîne elle-même vit dans journal_.
    bool provenanceEnabled_ = true;   // faux : moteurs temporaires de rejeu (aperçu, timelapse)
    GenesisMode genesisMode_ = GenesisMode::Blank;   // genèse du prochain document créé (variante)
    Digest256 genesisStateHash_{};
    std::uint32_t provenanceSessionIndex_ = 0;
    bool provenanceSessionOpen_ = false;
    std::string provenanceEngineVersion_;
    std::string provenancePlatform_;
    struct StrokeInputMeta {
        std::uint8_t flags = 0;
        std::uint32_t monoDurationMs = 0;
        std::uint32_t interStrokePauseMs = 0;
    };
    StrokeInputMeta nextStrokeMeta_{};
    StrokeInputMeta strokeMeta_{};
    std::chrono::steady_clock::time_point strokeBeganAt_{};
    std::chrono::steady_clock::time_point lastStrokeEndedAt_{};
    bool hasLastStrokeEnd_ = false;
    std::uint32_t strokesSinceCheckpoint_ = 0;
    std::unordered_set<TileKey> dirtyKeys_;
    std::vector<JournalRecord> deferredReplay_;

    // --- Options globales du moteur (v2) ---
    SymmetryOptions symmetry_{};
    float inputStringPullDp_ = 0.0f;
    bool tailFromPendingStart_ = true;
    float stabilization_ = 0.0f;
    float simSpeedMin_ = 0.0f, simSpeedRange_ = 0.0f;   // 0 : valeurs de InputProfile
    ShadingStage shading_{};
    bool quickShapeEnabled_ = false;
    PresentOptions presentOptions_{};
    struct BrushTip {
        int w = 0;
        int h = 0;
        std::vector<std::uint8_t> alpha;
    };
    // Partagé avec les moteurs temporaires ; indépendant du document ouvert.
    std::unordered_map<int, std::shared_ptr<const BrushTip>> brushTips_;
    mutable std::vector<std::uint8_t> exportPaperTile_;
    mutable std::uint32_t exportPaperColor_ = 0;
    mutable float exportPaperGrain_ = -1.0f;
    AnimationOptions animationOptions_{};
    bool shouldComposeLayer(std::uint32_t layerId, std::uint32_t& outTintRgb, float& outOpacityMul) const noexcept;
    bool finalMode_ = false;
    bool linkedDisplayStale_ = false;
    bool groupedFinal_ = false;
    bool groupedFinalFallback_ = false;   // rendu groupé refusé par le backend : composition depuis le magasin
    bool replaying_ = false;              // rejeu du journal : l'écran est resynchronisé en bloc ensuite
    CanvasRect finalDirtyRect_{};

    // --- Sélection (v3) : description non persistée, et transformation en cours ---
    SelectionDesc selection_{};
    TransformSession transform_{};

    // Voile hors sélection : opacité voulue, état côté rendu, sélection dont la couverture y est envoyée et tuiles
    // possiblement non nulles (veilBox_), avec la nature de chaque tuile envoyée (0 vide, 1 pleine, 2 autre).
    float veilAlpha_ = 0.0f;
    bool veilBackendOn_ = false;
    bool veilHasDesc_ = false;
    SelectionDesc veilDesc_{};
    CanvasRect veilBox_{};
    std::unordered_map<std::uint32_t, std::uint8_t> veilTileKind_;

    // Peindre dans la sélection : copie de la sélection du trait en cours, son cache de masques (qui la référence),
    // et les tuiles déjà envoyées au rendu pour ce trait.
    SelectionDesc strokeSelection_{};
    std::unique_ptr<SelectionMaskCache> strokeSelCache_;
    std::unordered_set<std::uint32_t> strokeSelUploaded_;
    bool strokeSelActive_ = false;

    // --- Trait actif ---
    bool strokeActive_ = false;
    InputStage input_{};
    StrokeBuilder strokeBuilder_{};
    std::uint32_t strokeLayerId_ = 0;
    int strokeBrush_ = ES_BRUSH_PENCIL;
    bool strokeIsDirect_ = false;
    float strokeSmudgeStrength_ = 0.6f;
    bool strokeReadsTexture_ = false;   // trait fusionné dont la texture active fait foi (voir readStrokeTileNow)
    BrushParams strokeParams_{};
    std::uint32_t strokeColor_ = 0xFF000000u;
    float strokeOpacity_ = 1.0f;
    std::uint64_t strokeSeed_ = 0;
    SymmetryOptions strokeSymmetry_{};
    float strokeStabilization_ = 0.0f;
    bool strokeQuickShapeEnabled_ = false;
    bool strokeQuickShapeApplied_ = false;
    // Édition de la forme redressée tant que le doigt reste posé (coordonnées de toile).
    QuickShapeResult strokeShape_{};
    std::vector<BrushSample> strokeEditedShapeSamples_; // forme à réécrire dans le journal après édition
    bool strokeShapeMoved_ = false;    // le doigt a quitté la zone morte d'édition
    bool strokeConstrained_ = false;   // second doigt posé
    float strokeShapeAnchorX_ = 0.0f;
    float strokeShapeAnchorY_ = 0.0f;
    float strokeShapeAnchorSx_ = 0.0f;   // même ancre en pixels d'écran (zone morte d'édition)
    float strokeShapeAnchorSy_ = 0.0f;
    std::size_t strokeQuickShapeTriedCount_ = 0;   // nombre de points lors de la dernière détection tentée
    float strokeFingerX_ = 0.0f;
    float strokeFingerY_ = 0.0f;
    std::size_t directStampedCount_ = 0;
    float strokeView_[9] = {1.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f};
    struct WetTileState {
        std::uint64_t tileKey = 0;
        float wetness = 0.0f;
        std::uint32_t pigmentArgb = 0;
        std::uint64_t lastTouchSeq = 0;
        double depositedMs = 0.0;
        bool hasTimestamp = false;
    };
    static constexpr double kWetDryTimeMs = 3000.0;
    std::unordered_map<std::uint64_t, WetTileState> wetTiles_;
    std::uint64_t wetTouchSeq_ = 0;
    static std::uint64_t makeWetTileKey(int layerId, int tx, int ty) noexcept;
    void evictOldestWetTileIfNeeded();
    void importWetTileEntries(const std::vector<WetTileEntry>& tiles);
    bool strokeDepositsMoisture_ = false;
    float strokeWetPickup_ = 0.0f;
    int fillUnderPx_ = 0;
    std::vector<WetSpot> strokeWetMap_;   // non vide : mélange évolutif (specs/evolutions/22)
    std::vector<WetSpot> wetSpotsOf(int layerId, double timestampMs) const;
    // Copies des tampons dont le flow porte la part de mélange locale : à passer à stampDirect avec une force de 1.
    std::vector<Dab> evolvingMixDabs(const std::vector<Dab>& dabs, const std::vector<WetSpot>& map, int branches,
                                     const BrushParams& params, float pickup, int tileableMode) const;
    void stampEvolvingMix(const std::vector<Dab>& mixed, int branches, const StrokeStyle& style);
    RawSample strokeFirstRaw_{};
    float strokeWetSampleX_ = 0.0f;
    float strokeWetSampleY_ = 0.0f;
    bool strokeHadAdd_ = false;
    float strokeLastPressure_ = 0.5f;
    CanvasRect strokeBounds_{};
    CanvasRect strokeFrameDirty_{};
    CanvasRect strokePrevScreenOnlyBounds_{};
    CanvasRect postStrokeDirty_{};
    bool strokePresentedAnyFrame_ = false;
    std::vector<Dab> strokePendingWetDabs_;
    std::vector<Dab> strokeWetDabs_;
    std::vector<Dab> scratchCommitted_;
    std::vector<Dab> scratchPreviewCommitted_;   // aperçu de la queue vive (renderFront), capacité réutilisée
    std::vector<Dab> scratchPreviewProvisional_;
    std::vector<Dab> scratchSymDabs_;
    std::vector<Dab> scratchRawScreen_;
    std::vector<Dab> scratchScreenOnly_;
    std::vector<StrokeSample> scratchBatchFiltered_;
    std::vector<StrokeSample> scratchStepFiltered_;
    std::vector<RawSample> scratchRawPredicted_;
    std::vector<StrokeSample> scratchPreviewFiltered_;
    std::vector<BrushSample> scratchBrushSamples_;
    std::vector<Dab> scratchEndAllDabs_;
    std::vector<std::uint32_t> scratchTouchedTiles_;
    std::vector<Dab> strokeProvisionalDabs_;
    std::vector<BrushSample> strokeBrushSamples_;

    // --- Relectures et historique ---
    std::deque<ReadbackItem> readbackQueue_;
    std::unordered_map<TileKey, std::uint32_t> pendingCountPerKey_;
    std::deque<PendingUndoEntry> pendingUndoEntries_;
    std::uint64_t nextUndoEntryId_ = 1;

    std::deque<UndoEntry> undoStack_;
    std::deque<UndoEntry> redoStack_;
    std::size_t undoRamBytesCur_ = 0;
    std::atomic<std::uint32_t> undoRamBytesAtomic_{0};
    std::atomic<std::uint32_t> readbackPendingAtomic_{0};

    // Tampons temporaires réutilisables (thread GL uniquement)
    std::vector<std::uint8_t> scratchTileA_;
    std::vector<std::uint8_t> scratchTileB_;
    std::vector<std::uint8_t> scratchCompress_;

    std::string assetSourceDir_;
    std::int32_t referenceLayerId_ = -1;
    struct TimelapseState;
    struct TimelapseDeleter {
        void operator()(TimelapseState* p) const noexcept;
    };
    std::unique_ptr<TimelapseState, TimelapseDeleter> timelapse_;

    // Aperçus de la frise : moteur temporaire persistant (cf. HistoryPreview.hpp).
    friend class HistoryPreviewCache;
    friend struct EngineTileableTestAccess;
    std::unique_ptr<HistoryPreviewCache> historyPreview_;
    int commitForkLayer(ForkLayerRecord& rec);
    int commitSelectiveUndo(const SelectiveUndoRecord& rec);
    int executeForkLayer(const ForkLayerRecord& rec, bool updateBackend);
    int executeSelectiveUndo(const SelectiveUndoRecord& rec, bool updateBackend);
    int executeLayerExtra(const LayerExtraRecord& rec, bool updateBackend);
    int executeAdjustColor(const AdjustColorRecord& rec, bool updateBackend);
    int executeGradient(const GradientRecord& rec, bool updateBackend);
    int executePattern(const PatternRecord& rec, bool updateBackend);
    int executeText(const TextRecord& rec, bool updateBackend);
    int executeLiquify(const LiquifyRecord& rec, bool recordUndo, bool updateBackend);
    int executeAdjustV2(const AdjustV2Record& rec, bool recordUndo, bool updateBackend);
    int executeAdjustLayer(const AdjustLayerRecord& rec, bool recordUndo, bool updateBackend);
    int executeCanvasOp(const CanvasOpRecord& rec, bool recordUndo, bool updateBackend);
    bool hasUnmovableLayer() const noexcept;
    int executeTextLayer(const TextLayerRecord& rec, bool recordUndo, bool updateBackend);
    int executeVectorOp(const VectorOpRecord& rec, bool recordUndo, bool updateBackend);
    void rasterizeVectorLayerTiles(std::uint32_t layerId, const void* dirtyBoundsPtr,
                                   UndoEntry* undoEntry, bool updateBackend);
    void commitVectorStroke(const CanvasRect& clearRect);
    // Un calque vectoriel se re-rastérise depuis sa géométrie : des pixels écrits à côté seraient perdus.
    bool isVectorLayer(std::uint32_t layerId) const noexcept;
    bool pathsCoverLayerPixels(std::uint32_t layerId, const std::vector<VectorPath>& paths) const;
    void applyVectorStroke(std::uint32_t layerId, const std::vector<BrushSample>& samples,
                           int preset, const BrushParams& params, std::uint32_t color,
                           float opacity, const SymmetryOptions& sym,
                           bool vectorCut, bool recordUndo, bool updateBackend);
    int vectorEraserSkipped_ = 0;
    bool cutsVectorPaths(std::uint32_t layerId, int brush, bool mask) const noexcept;
    int applyShadePass(const LayerOpPayload& op, bool updateBackend);
    int renderShadow(const LayerOpPayload& op, std::vector<TileKey>& written);
    void commitShadow(const LayerOpPayload& op, const std::vector<TileKey>& written, bool updateBackend);
    void rasterizeTextLayerToTiles(std::uint32_t layerId, const TextLayerMeta& meta, UndoEntry* undoEntry);
    void clearLayerPixelTiles(std::uint32_t layerId, UndoEntry* undoEntry);
    void applyAdjustLayerToTileRange(const LayerState& adjLayer, int tx, int ty, std::size_t pStart, std::size_t pEnd,
                                     std::uint8_t* acc, std::uint8_t* tmpTile, std::uint8_t* maskTile,
                                     bool previewOpacity = false) const;
    std::vector<WetTileEntry> collectWetTilesForSave() const;

    int tileableMode_ = 0;
    CloneSourceRecord cloneSource_{};
    bool cloneOffsetSet_ = false;
    float cloneOffsetX_ = 0.0f;
    float cloneOffsetY_ = 0.0f;
    bool adjustPreviewActive_ = false;
    es_adjust_v2 adjustPreview_{};

    // Session Liquify Reconstruct (#45)
    bool liquifySessionActive_ = false;
    std::uint32_t liquifyLayerId_ = 0;
    std::unordered_map<TileKey, UndoTileSnapshot> liquifyRefTiles_;
    std::size_t liquifyRefBytes_ = 0;

    struct LiquifyPreview {
        struct Tile {
            std::vector<std::uint8_t> pixels;
            std::uint64_t used = 0;
        };
        std::uint32_t layerId = 0;
        int mode = -1;
        float radius = 0.0f;
        float strength = 0.0f;
        int done = 0;
        std::uint64_t clock = 0;
        std::unordered_map<TileKey, Tile> tiles;
        std::unordered_set<std::uint32_t> shown;   // (ty << 16) | tx envoyées au rendu
    } liquifyPreview_;
    std::size_t liquifyPreviewPeak_ = 0;
    int checkLiquify(int mode, float radiusPx, float strength, const float* xy, const float* pressure,
                     int nPoints) const;
    void discardLiquifyPreview() noexcept;

    // Aperçu d'opacité de calque (P3.1)
    std::uint32_t opacityPreviewLayerId_ = 0;
    float opacityPreviewValue_ = -1.0f;

    // Aimantation grille & papier importé (Wave 2/3)
    void syncGridSnapToInput() noexcept;
    bool gridSnapEnabled_ = false;
    int gridSnapType_ = ES_GRID_NONE;
    float gridSnapSpacingPx_ = 64.0f;
    bool importedPaperPresent_ = false;
    std::uint32_t importedPaperArgb_ = 0xFFF7F4EEu;
    float importedPaperStrength_ = 0.0f;
    std::string importedPaperGrainId_;
};

} // namespace esquisse
