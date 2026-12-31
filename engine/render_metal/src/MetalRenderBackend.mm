// Rendu Metal d'Esquisse, miroir de engine/render_gles/src/GlesRenderBackend.cpp. Compilé avec ARC.
//
// Ordre GPU : tout passe par une seule file. Les envois du CPU transitent par des tampons réutilisés puis sont copiés
// par la file, jamais par replaceRegion (une commande encore en attente lirait le nouveau contenu).
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <vector>

#include "MetalRenderBackend.hpp"
#include "MetalShaderTypes.h"
#include "esquisse_metal.h"
#include "core/Mosaic.hpp"
#include "render_cpu/PixelMath.hpp"
#include "tiles/TileConstants.hpp"

#ifdef ESQ_EMBEDDED_METALLIB
#include "esq_metallib.h" // engine/render_metal/CMakeLists.txt : MetalShaders.metal compilé puis embarqué
#endif

#if !__has_feature(objc_arc)
#error "MetalRenderBackend.mm se compile avec -fobjc-arc"
#endif

namespace esquisse {

namespace {

constexpr int kTileSize = static_cast<int>(kTileWidth);
constexpr int kCommitChunk = 1024;
constexpr int kDirectChunkSize = kTileSize - 2; // marge de 1 px pour l'interpolation bilinéaire
constexpr int kRingSizeDefault = 8;             // le profil d'appareil le règle avant init()
constexpr int kRingSizeMin = 4;
constexpr int kRingSizeMax = 32;
constexpr int kStagingChunks = 4;               // au moins 2 : voir stage()
constexpr std::size_t kStagingChunkBytes = 2u * 1024u * 1024u;
constexpr std::size_t kStagingAlign = 256;
constexpr std::size_t kMaxInFlight = 64;
constexpr NSUInteger kThreadsPerGroup = 8;

static_assert(sizeof(Dab) == 28, "Dab doit avoir la disposition de EsqDab (MetalShaders.metal)");
static_assert(offsetof(Dab, angle) == 16, "Dab::angle doit suivre Dab::flow");
static_assert(offsetof(Dab, tipShape) == 24, "Dab::tipShape doit suivre Dab::aspect");
static_assert(offsetof(Dab, colourJitter) == 25, "Dab::colourJitter doit suivre Dab::tipShape");

void unpackColorRgb(std::uint32_t rgba, float out[3]) noexcept {
    out[0] = static_cast<float>((rgba >> 16) & 0xFFu) / 255.0f;
    out[1] = static_cast<float>((rgba >> 8) & 0xFFu) / 255.0f;
    out[2] = static_cast<float>(rgba & 0xFFu) / 255.0f;
}

bool invertMat3f(const float m[9], float inv[9]) noexcept {
    const double c00 = static_cast<double>(m[4]) * m[8] - static_cast<double>(m[5]) * m[7];
    const double c01 = static_cast<double>(m[5]) * m[6] - static_cast<double>(m[3]) * m[8];
    const double c02 = static_cast<double>(m[3]) * m[7] - static_cast<double>(m[4]) * m[6];
    const double det = static_cast<double>(m[0]) * c00 + static_cast<double>(m[1]) * c01 +
                       static_cast<double>(m[2]) * c02;
    if (std::abs(det) < 1e-12) {
        return false;
    }
    const double invDet = 1.0 / det;
    inv[0] = static_cast<float>(c00 * invDet);
    inv[1] = static_cast<float>((static_cast<double>(m[2]) * m[7] - static_cast<double>(m[1]) * m[8]) * invDet);
    inv[2] = static_cast<float>((static_cast<double>(m[1]) * m[5] - static_cast<double>(m[2]) * m[4]) * invDet);
    inv[3] = static_cast<float>(c01 * invDet);
    inv[4] = static_cast<float>((static_cast<double>(m[0]) * m[8] - static_cast<double>(m[2]) * m[6]) * invDet);
    inv[5] = static_cast<float>((static_cast<double>(m[2]) * m[3] - static_cast<double>(m[0]) * m[5]) * invDet);
    inv[6] = static_cast<float>(c02 * invDet);
    inv[7] = static_cast<float>((static_cast<double>(m[1]) * m[6] - static_cast<double>(m[0]) * m[7]) * invDet);
    inv[8] = static_cast<float>((static_cast<double>(m[0]) * m[4] - static_cast<double>(m[1]) * m[3]) * invDet);
    return true;
}

void transformPoint2D(const float m[9], float x, float y, float& ox, float& oy) noexcept {
    const float w = m[6] * x + m[7] * y + m[8];
    if (std::abs(w) < 1e-6f) {
        ox = 0.0f;
        oy = 0.0f;
        return;
    }
    ox = (m[0] * x + m[1] * y + m[2]) / w;
    oy = (m[3] * x + m[4] * y + m[5]) / w;
}

float computeViewZoom(const float* view, int canvasW, int canvasH) noexcept {
    const float cx = static_cast<float>(canvasW) * 0.5f;
    const float cy = static_cast<float>(canvasH) * 0.5f;
    float p0x = 0.0f, p0y = 0.0f;
    float pxx = 0.0f, pxy = 0.0f;
    float pyx = 0.0f, pyy = 0.0f;
    transformPoint2D(view, cx, cy, p0x, p0y);
    transformPoint2D(view, cx + 1.0f, cy, pxx, pxy);
    transformPoint2D(view, cx, cy + 1.0f, pyx, pyy);
    const float sx = std::hypot(pxx - p0x, pxy - p0y);
    const float sy = std::hypot(pyx - p0x, pyy - p0y);
    return std::min(sx, sy);
}

void unpackTileRows(const std::uint8_t* src, int copyW, int copyH, int localX, int localY,
                    std::uint8_t* dst) noexcept {
    std::memset(dst, 0, kTileBytes);
    if (copyW <= 0 || copyH <= 0) {
        return;
    }
    const std::size_t rowBytes = static_cast<std::size_t>(copyW) * kTileChannels;
    for (int row = 0; row < copyH; ++row) {
        std::memcpy(dst + (static_cast<std::size_t>(localY + row) * kTileWidth + static_cast<std::size_t>(localX)) *
                              kTileChannels,
                    src + static_cast<std::size_t>(row) * rowBytes, rowBytes);
    }
}

// Extrait un rectangle d'une tuile (stride 256 px) vers des lignes jointives.
void packTileRows(const std::uint8_t* tile, int localX, int localY, int copyW, int copyH, std::size_t bytesPerPixel,
                  std::uint8_t* dst) noexcept {
    const std::size_t rowBytes = static_cast<std::size_t>(copyW) * bytesPerPixel;
    for (int row = 0; row < copyH; ++row) {
        std::memcpy(dst + static_cast<std::size_t>(row) * rowBytes,
                    tile + (static_cast<std::size_t>(localY + row) * kTileWidth + static_cast<std::size_t>(localX)) *
                               bytesPerPixel,
                    rowBytes);
    }
}

void packTileAlpha(const std::uint8_t* rgba, int localX, int localY, int copyW, int copyH,
                   std::uint8_t* dst) noexcept {
    for (int row = 0; row < copyH; ++row) {
        const std::size_t srcRow = static_cast<std::size_t>(localY + row) * kTileWidth;
        for (int col = 0; col < copyW; ++col) {
            dst[static_cast<std::size_t>(row) * static_cast<std::size_t>(copyW) + static_cast<std::size_t>(col)] =
                rgba[(srcRow + static_cast<std::size_t>(localX + col)) * kTileChannels + 3];
        }
    }
}

class MetalRenderBackendImpl final : public MetalRenderBackend {
public:
    explicit MetalRenderBackendImpl(id<MTLDevice> device) : device_(device), queue_([device newCommandQueue]) {
        passDesc_ = [MTLRenderPassDescriptor renderPassDescriptor];
    }
    ~MetalRenderBackendImpl() override {
        release();
    }

    bool valid() const noexcept { return device_ != nil && queue_ != nil; }

    MetalCapabilities capabilities() const override { return caps_; }
    void setLayer(void* caMetalLayer) override;
    void setSurfaceSize(int width, int height) override;
    bool readSurface(std::uint8_t* rgbaOut) override;
    void releaseMemory() override;

    bool init(int canvasW, int canvasH) override;
    void release() override;
    bool ready() const override { return ready_; }

    void uploadActiveTile(int tx, int ty, const std::uint8_t* pixels) override;

    void beginStroke(const StrokeStyle& style) override;
    void stampWet(const Dab* dabs, int n) override;
    void clearWet(const CanvasRect& r) override;
    void restartStrokeDabCounter() noexcept override { strokeDabCounter_ = 0; }
    void commitWet(const CanvasRect& r) override;

    bool registerBitmapTip(std::int32_t id, const std::uint8_t* alpha, int w, int h) override;
    void unregisterBitmapTip(std::int32_t id) override;
    void clearBitmapTips() override;
    void setExtendedBrushDynamics(const BrushParams& params, std::uint64_t seed = 0) override;
    void setCloneSource(float srcX, float srcY, int layerId, bool aligned) override;
    void clearCloneSource() override;
    void setCloneSourceTile(int tx, int ty, const std::uint8_t* pixels) override;
    void clearCloneSourceTiles() override;
    void setCloneActiveBrush(bool active) noexcept override;
    bool cloneOffset(float& x, float& y) const noexcept override;
    void setCloneOffset(float x, float y) noexcept override;
    bool hasCloneSource() const noexcept override { return cloneActive_; }
    void stampClone(const Dab* dabs, int n) override;
    void setTileablePreview(bool enabled) noexcept override { setTileableMode(enabled ? 1 : 0); }
    bool tileablePreview() const noexcept override { return tileableMode_ != 0; }
    void setTileableMode(int mode) noexcept override;
    int tileableMode() const noexcept override { return tileableMode_; }

    ReadbackTicket requestReadback(int tx, int ty) override;
    bool pollReadback(ReadbackTicket t, std::uint8_t* out) override;
    void flushReadbacks() override;
    void pumpReadbacks() override;
    void waitOldestReadback() override;

    void beginComposite(Composite which) override;
    void compositeTile(Composite which, int tx, int ty, const std::uint8_t* pixels,
                       float opacity, BlendMode mode, const std::uint8_t* clipBase) override;
    void endComposite(Composite which) override;

    void setActiveOpacity(float opacity) override;
    void setActiveClipped(bool clipped) override;
    void uploadClipBaseTile(int tx, int ty, const std::uint8_t* pixels) override;

    void setFinalMode(bool enabled) override;
    void finalTileBegin(int tx, int ty) override;
    void finalTileApply(const std::uint8_t* pixels, float opacity, BlendMode mode,
                        const std::uint8_t* clipBase) override;
    void finalTileEnd() override;

    bool supportsGroupedFinal() const override { return caps_.groupedFinalReady; }
    void setMaxGroupDepth(int depth) override;
    void setActiveBlendMode(BlendMode mode) override { activeBlendMode_ = mode; }
    bool finalTileBeginGrouped(int tx, int ty, bool clearBase) override;
    bool finalGroupPush() override;
    bool finalGroupPushPassThrough() override;
    void finalApplyActive() override;
    void finalGroupPop(float opacity, BlendMode mode, const std::uint8_t* clipBase,
                       const std::uint8_t* maskTile) override;
    void finalGroupPopPassThrough(float opacity, const std::uint8_t* maskTile) override;
    int finalGroupBufferBytes() const override;
    void releaseGroupBuffers() override;

    bool setActiveTarget(ActiveTarget target) override;
    bool uploadMaskedLayerTile(int tx, int ty, const std::uint8_t* pixels) override;

    void stampDirect(const Dab* dabs, int n, const DirectParams& params) override;

    void setReadbackRingSize(int slots) override;
    void setGpuSnapshotCapacity(int slots) override { gpuSlotsRequested_ = std::max(0, slots); }
    int gpuSnapshotCapacity() const override { return ready_ ? gpuSlots_ : 0; }
    void gpuSnapshotTile(int slot, int tx, int ty) override;
    void gpuSwapTile(int slot, int tx, int ty) override;
    ReadbackTicket requestGpuSnapshotReadback(int slot, int tx, int ty) override;
    bool readGpuSnapshotNow(int slot, int tx, int ty, std::uint8_t* out) override;

    void setPresentOptions(const PresentOptions& options) override;

    bool liftedBegin(int originX, int originY, int texW, int texH, int texel) override;
    void liftedUploadRect(int x, int y, int w, int h, const std::uint8_t* rgba) override;
    void liftedSetTransform(const float m[6]) override;
    void liftedEnd() override;

    void setSelectionActive(bool active) override;
    void setSelectionTile(int tx, int ty, const std::uint8_t* cov) override;

    void setSelectionVeil(float alpha) override;
    void setVeilTile(int tx, int ty, const std::uint8_t* cov) override;
    void setVeilTransform(const float m[6]) override;

    void present(const float view[9], const CanvasRect& dirty,
                 const Dab* screenOnlyDabs, int nScreenOnly) override;

private:
    enum class Encoding { None, Blit, Compute, Wet };

    struct InFlight {
        std::uint64_t serial = 0;
        id<MTLCommandBuffer> buffer = nil;
    };
    struct StagingChunk {
        id<MTLBuffer> buffer = nil;
        std::size_t used = 0;
        std::uint64_t serial = 0; // dernier tampon de commandes qui lit ce bloc
    };
    struct Staged {
        id<MTLBuffer> buffer = nil;
        std::size_t offset = 0;
        std::uint8_t* ptr = nullptr;
    };
    struct TileRect {
        CanvasRect rect;   // tuile découpée à la toile
        int w = 0, h = 0;
        int localX = 0, localY = 0;
    };
    enum class ReadState { Deferred, InRing, InCpu };
    struct Readback {
        ReadbackTicket ticket = 0;
        ReadState state = ReadState::Deferred;
        std::uint64_t serial = 0;
        int ringSlot = -1;
        int cpuSlot = -1;
        int tileX = 0, tileY = 0;
        int atlasSlot = -1; // >= 0 : emplacement de l'atlas d'historique, pas le calque actif
    };

    // --- File de commandes ---
    id<MTLCommandBuffer> commandBuffer();
    void endEncoding();
    id<MTLBlitCommandEncoder> blitEncoder();
    id<MTLComputeCommandEncoder> computeEncoder();
    id<MTLRenderCommandEncoder> wetEncoder(bool jitter);
    void commit();
    void popInFlight();
    void reapCompleted();
    bool isDone(std::uint64_t serial);
    void waitSerial(std::uint64_t serial);
    void waitIdle();

    // --- Ressources ---
    id<MTLTexture> makeTexture(MTLPixelFormat format, int w, int h, MTLTextureUsage usage);
    bool createPipelines();
    bool createTextures();
    void createGpuAtlas();
    Staged stage(std::size_t bytes);
    void clearTexture(id<MTLTexture> tex);
    void clearRegion(id<MTLTexture> tex, const CanvasRect& r, std::size_t bytesPerPixel);
    void uploadRegion(const Staged& src, std::size_t extraOffset, std::size_t bytesPerPixel,
                      id<MTLTexture> tex, int x, int y, int w, int h);
    void copyRegion(id<MTLTexture> src, int sx, int sy, id<MTLTexture> dst, int dx, int dy, int w, int h);
    void dispatch(id<MTLComputeCommandEncoder> enc, id<MTLComputePipelineState> pipeline, int w, int h);

    CanvasRect clipToCanvas(const CanvasRect& r) const noexcept;
    TileRect tileRect(int tx, int ty) const noexcept;
    bool selectionOn() const noexcept { return selActive_ && sel_ != nil; }
    EsqStroke strokeUniforms() const noexcept;
    EsqLive liveUniforms() const noexcept;
    void uploadMaskTile(id<MTLTexture> tex, int tx, int ty, const std::uint8_t* cov);
    bool ensureWetColour();
    bool ensureCloneTexture();
    id<MTLTexture> bitmapTipTexture(std::int32_t tipId);
    void expandTileableDabs(const Dab* dabs, int n, std::uint32_t baseIndex,
                            std::vector<Dab>& outDabs, std::vector<std::uint32_t>& outIndices) const;
    // Fusionne une tuile source sur la destination lue dans `readTex` et écrit dans `writeTex`. readTex == nil :
    // la zone de writeTex est d'abord copiée dans workDst_.
    void blendTile(const TileRect& t, const std::uint8_t* pixels, const std::uint8_t* clipBase, float opacity,
                   BlendMode mode, id<MTLTexture> readTex, id<MTLTexture> writeTex, int writeX, int writeY);
    // Même fusion avec une source déjà sur le GPU (srcTex, tuile en (0, 0)), écrêtage dans workClip_ si hasClip,
    // masque de groupe maskTex (R8, nil = aucun) appliqué en premier.
    void blendCore(const TileRect& t, id<MTLTexture> srcTex, bool hasClip, id<MTLTexture> maskTex, float opacity,
                   BlendMode mode, id<MTLTexture> readTex, id<MTLTexture> writeTex, int writeX, int writeY);
    // Fusionne dans la cible courante du mode final (niveau 0 en ping-pong, niveaux de groupe sur place).
    void blendIntoTarget(const TileRect& t, id<MTLTexture> srcTex, bool hasClip, id<MTLTexture> maskTex, float opacity,
                         BlendMode mode);
    void dispatchFinalBegin(int stage, id<MTLTexture> out, const TileRect& t);
    // Mode final de groupe.
    int topIsolated() const noexcept;                 // profondeur du tampon isolé le plus proche (0 = niveau 0)
    id<MTLTexture> targetTexture(int isolatedDepth) const noexcept;
    id<MTLTexture> ensureGroupLevel(int depth);
    bool ensureGroupWork();
    bool uploadGroupMask(const std::uint8_t* maskTile);
    void freeGroupLevels(int fromDepth);

    // --- Relectures ---
    int findFreeRingSlot() const noexcept;
    int acquireRingSlot();
    int takeCpuSlot();
    bool hasDeferred() const noexcept;
    void issueReadback(Readback& entry, int slot);
    void copyRingToTile(const Readback& entry, std::uint8_t* out) const noexcept;
    void completeToCpu(Readback& entry);
    void pumpDeferred();
    void issueDeferredThrough(std::size_t last);
    void flushDeferredOverlapping(const CanvasRect& r);
    void flushDeferredForSlot(int slot);
    void commitPendingReadbacks();
    ReadbackTicket addReadback(int tx, int ty, int atlasSlot);
    void atlasOrigin(int slot, int& x, int& y) const noexcept;

    id<MTLDevice> device_ = nil;
    id<MTLCommandQueue> queue_ = nil;
    MTLRenderPassDescriptor* passDesc_ = nil;
    CAMetalLayer* layer_ = nil;

    id<MTLCommandBuffer> cmd_ = nil;
    Encoding encoding_ = Encoding::None;
    id<MTLBlitCommandEncoder> blit_ = nil;
    id<MTLComputeCommandEncoder> compute_ = nil;
    id<MTLRenderCommandEncoder> wetPass_ = nil;
    std::array<InFlight, kMaxInFlight> inFlight_{};
    std::size_t inFlightHead_ = 0;
    std::size_t inFlightCount_ = 0;
    std::uint64_t serial_ = 1;          // numéro du tampon de commandes en construction
    std::uint64_t completedSerial_ = 0;

    std::array<StagingChunk, kStagingChunks> staging_{};
    int stagingCurrent_ = 0;
    id<MTLBuffer> zero_ = nil;          // une tuile de zéros, pour effacer des rectangles

    id<MTLComputePipelineState> commitWetPso_ = nil;
    id<MTLComputePipelineState> commitPigmentPso_ = nil;
    id<MTLComputePipelineState> compositePso_ = nil;
    id<MTLComputePipelineState> finalBeginPso_ = nil;
    id<MTLComputePipelineState> stampDirectPso_ = nil;
    id<MTLComputePipelineState> stampClonePso_ = nil;
    id<MTLRenderPipelineState> stampWetPso_ = nil;
    id<MTLRenderPipelineState> stampWetJitterPso_ = nil;
    id<MTLRenderPipelineState> fillPso_ = nil;
    id<MTLRenderPipelineState> presentCanvasPso_ = nil;
    id<MTLRenderPipelineState> presentDabsPso_ = nil;
    id<MTLRenderPipelineState> blitDrawablePso_ = nil;
    id<MTLSamplerState> nearestSampler_ = nil;
    id<MTLSamplerState> linearSampler_ = nil;

    int canvasW_ = 0;
    int canvasH_ = 0;
    bool ready_ = false;
    MetalCapabilities caps_{};
    PresentOptions options_{};
    StrokeStyle style_{};

    float activeOpacity_ = 1.0f;
    bool activeClipped_ = false;
    bool finalMode_ = false;
    int finalTx_ = 0;
    int finalTy_ = 0;
    int finalCurrent_ = 0;
    bool hasPrevDirectDab_ = false;
    Dab prevDirectDab_{};

    // Toile entière
    id<MTLTexture> below_ = nil;
    id<MTLTexture> active_ = nil;
    id<MTLTexture> above_ = nil;
    id<MTLTexture> wet_ = nil;          // R16Float
    id<MTLTexture> clipBase_ = nil;     // R8, à la demande
    id<MTLTexture> sel_ = nil;          // R8, à la demande
    id<MTLTexture> veil_ = nil;         // R8, tant que le voile est actif
    // Tuiles de travail
    id<MTLTexture> workSrc_ = nil;
    id<MTLTexture> workDst_ = nil;
    id<MTLTexture> workClip_ = nil;
    std::array<id<MTLTexture>, 2> final_{};
    // Mode final de groupe : un tampon 256×256 par niveau (B isolé ou S Transmettre), alloué à la première utilisation et
    // borné par maxGroupDepth_ (≤ 16 × 256 Kio) ; source du calque actif et masque de tuile alloués à la première tuile.
    std::array<id<MTLTexture>, 16> groupLevels_{};
    std::array<bool, 16> groupPass_{};
    int maxGroupDepth_ = 4;
    int groupDepth_ = 0;
    bool groupedActive_ = false;
    id<MTLTexture> activeSrc_ = nil;
    id<MTLTexture> groupMask_ = nil;      // R8 256×256
    BlendMode activeBlendMode_ = BlendMode::Normal;
    id<MTLComputePipelineState> groupPassPso_ = nil;
    // Cible d'édition Masque : calque sous le masque, toile entière, tant que la cible Masque est active.
    ActiveTarget activeTarget_ = ActiveTarget::Pixels;
    id<MTLTexture> maskedLayer_ = nil;
    id<MTLTexture> swap_ = nil;
    id<MTLTexture> commitScratch_ = nil; // à la demande
    id<MTLTexture> paper_ = nil;
    id<MTLTexture> dummy_ = nil;        // 1×1, pour les emplacements de texture inutilisés
    // Atlas d'historique (évolution 17, phase 4)
    int gpuSlotsRequested_ = 0;
    int gpuSlots_ = 0;
    int atlasCols_ = 0;
    id<MTLTexture> atlas_ = nil;

    // Voile et aperçu de transformation
    float veilAlpha_ = 0.0f;
    bool veilXform_ = false;
    float veilInv_[6] = {1, 0, 0, 1, 0, 0};
    id<MTLTexture> lift_ = nil;
    bool liftDrawn_ = false;
    int liftW_ = 0;
    int liftH_ = 0;
    int liftOriginX_ = 0;
    int liftOriginY_ = 0;
    int liftTexel_ = 1;
    float liftInv_[6] = {1, 0, 0, 1, 0, 0};

    bool selActive_ = false;

    // Dynamique étendue, pointes bitmap, clonage, raccord sans couture
    struct BitmapTip {
        int w = 0;
        int h = 0;
        std::vector<std::uint8_t> alpha;
        id<MTLTexture> tex = nil;
    };
    std::unordered_map<std::int32_t, BitmapTip> bitmapTips_;
    std::int32_t bitmapTipId_ = -1;
    float contourNoise_ = 0.0f;
    std::int32_t dualTipShape_ = -1;
    float dualTipScale_ = 1.0f;
    float dualTipStrength_ = 0.0f;
    float dualGrain_ = 0.0f;
    float dualGrainScale_ = 1.0f;
    std::uint64_t strokeSeed_ = 0;
    std::uint32_t strokeDabCounter_ = 0;
    bool colourJitter_ = false;
    float jitterAmp_[3] = {0.0f, 0.0f, 0.0f};
    id<MTLTexture> wetCol_ = nil;
    bool wetPassHasJitter_ = false;

    bool cloneActive_ = false;
    bool cloneActiveBrush_ = true;
    bool cloneAligned_ = false;
    bool cloneOffsetSet_ = false;
    bool cloneSourceTilesPopulated_ = false;
    bool cloneSnapshotValid_ = false;
    float cloneSrcX_ = 0.0f;
    float cloneSrcY_ = 0.0f;
    float cloneOffsetX_ = 0.0f;
    float cloneOffsetY_ = 0.0f;
    id<MTLTexture> cloneTex_ = nil;

    int tileableMode_ = 0;
    std::vector<Dab> wrappedDabsScratch_;
    std::vector<std::uint32_t> wrappedIndicesScratch_;

    // Surface composée : CAMetalLayer ne conserve pas l'image précédente, present(dirty) a besoin de la nôtre.
    id<MTLTexture> surface_ = nil;
    bool surfaceValid_ = false;
    int requestedSurfaceW_ = 0;
    int requestedSurfaceH_ = 0;

    // Relectures : anneau de tampons partagés, entrées dans l'ordre des tickets.
    int ringSize_ = kRingSizeDefault;
    std::vector<id<MTLBuffer>> ring_;
    std::vector<bool> ringInUse_;
    std::vector<Readback> readbacks_;
    std::vector<std::vector<std::uint8_t>> cpuTiles_;
    std::vector<bool> cpuInUse_;
    ReadbackTicket nextTicket_ = 1;
};

// ------------------------------------------------------------------------------------------------
// File de commandes
// ------------------------------------------------------------------------------------------------

id<MTLCommandBuffer> MetalRenderBackendImpl::commandBuffer() {
    if (cmd_ == nil) {
        cmd_ = [queue_ commandBuffer];
    }
    return cmd_;
}

void MetalRenderBackendImpl::endEncoding() {
    switch (encoding_) {
    case Encoding::None:
        break;
    case Encoding::Blit:
        [blit_ endEncoding];
        blit_ = nil;
        break;
    case Encoding::Compute:
        [compute_ endEncoding];
        compute_ = nil;
        break;
    case Encoding::Wet:
        [wetPass_ endEncoding];
        wetPass_ = nil;
        break;
    }
    encoding_ = Encoding::None;
}

id<MTLBlitCommandEncoder> MetalRenderBackendImpl::blitEncoder() {
    if (encoding_ != Encoding::Blit) {
        endEncoding();
        blit_ = [commandBuffer() blitCommandEncoder];
        encoding_ = Encoding::Blit;
    }
    return blit_;
}

id<MTLComputeCommandEncoder> MetalRenderBackendImpl::computeEncoder() {
    if (encoding_ != Encoding::Compute) {
        endEncoding();
        compute_ = [commandBuffer() computeCommandEncoder];
        encoding_ = Encoding::Compute;
    }
    return compute_;
}

// Passe de tamponnage gardée ouverte entre deux stampWet : sur un GPU à tuiles, chaque passe recharge la toile.
id<MTLRenderCommandEncoder> MetalRenderBackendImpl::wetEncoder(bool jitter) {
    if (encoding_ == Encoding::Wet && wetPassHasJitter_ != jitter) {
        endEncoding();
    }
    if (encoding_ != Encoding::Wet) {
        endEncoding();
        passDesc_.colorAttachments[0].texture = wet_;
        passDesc_.colorAttachments[0].loadAction = MTLLoadActionLoad;
        passDesc_.colorAttachments[0].storeAction = MTLStoreActionStore;
        if (jitter && wetCol_ != nil) {
            passDesc_.colorAttachments[1].texture = wetCol_;
            passDesc_.colorAttachments[1].loadAction = MTLLoadActionLoad;
            passDesc_.colorAttachments[1].storeAction = MTLStoreActionStore;
        }
        wetPass_ = [commandBuffer() renderCommandEncoderWithDescriptor:passDesc_];
        passDesc_.colorAttachments[0].texture = nil;
        passDesc_.colorAttachments[1].texture = nil;
        wetPassHasJitter_ = jitter;
        encoding_ = Encoding::Wet;
    }
    return wetPass_;
}

void MetalRenderBackendImpl::popInFlight() {
    InFlight& f = inFlight_[inFlightHead_];
#ifndef NDEBUG
    if (f.buffer.status == MTLCommandBufferStatusError) {
        std::fprintf(stderr, "[Esquisse Metal] Commandes en échec : %s\n",
                     f.buffer.error.localizedDescription.UTF8String);
    }
#endif
    completedSerial_ = f.serial;
    f.buffer = nil;
    inFlightHead_ = (inFlightHead_ + 1) % kMaxInFlight;
    --inFlightCount_;
}

void MetalRenderBackendImpl::commit() {
    if (cmd_ == nil) {
        return;
    }
    endEncoding();
    if (inFlightCount_ == kMaxInFlight) {
        [inFlight_[inFlightHead_].buffer waitUntilCompleted];
        popInFlight();
    }
    [cmd_ commit];
    InFlight& f = inFlight_[(inFlightHead_ + inFlightCount_) % kMaxInFlight];
    f.serial = serial_;
    f.buffer = cmd_;
    ++inFlightCount_;
    ++serial_;
    cmd_ = nil;
}

void MetalRenderBackendImpl::reapCompleted() {
    while (inFlightCount_ > 0 && inFlight_[inFlightHead_].buffer.status >= MTLCommandBufferStatusCompleted) {
        popInFlight();
    }
}

bool MetalRenderBackendImpl::isDone(std::uint64_t serial) {
    reapCompleted();
    return serial <= completedSerial_;
}

void MetalRenderBackendImpl::waitSerial(std::uint64_t serial) {
    if (serial >= serial_) {
        commit();
    }
    while (inFlightCount_ > 0 && inFlight_[inFlightHead_].serial <= serial) {
        [inFlight_[inFlightHead_].buffer waitUntilCompleted];
        popInFlight();
    }
}

void MetalRenderBackendImpl::waitIdle() {
    commit();
    waitSerial(serial_ - 1);
}

// ------------------------------------------------------------------------------------------------
// Ressources
// ------------------------------------------------------------------------------------------------

id<MTLTexture> MetalRenderBackendImpl::makeTexture(MTLPixelFormat format, int w, int h, MTLTextureUsage usage) {
    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                                 width:static_cast<NSUInteger>(w)
                                                                                height:static_cast<NSUInteger>(h)
                                                                             mipmapped:NO];
    d.usage = usage;
    d.storageMode = MTLStorageModePrivate;
    return [device_ newTextureWithDescriptor:d];
}

// Un seul appel par opération : deux réservations pourraient être séparées par une soumission, et la première ne
// serait plus protégée. Le bloc suivant (tourniquet) est toujours le plus ancien.
MetalRenderBackendImpl::Staged MetalRenderBackendImpl::stage(std::size_t bytes) {
    Staged out;
    const std::size_t aligned = (bytes + kStagingAlign - 1) & ~(kStagingAlign - 1);
    if (aligned > kStagingChunkBytes) {
        out.buffer = [device_ newBufferWithLength:aligned options:MTLResourceStorageModeShared];
        out.ptr = static_cast<std::uint8_t*>(out.buffer.contents);
        return out;
    }
    StagingChunk* chunk = &staging_[static_cast<std::size_t>(stagingCurrent_)];
    if (chunk->buffer != nil && chunk->used + aligned > kStagingChunkBytes) {
        if (isDone(chunk->serial)) {
            chunk->used = 0;
        } else {
            stagingCurrent_ = (stagingCurrent_ + 1) % kStagingChunks;
            chunk = &staging_[static_cast<std::size_t>(stagingCurrent_)];
            if (chunk->buffer != nil) {
                if (!isDone(chunk->serial)) {
                    waitSerial(chunk->serial);
                }
                chunk->used = 0;
            }
        }
    }
    if (chunk->buffer == nil) {
        chunk->buffer = [device_ newBufferWithLength:kStagingChunkBytes options:MTLResourceStorageModeShared];
        chunk->used = 0;
    }
    if (chunk->buffer == nil && stagingCurrent_ != 0) {
        // Plus de mémoire : on se rabat sur le premier bloc, alloué à init() et jamais libéré avant release().
        waitIdle();
        stagingCurrent_ = 0;
        chunk = staging_.data();
        chunk->used = 0;
    }
    if (chunk->buffer == nil) {
        return out;
    }
    out.buffer = chunk->buffer;
    out.offset = chunk->used;
    out.ptr = static_cast<std::uint8_t*>(chunk->buffer.contents) + chunk->used;
    chunk->used += aligned;
    chunk->serial = serial_;
    return out;
}

void MetalRenderBackendImpl::clearTexture(id<MTLTexture> tex) {
    endEncoding();
    passDesc_.colorAttachments[0].texture = tex;
    passDesc_.colorAttachments[0].loadAction = MTLLoadActionClear;
    passDesc_.colorAttachments[0].storeAction = MTLStoreActionStore;
    passDesc_.colorAttachments[0].clearColor = MTLClearColorMake(0.0, 0.0, 0.0, 0.0);
    [[commandBuffer() renderCommandEncoderWithDescriptor:passDesc_] endEncoding];
    passDesc_.colorAttachments[0].texture = nil;
}

void MetalRenderBackendImpl::clearRegion(id<MTLTexture> tex, const CanvasRect& r, std::size_t bytesPerPixel) {
    id<MTLBlitCommandEncoder> blit = blitEncoder();
    const int maxStepY = std::max(1, static_cast<int>(kTileBytes / (static_cast<std::size_t>(kTileSize) * bytesPerPixel)));
    const int stepY = std::min(kTileSize, maxStepY);
    for (int y = r.y0; y < r.y1; y += stepY) {
        const NSUInteger h = static_cast<NSUInteger>(std::min(stepY, r.y1 - y));
        for (int x = r.x0; x < r.x1; x += kTileSize) {
            const NSUInteger w = static_cast<NSUInteger>(std::min(kTileSize, r.x1 - x));
            [blit copyFromBuffer:zero_
                    sourceOffset:0
               sourceBytesPerRow:w * bytesPerPixel
             sourceBytesPerImage:w * h * bytesPerPixel
                      sourceSize:MTLSizeMake(w, h, 1)
                       toTexture:tex
                destinationSlice:0
                destinationLevel:0
               destinationOrigin:MTLOriginMake(static_cast<NSUInteger>(x), static_cast<NSUInteger>(y), 0)];
        }
    }
}

void MetalRenderBackendImpl::uploadRegion(const Staged& src, std::size_t extraOffset, std::size_t bytesPerPixel,
                                          id<MTLTexture> tex, int x, int y, int w, int h) {
    const NSUInteger rowBytes = static_cast<NSUInteger>(w) * bytesPerPixel;
    [blitEncoder() copyFromBuffer:src.buffer
                     sourceOffset:src.offset + extraOffset
                sourceBytesPerRow:rowBytes
              sourceBytesPerImage:rowBytes * static_cast<NSUInteger>(h)
                       sourceSize:MTLSizeMake(static_cast<NSUInteger>(w), static_cast<NSUInteger>(h), 1)
                        toTexture:tex
                 destinationSlice:0
                 destinationLevel:0
                destinationOrigin:MTLOriginMake(static_cast<NSUInteger>(x), static_cast<NSUInteger>(y), 0)];
}

void MetalRenderBackendImpl::copyRegion(id<MTLTexture> src, int sx, int sy, id<MTLTexture> dst, int dx, int dy,
                                        int w, int h) {
    [blitEncoder() copyFromTexture:src
                       sourceSlice:0
                       sourceLevel:0
                      sourceOrigin:MTLOriginMake(static_cast<NSUInteger>(sx), static_cast<NSUInteger>(sy), 0)
                        sourceSize:MTLSizeMake(static_cast<NSUInteger>(w), static_cast<NSUInteger>(h), 1)
                         toTexture:dst
                  destinationSlice:0
                  destinationLevel:0
                 destinationOrigin:MTLOriginMake(static_cast<NSUInteger>(dx), static_cast<NSUInteger>(dy), 0)];
}

// Groupes entiers (le noyau ignore le débord) : pas besoin des groupes non uniformes.
void MetalRenderBackendImpl::dispatch(id<MTLComputeCommandEncoder> enc, id<MTLComputePipelineState> pipeline,
                                      int w, int h) {
    [enc setComputePipelineState:pipeline];
    const NSUInteger gw = (static_cast<NSUInteger>(w) + kThreadsPerGroup - 1) / kThreadsPerGroup;
    const NSUInteger gh = (static_cast<NSUInteger>(h) + kThreadsPerGroup - 1) / kThreadsPerGroup;
    [enc dispatchThreadgroups:MTLSizeMake(gw, gh, 1)
        threadsPerThreadgroup:MTLSizeMake(kThreadsPerGroup, kThreadsPerGroup, 1)];
}

bool MetalRenderBackendImpl::createPipelines() {
    NSError* error = nil;
#ifdef ESQ_EMBEDDED_METALLIB
    dispatch_data_t data = dispatch_data_create(esq_shaders_metallib, esq_shaders_metallib_len, nullptr,
                                                DISPATCH_DATA_DESTRUCTOR_DEFAULT);
    id<MTLLibrary> library = [device_ newLibraryWithData:data error:&error];
#else
    id<MTLLibrary> library = [device_ newDefaultLibrary];
#endif
    if (library == nil) {
        std::fprintf(stderr, "[Esquisse Metal] Bibliothèque de shaders introuvable : %s\n",
                     error.localizedDescription.UTF8String);
        return false;
    }

    auto compute = [&](NSString* name) -> id<MTLComputePipelineState> {
        id<MTLFunction> fn = [library newFunctionWithName:name];
        if (fn == nil) {
            return nil;
        }
        NSError* failure = nil;
        id<MTLComputePipelineState> pso = [device_ newComputePipelineStateWithFunction:fn error:&failure];
        if (pso == nil) {
            error = failure;
        }
        return pso;
    };
    auto render = [&](NSString* vs, NSString* fs, MTLPixelFormat format, BOOL blend,
                      MTLBlendFactor src, MTLBlendFactor dst) -> id<MTLRenderPipelineState> {
        MTLRenderPipelineDescriptor* d = [[MTLRenderPipelineDescriptor alloc] init];
        d.vertexFunction = [library newFunctionWithName:vs];
        d.fragmentFunction = [library newFunctionWithName:fs];
        if (d.vertexFunction == nil || d.fragmentFunction == nil) {
            return nil;
        }
        MTLRenderPipelineColorAttachmentDescriptor* c = d.colorAttachments[0];
        c.pixelFormat = format;
        c.blendingEnabled = blend;
        c.rgbBlendOperation = MTLBlendOperationAdd;
        c.alphaBlendOperation = MTLBlendOperationAdd;
        c.sourceRGBBlendFactor = src;
        c.sourceAlphaBlendFactor = src;
        c.destinationRGBBlendFactor = dst;
        c.destinationAlphaBlendFactor = dst;
        NSError* failure = nil;
        id<MTLRenderPipelineState> pso = [device_ newRenderPipelineStateWithDescriptor:d error:&failure];
        if (pso == nil) {
            error = failure;
        }
        return pso;
    };

    commitWetPso_ = compute(@"esq_commit_wet");
    commitPigmentPso_ = compute(@"esq_commit_pigment");
    compositePso_ = compute(@"esq_composite");
    finalBeginPso_ = compute(@"esq_final_begin");
    stampDirectPso_ = compute(@"esq_stamp_direct");
    stampClonePso_ = compute(@"esq_stamp_clone");
    groupPassPso_ = compute(@"esq_group_passthrough");   // facultatif : sans elle, repli sans isolation de groupe
    caps_.groupedFinalReady = (groupPassPso_ != nil);
    stampWetPso_ = render(@"esq_stamp_wet_vs", @"esq_stamp_wet_fs", MTLPixelFormatR16Float, YES,
                          MTLBlendFactorOne, MTLBlendFactorOneMinusSourceColor);
    {
        MTLRenderPipelineDescriptor* d = [[MTLRenderPipelineDescriptor alloc] init];
        d.vertexFunction = [library newFunctionWithName:@"esq_stamp_wet_vs"];
        d.fragmentFunction = [library newFunctionWithName:@"esq_stamp_wet_jitter_fs"];
        if (d.vertexFunction != nil && d.fragmentFunction != nil) {
            MTLRenderPipelineColorAttachmentDescriptor* c0 = d.colorAttachments[0];
            c0.pixelFormat = MTLPixelFormatR16Float;
            c0.blendingEnabled = YES;
            c0.rgbBlendOperation = MTLBlendOperationAdd;
            c0.alphaBlendOperation = MTLBlendOperationAdd;
            c0.sourceRGBBlendFactor = MTLBlendFactorOne;
            c0.sourceAlphaBlendFactor = MTLBlendFactorOne;
            c0.destinationRGBBlendFactor = MTLBlendFactorOneMinusSourceColor;
            c0.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceColor;

            MTLRenderPipelineColorAttachmentDescriptor* c1 = d.colorAttachments[1];
            c1.pixelFormat = MTLPixelFormatRGBA16Float;
            c1.blendingEnabled = YES;
            c1.rgbBlendOperation = MTLBlendOperationAdd;
            c1.alphaBlendOperation = MTLBlendOperationAdd;
            c1.sourceRGBBlendFactor = MTLBlendFactorOneMinusDestinationAlpha;
            c1.destinationRGBBlendFactor = MTLBlendFactorOne;
            c1.sourceAlphaBlendFactor = MTLBlendFactorOne;
            c1.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;

            NSError* failure = nil;
            stampWetJitterPso_ = [device_ newRenderPipelineStateWithDescriptor:d error:&failure];
            if (stampWetJitterPso_ == nil) {
                error = failure;
            }
        }
    }
    fillPso_ = render(@"esq_fullscreen_vs", @"esq_fill_fs", MTLPixelFormatRGBA8Unorm, NO,
                      MTLBlendFactorOne, MTLBlendFactorZero);
    presentCanvasPso_ = render(@"esq_present_canvas_vs", @"esq_present_canvas_fs", MTLPixelFormatRGBA8Unorm, NO,
                               MTLBlendFactorOne, MTLBlendFactorZero);
    presentDabsPso_ = render(@"esq_present_dabs_vs", @"esq_present_dabs_fs", MTLPixelFormatRGBA8Unorm, YES,
                             MTLBlendFactorOne, MTLBlendFactorOneMinusSourceAlpha);
    blitDrawablePso_ = render(@"esq_fullscreen_vs", @"esq_blit_fs", MTLPixelFormatBGRA8Unorm, NO,
                              MTLBlendFactorOne, MTLBlendFactorZero);

    MTLSamplerDescriptor* sd = [[MTLSamplerDescriptor alloc] init];
    sd.sAddressMode = MTLSamplerAddressModeClampToEdge;
    sd.tAddressMode = MTLSamplerAddressModeClampToEdge;
    sd.minFilter = MTLSamplerMinMagFilterNearest;
    sd.magFilter = MTLSamplerMinMagFilterNearest;
    nearestSampler_ = [device_ newSamplerStateWithDescriptor:sd];
    sd.minFilter = MTLSamplerMinMagFilterLinear;
    sd.magFilter = MTLSamplerMinMagFilterLinear;
    linearSampler_ = [device_ newSamplerStateWithDescriptor:sd];

    const bool ok = commitWetPso_ != nil && commitPigmentPso_ != nil && compositePso_ != nil &&
                    finalBeginPso_ != nil && stampDirectPso_ != nil && stampClonePso_ != nil &&
                    stampWetPso_ != nil && stampWetJitterPso_ != nil && fillPso_ != nil &&
                    presentCanvasPso_ != nil && presentDabsPso_ != nil && blitDrawablePso_ != nil &&
                    nearestSampler_ != nil && linearSampler_ != nil;
    if (!ok) {
        std::fprintf(stderr, "[Esquisse Metal] Création des pipelines en échec : %s\n",
                     error.localizedDescription.UTF8String);
    }
    return ok;
}

bool MetalRenderBackendImpl::createTextures() {
    const MTLTextureUsage canvasUsage =
        MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget;
    const MTLTextureUsage workUsage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;

    below_ = makeTexture(MTLPixelFormatRGBA8Unorm, canvasW_, canvasH_, canvasUsage);
    active_ = makeTexture(MTLPixelFormatRGBA8Unorm, canvasW_, canvasH_, canvasUsage);
    above_ = makeTexture(MTLPixelFormatRGBA8Unorm, canvasW_, canvasH_, canvasUsage);
    wet_ = makeTexture(MTLPixelFormatR16Float, canvasW_, canvasH_,
                       MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
    workSrc_ = makeTexture(MTLPixelFormatRGBA8Unorm, kTileSize, kTileSize, MTLTextureUsageShaderRead);
    workDst_ = makeTexture(MTLPixelFormatRGBA8Unorm, kTileSize, kTileSize, MTLTextureUsageShaderRead);
    workClip_ = makeTexture(MTLPixelFormatR8Unorm, kTileSize, kTileSize, MTLTextureUsageShaderRead);
    final_[0] = makeTexture(MTLPixelFormatRGBA8Unorm, kTileSize, kTileSize, workUsage);
    final_[1] = makeTexture(MTLPixelFormatRGBA8Unorm, kTileSize, kTileSize, workUsage);
    swap_ = makeTexture(MTLPixelFormatRGBA8Unorm, kTileSize, kTileSize, MTLTextureUsageShaderRead);
    paper_ = makeTexture(MTLPixelFormatR8Unorm, kTileSize, kTileSize, MTLTextureUsageShaderRead);
    dummy_ = makeTexture(MTLPixelFormatR8Unorm, 1, 1, MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
    zero_ = [device_ newBufferWithLength:kTileBytes options:MTLResourceStorageModeShared];

    if (below_ == nil || active_ == nil || above_ == nil || wet_ == nil || workSrc_ == nil || workDst_ == nil ||
        workClip_ == nil || final_[0] == nil || final_[1] == nil || swap_ == nil || paper_ == nil ||
        dummy_ == nil || zero_ == nil) {
        return false;
    }
    std::memset(zero_.contents, 0, kTileBytes);

    clearTexture(below_);
    clearTexture(active_);
    clearTexture(above_);
    clearTexture(wet_);
    clearTexture(dummy_);

    const std::vector<std::uint8_t> grain = pixel_math::buildPaperGrainTexture();
    const Staged s = stage(grain.size());
    if (s.ptr == nullptr) {
        return false;
    }
    std::memcpy(s.ptr, grain.data(), grain.size());
    uploadRegion(s, 0, 1, paper_, 0, 0, kTileSize, kTileSize);
    return true;
}

void MetalRenderBackendImpl::createGpuAtlas() {
    gpuSlots_ = 0;
    atlasCols_ = 0;
    if (gpuSlotsRequested_ <= 0) {
        return;
    }
    const int maxCols = std::max(1, caps_.maxTextureSize / kTileSize);
    const int slots = std::min(gpuSlotsRequested_, maxCols * maxCols);
    int cols = 1;
    while (cols * cols < slots) {
        ++cols;
    }
    const int rows = (slots + cols - 1) / cols;
    atlas_ = makeTexture(MTLPixelFormatRGBA8Unorm, cols * kTileSize, rows * kTileSize, MTLTextureUsageShaderRead);
    if (atlas_ == nil) {
        return; // pas assez de mémoire : l'historique reste sur le CPU, sans échec de l'init
    }
    gpuSlots_ = slots;
    atlasCols_ = cols;
}

bool MetalRenderBackendImpl::init(int canvasW, int canvasH) {
    if (ready_) {
        release();
    }
    if (canvasW <= 0 || canvasH <= 0 || !valid()) {
        return false;
    }
    @autoreleasepool {
        caps_.maxTextureSize = [device_ supportsFamily:MTLGPUFamilyApple3] ? 16384 : 8192;
        if (canvasW > caps_.maxTextureSize || canvasH > caps_.maxTextureSize) {
            return false;
        }
        canvasW_ = canvasW;
        canvasH_ = canvasH;
        if (!createPipelines() || !createTextures()) {
            release();
            return false;
        }
        createGpuAtlas();
        ring_.assign(static_cast<std::size_t>(ringSize_), nil);
        ringInUse_.assign(static_cast<std::size_t>(ringSize_), false);
        for (auto& buffer : ring_) {
            buffer = [device_ newBufferWithLength:kTileBytes options:MTLResourceStorageModeShared];
            if (buffer == nil) {
                release();
                return false;
            }
        }
        readbacks_.reserve(1024);
    }

    style_ = StrokeStyle{};
    activeOpacity_ = 1.0f;
    activeClipped_ = false;
    finalMode_ = false;
    finalTx_ = 0;
    finalTy_ = 0;
    finalCurrent_ = 0;
    hasPrevDirectDab_ = false;
    ready_ = true;
    return true;
}

void MetalRenderBackendImpl::release() {
    @autoreleasepool {
        waitIdle();
    }
    readbacks_.clear();
    ring_.clear();
    ringInUse_.clear();
    cpuTiles_.clear();
    cpuInUse_.clear();
    for (auto& chunk : staging_) {
        chunk = StagingChunk{};
    }
    stagingCurrent_ = 0;
    zero_ = nil;

    below_ = nil;
    active_ = nil;
    above_ = nil;
    wet_ = nil;
    wetCol_ = nil;
    wetPassHasJitter_ = false;
    cloneTex_ = nil;
    cloneSnapshotValid_ = false;
    cloneSourceTilesPopulated_ = false;
    cloneActive_ = false;
    cloneOffsetSet_ = false;
    cloneActiveBrush_ = true;
    tileableMode_ = 0;
    strokeDabCounter_ = 0;
    for (auto& kv : bitmapTips_) {
        kv.second.tex = nil;
    }
    clipBase_ = nil;
    sel_ = nil;
    veil_ = nil;
    workSrc_ = nil;
    workDst_ = nil;
    workClip_ = nil;
    final_[0] = nil;
    final_[1] = nil;
    freeGroupLevels(1);
    activeSrc_ = nil;
    groupMask_ = nil;
    maskedLayer_ = nil;
    activeTarget_ = ActiveTarget::Pixels;
    groupDepth_ = 0;
    groupedActive_ = false;
    activeBlendMode_ = BlendMode::Normal;
    groupPassPso_ = nil;
    swap_ = nil;
    commitScratch_ = nil;
    paper_ = nil;
    dummy_ = nil;
    atlas_ = nil;
    lift_ = nil;
    surface_ = nil;
    surfaceValid_ = false;
    gpuSlots_ = 0;
    atlasCols_ = 0;
    selActive_ = false;
    veilAlpha_ = 0.0f;
    veilXform_ = false;
    liftDrawn_ = false;

    commitWetPso_ = nil;
    commitPigmentPso_ = nil;
    compositePso_ = nil;
    finalBeginPso_ = nil;
    stampDirectPso_ = nil;
    stampClonePso_ = nil;
    stampWetPso_ = nil;
    stampWetJitterPso_ = nil;
    fillPso_ = nil;
    presentCanvasPso_ = nil;
    presentDabsPso_ = nil;
    blitDrawablePso_ = nil;
    nearestSampler_ = nil;
    linearSampler_ = nil;

    canvasW_ = 0;
    canvasH_ = 0;
    caps_ = MetalCapabilities{};
    style_ = StrokeStyle{};
    activeOpacity_ = 1.0f;
    activeClipped_ = false;
    finalMode_ = false;
    hasPrevDirectDab_ = false;
    ready_ = false;
}

void MetalRenderBackendImpl::releaseMemory() {
    @autoreleasepool {
        waitIdle();
    }
    for (std::size_t i = 1; i < staging_.size(); ++i) {
        staging_[i] = StagingChunk{};
    }
    staging_[0].used = 0; // gardé : repli de stage()
    stagingCurrent_ = 0;
    commitScratch_ = nil;
    if (!colourJitter_) {
        wetCol_ = nil;
    }
    if (!cloneActive_) {
        cloneTex_ = nil;
        cloneSnapshotValid_ = false;
        cloneSourceTilesPopulated_ = false;
    }
    releaseGroupBuffers();
    surface_ = nil;
    surfaceValid_ = false;
    for (std::size_t i = 0; i < ring_.size(); ++i) {
        if (!ringInUse_[i]) {
            ring_[i] = nil; // recréé par issueReadback
        }
    }
    for (std::size_t i = 0; i < cpuTiles_.size(); ++i) {
        if (!cpuInUse_[i]) {
            std::vector<std::uint8_t>().swap(cpuTiles_[i]);
        }
    }
}

void MetalRenderBackendImpl::setLayer(void* caMetalLayer) {
    layer_ = (__bridge CAMetalLayer*)caMetalLayer;
    surfaceValid_ = false;
    if (layer_ == nil) {
        return;
    }
    layer_.device = device_;
    layer_.pixelFormat = MTLPixelFormatBGRA8Unorm; // mélange en espace sRGB (D7) : pas de variante _sRGB
    layer_.framebufferOnly = YES;
    layer_.opaque = YES;
    layer_.maximumDrawableCount = 2;               // une image d'avance au plus
    CGColorSpaceRef srgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
    layer_.colorspace = srgb;
    CGColorSpaceRelease(srgb);
}

void MetalRenderBackendImpl::setSurfaceSize(int width, int height) {
    requestedSurfaceW_ = std::max(0, width);
    requestedSurfaceH_ = std::max(0, height);
}

bool MetalRenderBackendImpl::readSurface(std::uint8_t* rgbaOut) {
    if (!ready_ || surface_ == nil || rgbaOut == nullptr) {
        return false;
    }
    @autoreleasepool {
        const NSUInteger w = surface_.width;
        const NSUInteger h = surface_.height;
        id<MTLBuffer> out = [device_ newBufferWithLength:w * h * 4 options:MTLResourceStorageModeShared];
        if (out == nil) {
            return false;
        }
        [blitEncoder() copyFromTexture:surface_
                           sourceSlice:0
                           sourceLevel:0
                          sourceOrigin:MTLOriginMake(0, 0, 0)
                            sourceSize:MTLSizeMake(w, h, 1)
                              toBuffer:out
                     destinationOffset:0
                destinationBytesPerRow:w * 4
              destinationBytesPerImage:w * h * 4];
        waitIdle();
        std::memcpy(rgbaOut, out.contents, w * h * 4);
    }
    return true;
}

CanvasRect MetalRenderBackendImpl::clipToCanvas(const CanvasRect& r) const noexcept {
    return CanvasRect{std::max(0, r.x0), std::max(0, r.y0), std::min(canvasW_, r.x1), std::min(canvasH_, r.y1)};
}

MetalRenderBackendImpl::TileRect MetalRenderBackendImpl::tileRect(int tx, int ty) const noexcept {
    const int baseX = tx * kTileSize;
    const int baseY = ty * kTileSize;
    TileRect t;
    t.rect = clipToCanvas(CanvasRect{baseX, baseY, baseX + kTileSize, baseY + kTileSize});
    if (!t.rect.empty()) {
        t.w = t.rect.x1 - t.rect.x0;
        t.h = t.rect.y1 - t.rect.y0;
        t.localX = t.rect.x0 - baseX;
        t.localY = t.rect.y0 - baseY;
    }
    return t;
}

EsqStroke MetalRenderBackendImpl::strokeUniforms() const noexcept {
    float color[3]{};
    unpackColorRgb(style_.rgba, color);
    EsqStroke s{};
    s.color = simd_make_float4(color[0], color[1], color[2], 1.0f);
    s.opacity = std::clamp(style_.opacity, 0.0f, 1.0f);
    s.erase = style_.erase ? (style_.grainLift ? 2 : 1) : 0;
    s.alphaLock = style_.alphaLock ? 1 : 0;
    s.pigment = style_.spectral ? 2 : (style_.pigment ? 1 : 0);
    return s;
}

// Mêmes conditions que commitWet : rien ne doit changer au lever.
EsqLive MetalRenderBackendImpl::liveUniforms() const noexcept {
    const bool useClone = cloneActive_ && cloneActiveBrush_ &&
                          (cloneSnapshotValid_ || cloneSourceTilesPopulated_) && !style_.erase;
    EsqLive live{};
    live.cloneOffset = simd_make_float2(cloneOffsetX_, cloneOffsetY_);
    live.useClone = (useClone && cloneTex_ != nil) ? 1 : 0;
    live.useWetCol = (colourJitter_ && !style_.erase && !useClone && wetCol_ != nil) ? 1 : 0;
    live.tileableMode = tileableMode_;
    return live;
}

// ------------------------------------------------------------------------------------------------
// Calque actif et trait
// ------------------------------------------------------------------------------------------------

void MetalRenderBackendImpl::uploadActiveTile(int tx, int ty, const std::uint8_t* pixels) {
    if (!ready_) {
        return;
    }
    const TileRect t = tileRect(tx, ty);
    if (t.rect.empty()) {
        return;
    }
    @autoreleasepool {
        flushDeferredOverlapping(t.rect);
        if (pixels == nullptr) {
            clearRegion(active_, t.rect, kTileChannels);
            return;
        }
        const Staged s = stage(static_cast<std::size_t>(t.w) * static_cast<std::size_t>(t.h) * kTileChannels);
        if (s.ptr == nullptr) {
            return;
        }
        packTileRows(pixels, t.localX, t.localY, t.w, t.h, kTileChannels, s.ptr);
        uploadRegion(s, 0, kTileChannels, active_, t.rect.x0, t.rect.y0, t.w, t.h);
    }
}

bool MetalRenderBackendImpl::ensureWetColour() {
    if (wetCol_ != nil) {
        return true;
    }
    if (!ready_) {
        return false;
    }
    wetCol_ = makeTexture(MTLPixelFormatRGBA16Float, canvasW_, canvasH_,
                          MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
    if (wetCol_ == nil) {
        return false;
    }
    clearTexture(wetCol_);
    return true;
}

bool MetalRenderBackendImpl::ensureCloneTexture() {
    if (cloneTex_ != nil) {
        return true;
    }
    if (!ready_) {
        return false;
    }
    cloneTex_ = makeTexture(MTLPixelFormatRGBA8Unorm, canvasW_, canvasH_,
                            MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite | MTLTextureUsageRenderTarget);
    if (cloneTex_ == nil) {
        return false;
    }
    clearTexture(cloneTex_);
    return true;
}

id<MTLTexture> MetalRenderBackendImpl::bitmapTipTexture(std::int32_t tipId) {
    if (tipId < 0 || !ready_) {
        return nil;
    }
    auto it = bitmapTips_.find(tipId);
    if (it == bitmapTips_.end() || it->second.w <= 0 || it->second.h <= 0) {
        return nil;
    }
    BitmapTip& tip = it->second;
    if (tip.tex == nil) {
        tip.tex = makeTexture(MTLPixelFormatR8Unorm, tip.w, tip.h, MTLTextureUsageShaderRead);
        if (tip.tex == nil) {
            return nil;
        }
        const std::size_t bytes = static_cast<std::size_t>(tip.w) * static_cast<std::size_t>(tip.h);
        const Staged s = stage(bytes);
        if (s.ptr == nullptr) {
            tip.tex = nil;
            return nil;
        }
        std::memcpy(s.ptr, tip.alpha.data(), bytes);
        uploadRegion(s, 0, 1, tip.tex, 0, 0, tip.w, tip.h);
    }
    return tip.tex;
}

void MetalRenderBackendImpl::expandTileableDabs(const Dab* dabs, int n, std::uint32_t baseIndex,
                                                std::vector<Dab>& outDabs,
                                                std::vector<std::uint32_t>& outIndices) const {
    outDabs.clear();
    outIndices.clear();
    const bool wrapX = (tileableMode_ == 1 || tileableMode_ == 2);
    const bool wrapY = (tileableMode_ == 1 || tileableMode_ == 3);
    const float fw = static_cast<float>(canvasW_);
    const float fh = static_cast<float>(canvasH_);
    for (int i = 0; i < n; ++i) {
        const Dab& d = dabs[i];
        const std::uint32_t idx = baseIndex + static_cast<std::uint32_t>(i);
        if (d.radius <= 0.0f || d.flow <= 0.0f) {
            continue;
        }
        const float reach = dabBoundsRadius(d) + 0.5f;
        int kx0 = 0, kx1 = 0;
        int ky0 = 0, ky1 = 0;
        if (wrapX && fw > 0.0f) {
            kx0 = static_cast<int>(std::floor(-(d.x + reach) / fw));
            kx1 = static_cast<int>(std::floor((fw - d.x + reach) / fw));
            if (kx1 - kx0 > 8) {
                kx1 = kx0 + 8;
            }
        }
        if (wrapY && fh > 0.0f) {
            ky0 = static_cast<int>(std::floor(-(d.y + reach) / fh));
            ky1 = static_cast<int>(std::floor((fh - d.y + reach) / fh));
            if (ky1 - ky0 > 8) {
                ky1 = ky0 + 8;
            }
        }
        for (int ky = ky0; ky <= ky1; ++ky) {
            for (int kx = kx0; kx <= kx1; ++kx) {
                Dab copy = d;
                copy.x = d.x + static_cast<float>(kx) * fw;
                copy.y = d.y + static_cast<float>(ky) * fh;
                outDabs.push_back(copy);
                outIndices.push_back(idx);
            }
        }
    }
}

bool MetalRenderBackendImpl::registerBitmapTip(std::int32_t id, const std::uint8_t* alpha, int w, int h) {
    if (id < 0 || alpha == nullptr || w <= 0 || h <= 0 || w > 4096 || h > 4096) {
        return false;
    }
    // Même réduction que les rendus CPU et GLES (chaque côté borné à part), pour que la pointe ne change pas d'un
    // rendu à l'autre.
    pixel_math::BitmapTip reduced = pixel_math::makeBitmapTip(alpha, w, h);
    BitmapTip tip;
    tip.w = reduced.w;
    tip.h = reduced.h;
    tip.alpha = std::move(reduced.alpha);
    @autoreleasepool {
        bitmapTips_[id] = std::move(tip);
    }
    return true;
}

void MetalRenderBackendImpl::unregisterBitmapTip(std::int32_t id) {
    @autoreleasepool {
        bitmapTips_.erase(id);
    }
}

void MetalRenderBackendImpl::clearBitmapTips() {
    @autoreleasepool {
        bitmapTips_.clear();
    }
}

void MetalRenderBackendImpl::setExtendedBrushDynamics(const BrushParams& params, std::uint64_t seed) {
    bitmapTipId_ = params.bitmapTipId;
    contourNoise_ = std::clamp(params.contourNoise, 0.0f, 1.0f);
    dualTipShape_ = params.dualTipShape;
    dualTipScale_ = std::clamp(params.dualTipScale, 0.1f, 4.0f);
    dualTipStrength_ = std::clamp(params.dualTipStrength, 0.0f, 1.0f);
    strokeSeed_ = seed;
    const BrushParams amp = colourAmplitudes(params);
    jitterAmp_[0] = std::clamp(amp.hueJitter, 0.0f, 1.0f);
    jitterAmp_[1] = std::clamp(amp.satJitter, 0.0f, 1.0f);
    jitterAmp_[2] = std::clamp(amp.lightJitter, 0.0f, 1.0f);
    colourJitter_ = jitterAmp_[0] > 0.0f || jitterAmp_[1] > 0.0f || jitterAmp_[2] > 0.0f;
    dualGrain_ = std::clamp(params.dualGrain, 0.0f, 1.0f);
    dualGrainScale_ = std::clamp(params.dualGrainScale, 0.25f, 8.0f);
    if (!colourJitter_ && ready_) {
        @autoreleasepool {
            if (encoding_ == Encoding::Wet && wetPassHasJitter_) {
                endEncoding();
            }
            wetCol_ = nil;
        }
    }
}

void MetalRenderBackendImpl::setCloneSource(float srcX, float srcY, int layerId, bool aligned) {
    (void)layerId;
    cloneActive_ = true;
    cloneSrcX_ = srcX;
    cloneSrcY_ = srcY;
    cloneAligned_ = aligned;
    cloneOffsetSet_ = false;
}

void MetalRenderBackendImpl::clearCloneSource() {
    cloneActive_ = false;
    cloneOffsetSet_ = false;
    clearCloneSourceTiles();
}

void MetalRenderBackendImpl::setCloneSourceTile(int tx, int ty, const std::uint8_t* pixels) {
    if (!ready_) {
        return;
    }
    cloneSourceTilesPopulated_ = true;
    const TileRect t = tileRect(tx, ty);
    if (t.rect.empty()) {
        return;
    }
    @autoreleasepool {
        if (pixels == nullptr) {
            if (cloneTex_ != nil) {
                clearRegion(cloneTex_, t.rect, kTileChannels);
            }
            return;
        }
        if (!ensureCloneTexture()) {
            return;
        }
        const Staged s = stage(static_cast<std::size_t>(t.w) * static_cast<std::size_t>(t.h) * kTileChannels);
        if (s.ptr == nullptr) {
            return;
        }
        packTileRows(pixels, t.localX, t.localY, t.w, t.h, kTileChannels, s.ptr);
        uploadRegion(s, 0, kTileChannels, cloneTex_, t.rect.x0, t.rect.y0, t.w, t.h);
        cloneSnapshotValid_ = true;
    }
}

void MetalRenderBackendImpl::clearCloneSourceTiles() {
    @autoreleasepool {
        cloneSourceTilesPopulated_ = false;
        cloneSnapshotValid_ = false;
        cloneTex_ = nil;
    }
}

void MetalRenderBackendImpl::setCloneActiveBrush(bool active) noexcept {
    cloneActiveBrush_ = active;
}

bool MetalRenderBackendImpl::cloneOffset(float& x, float& y) const noexcept {
    x = cloneOffsetX_;
    y = cloneOffsetY_;
    return cloneActive_ && cloneOffsetSet_;
}

void MetalRenderBackendImpl::setCloneOffset(float x, float y) noexcept {
    cloneOffsetX_ = x;
    cloneOffsetY_ = y;
    cloneOffsetSet_ = cloneActive_;
}

void MetalRenderBackendImpl::setTileableMode(int mode) noexcept {
    tileableMode_ = (mode >= 0 && mode <= 3) ? mode : 0;
}

void MetalRenderBackendImpl::beginStroke(const StrokeStyle& style) {
    style_ = style;
    hasPrevDirectDab_ = false;
    strokeDabCounter_ = 0;
    if (!ready_) {
        return;
    }
    @autoreleasepool {
        clearTexture(wet_);
        if (wetCol_ != nil) {
            clearTexture(wetCol_);
        }
        if (cloneActive_ && cloneActiveBrush_) {
            if (!cloneAligned_) {
                cloneOffsetSet_ = false;
            }
            if (!cloneSourceTilesPopulated_) {
                if (ensureCloneTexture()) {
                    copyRegion(active_, 0, 0, cloneTex_, 0, 0, canvasW_, canvasH_);
                    cloneSnapshotValid_ = true;
                } else {
                    cloneSnapshotValid_ = false;
                }
            }
        }
    }
}

void MetalRenderBackendImpl::stampWet(const Dab* dabs, int n) {
    if (!ready_ || dabs == nullptr || n <= 0) {
        return;
    }
    const bool useClone = cloneActive_ && cloneActiveBrush_;
    if (useClone && !cloneOffsetSet_) {
        cloneOffsetX_ = cloneSrcX_ - dabs[0].x;
        cloneOffsetY_ = cloneSrcY_ - dabs[0].y;
        cloneOffsetSet_ = true;
    }
    @autoreleasepool {
        const bool jitter = colourJitter_ && !style_.erase && !useClone && ensureWetColour();
        id<MTLTexture> tipTex = bitmapTipTexture(bitmapTipId_);

        const std::uint32_t baseIndex = strokeDabCounter_;
        strokeDabCounter_ += static_cast<std::uint32_t>(n);

        const Dab* drawDabs = dabs;
        int drawCount = n;
        const std::uint32_t* drawIndices = nullptr;
        if (tileableMode_ != 0) {
            expandTileableDabs(dabs, n, baseIndex, wrappedDabsScratch_, wrappedIndicesScratch_);
            if (wrappedDabsScratch_.empty()) {
                return;
            }
            drawDabs = wrappedDabsScratch_.data();
            drawCount = static_cast<int>(wrappedDabsScratch_.size());
            drawIndices = wrappedIndicesScratch_.data();
        }

        const std::size_t dabBytes = static_cast<std::size_t>(drawCount) * sizeof(Dab);
        const std::size_t idxAlign = 16;
        const std::size_t dabPadded = (dabBytes + idxAlign - 1) & ~(idxAlign - 1);
        const std::size_t idxBytes = (drawIndices != nullptr)
            ? static_cast<std::size_t>(drawCount) * sizeof(std::uint32_t)
            : 0u;
        const Staged s = stage(dabPadded + idxBytes);
        if (s.ptr == nullptr) {
            return; // trait trop long pour la mémoire disponible
        }
        std::memcpy(s.ptr, drawDabs, dabBytes);
        if (drawIndices != nullptr) {
            std::memcpy(s.ptr + dabPadded, drawIndices, idxBytes);
        }

        float baseColor[3]{};
        unpackColorRgb(style_.rgba, baseColor);
        EsqStampUniforms u{};
        u.baseColor = simd_make_float4(baseColor[0], baseColor[1], baseColor[2], 1.0f);
        u.jitterAmp = simd_make_float4(jitterAmp_[0], jitterAmp_[1], jitterAmp_[2], 0.0f);
        u.canvasSize = simd_make_float2(static_cast<float>(canvasW_), static_cast<float>(canvasH_));
        u.hardness = style_.hardness;
        u.grainStrength = std::max(0.0f, style_.grainStrength);   // les deux ancrages, comme le rendu GLES
        u.grainAnchor = (style_.grainAnchor == GrainAnchor::Canvas) ? 1 : 0;
        u.jitterOn = jitter ? 1 : 0;
        u.dualTipShape = dualTipShape_;
        u.dualTipScale = dualTipScale_;
        u.dualTipStrength = dualTipStrength_;
        u.dualGrain = dualGrain_;
        u.dualGrainScale = dualGrainScale_;
        u.contourNoise = contourNoise_;
        u.bitmapTipOn = (tipTex != nil) ? 1 : 0;
        u.strokeSeed16 = static_cast<unsigned int>(strokeSeed_ & 0xFFFFu);
        u.dabBaseIndex = baseIndex;
        u.hasDabIndices = (drawIndices != nullptr) ? 1 : 0;

        id<MTLRenderCommandEncoder> enc = wetEncoder(jitter);
        [enc setRenderPipelineState:jitter ? stampWetJitterPso_ : stampWetPso_];
        [enc setVertexBuffer:s.buffer offset:s.offset atIndex:0];
        [enc setVertexBytes:&u length:sizeof(u) atIndex:1];
        if (drawIndices != nullptr) {
            [enc setVertexBuffer:s.buffer offset:s.offset + dabPadded atIndex:2];
        } else {
            [enc setVertexBuffer:zero_ offset:0 atIndex:2];
        }
        [enc setFragmentBytes:&u length:sizeof(u) atIndex:1];
        [enc setFragmentTexture:paper_ atIndex:0];
        [enc setFragmentTexture:(tipTex != nil ? tipTex : dummy_) atIndex:1];
        [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip
                vertexStart:0
                vertexCount:4
              instanceCount:static_cast<NSUInteger>(drawCount)];
    }
}

void MetalRenderBackendImpl::clearWet(const CanvasRect& r) {
    if (!ready_) {
        return;
    }
    const CanvasRect clipped = clipToCanvas(r);
    if (clipped.empty()) {
        return;
    }
    @autoreleasepool {
        if (clipped.x0 == 0 && clipped.y0 == 0 && clipped.x1 == canvasW_ && clipped.y1 == canvasH_) {
            clearTexture(wet_);
            if (wetCol_ != nil) {
                clearTexture(wetCol_);
            }
        } else {
            clearRegion(wet_, clipped, 2);
            if (wetCol_ != nil) {
                clearRegion(wetCol_, clipped, 8);
            }
        }
    }
}

void MetalRenderBackendImpl::commitWet(const CanvasRect& r) {
    if (!ready_) {
        return;
    }
    const CanvasRect clipped = (tileableMode_ != 0)
        ? CanvasRect{0, 0, canvasW_, canvasH_}
        : clipToCanvas(r);
    if (clipped.empty()) {
        return;
    }
    // Gomme verrouillée en alpha : sans effet sur l'alpha (ni sur le RVB prémultiplié).
    if (style_.erase && style_.alphaLock) {
        clearWet(clipped);
        return;
    }
    const bool useClone = cloneActive_ && cloneActiveBrush_ &&
                          (cloneSnapshotValid_ || cloneSourceTilesPopulated_) && !style_.erase;
    const bool useJitter = colourJitter_ && !style_.erase && !useClone && wetCol_ != nil;
    @autoreleasepool {
        flushDeferredOverlapping(clipped);
        if (commitScratch_ == nil) {
            commitScratch_ = makeTexture(MTLPixelFormatRGBA8Unorm, std::min(kCommitChunk, canvasW_),
                                         std::min(kCommitChunk, canvasH_), MTLTextureUsageShaderRead);
        }
        id<MTLTexture> scratch = (commitScratch_ != nil) ? commitScratch_ : workDst_;
        const int stepX = static_cast<int>(scratch.width);
        const int stepY = static_cast<int>(scratch.height);
        const bool pigment = !style_.erase && (style_.pigment || style_.spectral) && !useClone;

        for (int y0 = clipped.y0; y0 < clipped.y1; y0 += stepY) {
            const int subH = std::min(stepY, clipped.y1 - y0);
            for (int x0 = clipped.x0; x0 < clipped.x1; x0 += stepX) {
                const int subW = std::min(stepX, clipped.x1 - x0);
                copyRegion(active_, x0, y0, scratch, 0, 0, subW, subH);

                EsqCommitUniforms u{};
                u.stroke = strokeUniforms();
                u.origin = simd_make_int2(x0, y0);
                u.size = simd_make_int2(subW, subH);
                u.cloneOffset = simd_make_float2(cloneOffsetX_, cloneOffsetY_);
                u.canvasSize = simd_make_int2(canvasW_, canvasH_);
                u.hasSel = selectionOn() ? 1 : 0;
                u.hasWetCol = useJitter ? 1 : 0;
                u.useClone = useClone ? 1 : 0;
                u.hasCloneTex = (useClone && cloneTex_ != nil) ? 1 : 0;
                u.tileableMode = tileableMode_;

                id<MTLComputeCommandEncoder> enc = computeEncoder();
                [enc setTexture:scratch atIndex:0];
                [enc setTexture:wet_ atIndex:1];
                [enc setTexture:(selectionOn() ? sel_ : dummy_) atIndex:2];
                [enc setTexture:active_ atIndex:3];
                [enc setTexture:(useJitter ? wetCol_ : dummy_) atIndex:4];
                if (!pigment) {
                    [enc setTexture:((useClone && cloneTex_ != nil) ? cloneTex_ : dummy_) atIndex:5];
                    [enc setTexture:paper_ atIndex:6];
                }
                [enc setBytes:&u length:sizeof(u) atIndex:0];
                dispatch(enc, pigment ? commitPigmentPso_ : commitWetPso_, subW, subH);
            }
        }
        clearWet(clipped);
    }
}

void MetalRenderBackendImpl::stampClone(const Dab* dabs, int n) {
    if (!ready_ || !cloneActive_ || !cloneActiveBrush_ || dabs == nullptr || n <= 0) {
        return;
    }
    if (style_.erase && style_.alphaLock) {
        return;
    }
    const float op = std::clamp(style_.opacity, 0.0f, 1.0f);
    if (op <= 0.0f) {
        return;
    }
    @autoreleasepool {
        if (!cloneSourceTilesPopulated_ && !cloneSnapshotValid_) {
            if (ensureCloneTexture()) {
                copyRegion(active_, 0, 0, cloneTex_, 0, 0, canvasW_, canvasH_);
                cloneSnapshotValid_ = true;
            }
        }
        if (!cloneOffsetSet_) {
            cloneOffsetX_ = cloneSrcX_ - dabs[0].x;
            cloneOffsetY_ = cloneSrcY_ - dabs[0].y;
            cloneOffsetSet_ = true;
        }
        id<MTLTexture> tipTex = bitmapTipTexture(bitmapTipId_);
        if (commitScratch_ == nil) {
            commitScratch_ = makeTexture(MTLPixelFormatRGBA8Unorm, std::min(kCommitChunk, canvasW_),
                                         std::min(kCommitChunk, canvasH_), MTLTextureUsageShaderRead);
        }
        id<MTLTexture> scratch = (commitScratch_ != nil) ? commitScratch_ : workDst_;
        const int stepX = static_cast<int>(scratch.width);
        const int stepY = static_cast<int>(scratch.height);

        const std::uint32_t baseIndex = strokeDabCounter_;
        strokeDabCounter_ += static_cast<std::uint32_t>(n);

        expandTileableDabs(dabs, n, baseIndex, wrappedDabsScratch_, wrappedIndicesScratch_);
        for (std::size_t i = 0; i < wrappedDabsScratch_.size(); ++i) {
            const Dab& dab = wrappedDabsScratch_[i];
            const std::uint32_t dabIdx = wrappedIndicesScratch_[i];
            const float reach = dabBoundsRadius(dab);
            const CanvasRect clipped = clipToCanvas(CanvasRect{
                static_cast<int>(std::floor(dab.x - reach)),
                static_cast<int>(std::floor(dab.y - reach)),
                static_cast<int>(std::ceil(dab.x + reach)),
                static_cast<int>(std::ceil(dab.y + reach)),
            });
            if (clipped.empty()) {
                continue;
            }
            flushDeferredOverlapping(clipped);
            const pixel_math::DabFrame frame = pixel_math::makeDabFrame(dab);
            const float clampedFlow = std::clamp(dab.flow, 0.0f, 1.0f);
            const float c = std::cos(dab.angle);
            const float s = std::sin(dab.angle);
            const float invAspect = (dab.aspect < 1.0f) ? (1.0f / std::max(dab.aspect, 0.05f)) : 1.0f;

            for (int y0 = clipped.y0; y0 < clipped.y1; y0 += stepY) {
                const int subH = std::min(stepY, clipped.y1 - y0);
                for (int x0 = clipped.x0; x0 < clipped.x1; x0 += stepX) {
                    const int subW = std::min(stepX, clipped.x1 - x0);
                    copyRegion(active_, x0, y0, scratch, 0, 0, subW, subH);

                    EsqCloneUniforms u{};
                    u.frame = simd_make_float4(c, s, invAspect, frame.round ? 0.0f : 1.0f);
                    u.dstOrigin = simd_make_int2(x0, y0);
                    u.size = simd_make_int2(subW, subH);
                    u.canvasSize = simd_make_int2(canvasW_, canvasH_);
                    u.dabCenter = simd_make_float2(dab.x, dab.y);
                    u.cloneOffset = simd_make_float2(cloneOffsetX_, cloneOffsetY_);
                    u.radius = dab.radius;
                    u.hardness = style_.hardness;
                    u.flow = clampedFlow;
                    u.opacity = op;
                    u.contourNoise = contourNoise_;
                    u.dualTipScale = dualTipScale_;
                    u.dualTipStrength = dualTipStrength_;
                    u.dualGrain = dualGrain_;
                    u.dualGrainScale = dualGrainScale_;
                    u.dualTipShape = dualTipShape_;
                    u.tipShape = dab.tipShape;
                    u.isElliptical = (dab.aspect < 1.0f) ? 1 : 0;
                    u.bitmapTipOn = (tipTex != nil) ? 1 : 0;
                    u.hasSel = selectionOn() ? 1 : 0;
                    u.hasCloneTex = (cloneTex_ != nil) ? 1 : 0;
                    u.alphaLock = style_.alphaLock ? 1 : 0;
                    u.tileableMode = tileableMode_;
                    u.strokeSeed16 = static_cast<unsigned int>(strokeSeed_ & 0xFFFFu);
                    u.dabIndex = dabIdx;

                    id<MTLComputeCommandEncoder> enc = computeEncoder();
                    [enc setTexture:scratch atIndex:0];
                    [enc setTexture:(cloneTex_ != nil ? cloneTex_ : dummy_) atIndex:1];
                    [enc setTexture:(selectionOn() ? sel_ : dummy_) atIndex:2];
                    [enc setTexture:active_ atIndex:3];
                    [enc setTexture:(tipTex != nil ? tipTex : dummy_) atIndex:4];
                    [enc setTexture:paper_ atIndex:5];
                    [enc setBytes:&u length:sizeof(u) atIndex:0];
                    dispatch(enc, stampClonePso_, subW, subH);
                }
            }
        }
    }
}

void MetalRenderBackendImpl::stampDirect(const Dab* dabs, int n, const DirectParams& params) {
    if (!ready_ || dabs == nullptr || n <= 0) {
        return;
    }
    const float strength = std::clamp(params.strength, 0.0f, 1.0f);
    @autoreleasepool {
        for (int i = 0; i < n; ++i) {
            const Dab& dab = dabs[i];
            if (!hasPrevDirectDab_) {
                prevDirectDab_ = dab;
                hasPrevDirectDab_ = true;
                continue;
            }
            const float dx = dab.x - prevDirectDab_.x;
            const float dy = dab.y - prevDirectDab_.y;
            prevDirectDab_ = dab;

            if ((dx == 0.0f && dy == 0.0f) || dab.radius <= 0.0f || dab.flow <= 0.0f || strength <= 0.0f) {
                continue;
            }
            const float clampedFlow = std::clamp(dab.flow, 0.0f, 1.0f);
            const pixel_math::DabFrame frame = pixel_math::makeDabFrame(dab);
            const float reach = dabBoundsRadius(dab);
            const int x0 = std::max(0, static_cast<int>(std::floor(dab.x - reach)));
            const int y0 = std::max(0, static_cast<int>(std::floor(dab.y - reach)));
            const int x1 = std::min(canvasW_, static_cast<int>(std::ceil(dab.x + reach)));
            const int y1 = std::min(canvasH_, static_cast<int>(std::ceil(dab.y + reach)));
            if (x0 >= x1 || y0 >= y1) {
                continue;
            }
            flushDeferredOverlapping(CanvasRect{x0, y0, x1, y1});

            // Parcourir les blocs dans le sens opposé à d pour ne jamais écraser active_avant(p - d).
            const int numX = (x1 - x0 + kDirectChunkSize - 1) / kDirectChunkSize;
            const int numY = (y1 - y0 + kDirectChunkSize - 1) / kDirectChunkSize;
            for (int iy = 0; iy < numY; ++iy) {
                const int jy = (dy >= 0.0f) ? (numY - 1 - iy) : iy;
                const int cy0 = y0 + jy * kDirectChunkSize;
                const int cy1 = std::min(y1, cy0 + kDirectChunkSize);
                const int ch = cy1 - cy0;

                for (int ix = 0; ix < numX; ++ix) {
                    const int jx = (dx >= 0.0f) ? (numX - 1 - ix) : ix;
                    const int cx0 = x0 + jx * kDirectChunkSize;
                    const int cx1 = std::min(x1, cx0 + kDirectChunkSize);
                    const int cw = cx1 - cx0;

                    const int minSrcX = static_cast<int>(std::floor(static_cast<float>(cx0) - dx));
                    const int maxSrcX = static_cast<int>(std::floor(static_cast<float>(cx1 - 1) - dx)) + 2;
                    const int minSrcY = static_cast<int>(std::floor(static_cast<float>(cy0) - dy));
                    const int maxSrcY = static_cast<int>(std::floor(static_cast<float>(cy1 - 1) - dy)) + 2;
                    const int srcX0 = std::max(0, minSrcX);
                    const int srcY0 = std::max(0, minSrcY);
                    const int srcX1 = std::min(canvasW_, maxSrcX);
                    const int srcY1 = std::min(canvasH_, maxSrcY);
                    const int srcW = std::max(0, srcX1 - srcX0);
                    const int srcH = std::max(0, srcY1 - srcY0);

                    copyRegion(active_, cx0, cy0, workDst_, 0, 0, cw, ch);
                    if (srcW > 0 && srcH > 0) {
                        copyRegion(active_, srcX0, srcY0, workSrc_, 0, 0, srcW, srcH);
                    }

                    EsqDirectUniforms u{};
                    u.frame = frame.round ? simd_make_float4(0.0f, 0.0f, 0.0f, 0.0f)
                                          : simd_make_float4(frame.c, frame.s, frame.invAspect, 0.0f);
                    u.dstOrigin = simd_make_int2(cx0, cy0);
                    u.size = simd_make_int2(cw, ch);
                    u.srcOrigin = simd_make_int2(srcX0, srcY0);
                    u.srcSize = simd_make_int2(srcW, srcH);
                    u.canvasSize = simd_make_int2(canvasW_, canvasH_);
                    u.dabCenter = simd_make_float2(dab.x, dab.y);
                    u.delta = simd_make_float2(dx, dy);
                    u.radius = dab.radius;
                    u.hardness = style_.hardness;
                    u.flow = clampedFlow;
                    u.strength = strength;
                    u.tipShape = dab.tipShape;
                    u.hasSel = selectionOn() ? 1 : 0;

                    id<MTLComputeCommandEncoder> enc = computeEncoder();
                    [enc setTexture:workDst_ atIndex:0];
                    [enc setTexture:workSrc_ atIndex:1];
                    [enc setTexture:(selectionOn() ? sel_ : dummy_) atIndex:2];
                    [enc setTexture:active_ atIndex:3];
                    [enc setBytes:&u length:sizeof(u) atIndex:0];
                    dispatch(enc, stampDirectPso_, cw, ch);
                }
            }
        }
    }
}

// ------------------------------------------------------------------------------------------------
// Relectures
// ------------------------------------------------------------------------------------------------

void MetalRenderBackendImpl::setReadbackRingSize(int slots) {
    ringSize_ = std::clamp(slots, kRingSizeMin, kRingSizeMax);
}

int MetalRenderBackendImpl::findFreeRingSlot() const noexcept {
    for (std::size_t i = 0; i < ringInUse_.size(); ++i) {
        if (!ringInUse_[i]) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int MetalRenderBackendImpl::acquireRingSlot() {
    const int free = findFreeRingSlot();
    if (free >= 0) {
        return free;
    }
    // Anneau plein : on attend la plus ancienne relecture et on la transfère en RAM.
    for (auto& entry : readbacks_) {
        if (entry.state == ReadState::InRing) {
            const int slot = entry.ringSlot;
            completeToCpu(entry);
            return slot;
        }
    }
    return -1;
}

int MetalRenderBackendImpl::takeCpuSlot() {
    std::size_t i = 0;
    while (i < cpuInUse_.size() && cpuInUse_[i]) {
        ++i;
    }
    if (i == cpuInUse_.size()) {
        cpuTiles_.emplace_back();
        cpuInUse_.push_back(false);
    }
    cpuTiles_[i].resize(kTileBytes);
    cpuInUse_[i] = true;
    return static_cast<int>(i);
}

bool MetalRenderBackendImpl::hasDeferred() const noexcept {
    return std::any_of(readbacks_.begin(), readbacks_.end(),
                       [](const Readback& e) { return e.state == ReadState::Deferred; });
}

void MetalRenderBackendImpl::atlasOrigin(int slot, int& x, int& y) const noexcept {
    const int cols = std::max(1, atlasCols_);
    x = (slot % cols) * kTileSize;
    y = (slot / cols) * kTileSize;
}

void MetalRenderBackendImpl::issueReadback(Readback& entry, int slot) {
    if (slot < 0) {
        return;
    }
    const TileRect t = tileRect(entry.tileX, entry.tileY);
    auto& buffer = ring_[static_cast<std::size_t>(slot)];
    if (buffer == nil) {
        buffer = [device_ newBufferWithLength:kTileBytes options:MTLResourceStorageModeShared];
    }
    id<MTLTexture> source = active_;
    int x = t.rect.x0;
    int y = t.rect.y0;
    if (entry.atlasSlot >= 0) {
        source = atlas_;
        atlasOrigin(entry.atlasSlot, x, y);
        x += t.localX;
        y += t.localY;
    }
    const NSUInteger w = static_cast<NSUInteger>(t.w);
    const NSUInteger h = static_cast<NSUInteger>(t.h);
    [blitEncoder() copyFromTexture:source
                       sourceSlice:0
                       sourceLevel:0
                      sourceOrigin:MTLOriginMake(static_cast<NSUInteger>(x), static_cast<NSUInteger>(y), 0)
                        sourceSize:MTLSizeMake(w, h, 1)
                          toBuffer:buffer
                 destinationOffset:0
            destinationBytesPerRow:w * kTileChannels
          destinationBytesPerImage:w * h * kTileChannels];
    entry.state = ReadState::InRing;
    entry.ringSlot = slot;
    entry.serial = serial_;
    ringInUse_[static_cast<std::size_t>(slot)] = true;
}

void MetalRenderBackendImpl::copyRingToTile(const Readback& entry, std::uint8_t* out) const noexcept {
    const TileRect t = tileRect(entry.tileX, entry.tileY);
    unpackTileRows(static_cast<const std::uint8_t*>(ring_[static_cast<std::size_t>(entry.ringSlot)].contents),
                   t.w, t.h, t.localX, t.localY, out);
}

void MetalRenderBackendImpl::completeToCpu(Readback& entry) {
    waitSerial(entry.serial);
    const int cpu = takeCpuSlot();
    copyRingToTile(entry, cpuTiles_[static_cast<std::size_t>(cpu)].data());
    ringInUse_[static_cast<std::size_t>(entry.ringSlot)] = false;
    entry.ringSlot = -1;
    entry.cpuSlot = cpu;
    entry.state = ReadState::InCpu;
}

// Jamais bloquant : émet les différées, dans l'ordre, tant qu'un emplacement est libre.
void MetalRenderBackendImpl::pumpDeferred() {
    for (auto& entry : readbacks_) {
        if (entry.state != ReadState::Deferred) {
            continue;
        }
        const int slot = findFreeRingSlot();
        if (slot < 0) {
            return;
        }
        issueReadback(entry, slot);
    }
}

void MetalRenderBackendImpl::issueDeferredThrough(std::size_t last) {
    for (std::size_t i = 0; i <= last && i < readbacks_.size(); ++i) {
        if (readbacks_[i].state == ReadState::Deferred) {
            issueReadback(readbacks_[i], acquireRingSlot());
        }
    }
}

// Avant d'écrire dans le calque actif : émet les différées jusqu'à la dernière dont la tuile recoupe r.
void MetalRenderBackendImpl::flushDeferredOverlapping(const CanvasRect& r) {
    if (r.empty() || !hasDeferred()) {
        return;
    }
    pumpDeferred();
    bool found = false;
    std::size_t last = 0;
    for (std::size_t i = 0; i < readbacks_.size(); ++i) {
        const Readback& e = readbacks_[i];
        if (e.state != ReadState::Deferred || e.atlasSlot >= 0) {
            continue;
        }
        const int baseX = e.tileX * kTileSize;
        const int baseY = e.tileY * kTileSize;
        if (r.x0 < baseX + kTileSize && r.x1 > baseX && r.y0 < baseY + kTileSize && r.y1 > baseY) {
            last = i;
            found = true;
        }
    }
    if (found) {
        issueDeferredThrough(last);
    }
}

void MetalRenderBackendImpl::flushDeferredForSlot(int slot) {
    if (!hasDeferred()) {
        return;
    }
    pumpDeferred();
    bool found = false;
    std::size_t last = 0;
    for (std::size_t i = 0; i < readbacks_.size(); ++i) {
        if (readbacks_[i].state == ReadState::Deferred && readbacks_[i].atlasSlot == slot) {
            last = i;
            found = true;
        }
    }
    if (found) {
        issueDeferredThrough(last);
    }
}

void MetalRenderBackendImpl::commitPendingReadbacks() {
    for (const auto& e : readbacks_) {
        if (e.state == ReadState::InRing && e.serial >= serial_) {
            commit();
            return;
        }
    }
}

ReadbackTicket MetalRenderBackendImpl::addReadback(int tx, int ty, int atlasSlot) {
    Readback entry;
    entry.ticket = nextTicket_++;
    entry.tileX = tx;
    entry.tileY = ty;
    entry.atlasSlot = atlasSlot;
    if (tileRect(tx, ty).rect.empty()) {
        entry.state = ReadState::InCpu;
        entry.cpuSlot = takeCpuSlot();
        std::memset(cpuTiles_[static_cast<std::size_t>(entry.cpuSlot)].data(), 0, kTileBytes);
        readbacks_.push_back(entry);
        return entry.ticket;
    }
    pumpDeferred();
    const int slot = hasDeferred() ? -1 : findFreeRingSlot();
    readbacks_.push_back(entry); // sans emplacement : différée
    issueReadback(readbacks_.back(), slot);
    return entry.ticket;
}

ReadbackTicket MetalRenderBackendImpl::requestReadback(int tx, int ty) {
    if (!ready_) {
        return 0;
    }
    @autoreleasepool {
        return addReadback(tx, ty, -1);
    }
}

bool MetalRenderBackendImpl::pollReadback(ReadbackTicket t, std::uint8_t* out) {
    if (!ready_ || out == nullptr) {
        return false;
    }
    @autoreleasepool {
        pumpDeferred();
        const auto it = std::find_if(readbacks_.begin(), readbacks_.end(),
                                     [t](const Readback& e) { return e.ticket == t; });
        if (it == readbacks_.end() || it->state == ReadState::Deferred) {
            return false;
        }
        if (it->state == ReadState::InCpu) {
            std::memcpy(out, cpuTiles_[static_cast<std::size_t>(it->cpuSlot)].data(), kTileBytes);
            cpuInUse_[static_cast<std::size_t>(it->cpuSlot)] = false;
        } else {
            if (it->serial >= serial_) {
                commit(); // sans soumission, la relecture n'aboutirait jamais
            }
            if (!isDone(it->serial)) {
                return false;
            }
            copyRingToTile(*it, out);
            ringInUse_[static_cast<std::size_t>(it->ringSlot)] = false;
        }
        readbacks_.erase(it);
        pumpDeferred();
    }
    return true;
}

void MetalRenderBackendImpl::flushReadbacks() {
    if (!ready_) {
        return;
    }
    @autoreleasepool {
        if (!readbacks_.empty()) {
            issueDeferredThrough(readbacks_.size() - 1);
        }
        std::uint64_t last = 0;
        for (const auto& e : readbacks_) {
            if (e.state == ReadState::InRing) {
                last = std::max(last, e.serial);
            }
        }
        if (last != 0) {
            waitSerial(last);
        }
    }
}

void MetalRenderBackendImpl::pumpReadbacks() {
    if (!ready_) {
        return;
    }
    @autoreleasepool {
        pumpDeferred();
        commitPendingReadbacks();
    }
}

void MetalRenderBackendImpl::waitOldestReadback() {
    if (!ready_) {
        return;
    }
    @autoreleasepool {
        pumpDeferred();
        for (auto& entry : readbacks_) {
            if (entry.state == ReadState::InRing) {
                completeToCpu(entry);
                break;
            }
        }
        pumpDeferred();
        commitPendingReadbacks();
    }
}

// ------------------------------------------------------------------------------------------------
// Historique GPU
// ------------------------------------------------------------------------------------------------

void MetalRenderBackendImpl::gpuSnapshotTile(int slot, int tx, int ty) {
    if (!ready_ || slot < 0 || slot >= gpuSlots_) {
        return;
    }
    const TileRect t = tileRect(tx, ty);
    if (t.rect.empty()) {
        return;
    }
    @autoreleasepool {
        flushDeferredForSlot(slot); // une relecture en attente de cet emplacement doit voir l'ancien contenu
        int ax = 0;
        int ay = 0;
        atlasOrigin(slot, ax, ay);
        copyRegion(active_, t.rect.x0, t.rect.y0, atlas_, ax, ay, t.w, t.h);
    }
}

void MetalRenderBackendImpl::gpuSwapTile(int slot, int tx, int ty) {
    if (!ready_ || slot < 0 || slot >= gpuSlots_) {
        return;
    }
    const TileRect t = tileRect(tx, ty);
    if (t.rect.empty()) {
        return;
    }
    @autoreleasepool {
        flushDeferredOverlapping(t.rect);
        flushDeferredForSlot(slot);
        int ax = 0;
        int ay = 0;
        atlasOrigin(slot, ax, ay);
        copyRegion(active_, t.rect.x0, t.rect.y0, swap_, 0, 0, t.w, t.h);
        copyRegion(atlas_, ax, ay, active_, t.rect.x0, t.rect.y0, t.w, t.h);
        copyRegion(swap_, 0, 0, atlas_, ax, ay, t.w, t.h);
    }
}

ReadbackTicket MetalRenderBackendImpl::requestGpuSnapshotReadback(int slot, int tx, int ty) {
    if (!ready_ || slot < 0 || slot >= gpuSlots_) {
        return 0;
    }
    @autoreleasepool {
        return addReadback(tx, ty, slot);
    }
}

bool MetalRenderBackendImpl::readGpuSnapshotNow(int slot, int tx, int ty, std::uint8_t* out) {
    if (!ready_ || out == nullptr || slot < 0 || slot >= gpuSlots_) {
        return false;
    }
    const TileRect t = tileRect(tx, ty);
    if (t.rect.empty()) {
        std::memset(out, 0, kTileBytes);
        return true;
    }
    @autoreleasepool {
        id<MTLBuffer> buffer = [device_ newBufferWithLength:kTileBytes options:MTLResourceStorageModeShared];
        if (buffer == nil) {
            return false;
        }
        int ax = 0;
        int ay = 0;
        atlasOrigin(slot, ax, ay);
        const NSUInteger w = static_cast<NSUInteger>(t.w);
        const NSUInteger h = static_cast<NSUInteger>(t.h);
        [blitEncoder() copyFromTexture:atlas_
                           sourceSlice:0
                           sourceLevel:0
                          sourceOrigin:MTLOriginMake(static_cast<NSUInteger>(ax + t.localX),
                                                     static_cast<NSUInteger>(ay + t.localY), 0)
                            sourceSize:MTLSizeMake(w, h, 1)
                              toBuffer:buffer
                     destinationOffset:0
                destinationBytesPerRow:w * kTileChannels
              destinationBytesPerImage:w * h * kTileChannels];
        waitIdle();
        unpackTileRows(static_cast<const std::uint8_t*>(buffer.contents), t.w, t.h, t.localX, t.localY, out);
    }
    return true;
}

// ------------------------------------------------------------------------------------------------
// Composites et mode final
// ------------------------------------------------------------------------------------------------

void MetalRenderBackendImpl::beginComposite(Composite which) {
    if (!ready_) {
        return;
    }
    @autoreleasepool {
        clearTexture(which == Composite::Below ? below_ : above_);
    }
}

void MetalRenderBackendImpl::blendTile(const TileRect& t, const std::uint8_t* pixels, const std::uint8_t* clipBase,
                                       float opacity, BlendMode mode, id<MTLTexture> readTex,
                                       id<MTLTexture> writeTex, int writeX, int writeY) {
    const bool hasClip = (clipBase != nullptr);
    const std::size_t pixelCount = static_cast<std::size_t>(t.w) * static_cast<std::size_t>(t.h);
    const Staged s = stage(pixelCount * kTileChannels + (hasClip ? pixelCount : 0));
    if (s.ptr == nullptr) {
        return;
    }
    packTileRows(pixels, t.localX, t.localY, t.w, t.h, kTileChannels, s.ptr);
    uploadRegion(s, 0, kTileChannels, workSrc_, 0, 0, t.w, t.h);
    if (hasClip) {
        packTileAlpha(clipBase, t.localX, t.localY, t.w, t.h, s.ptr + pixelCount * kTileChannels);
        uploadRegion(s, pixelCount * kTileChannels, 1, workClip_, 0, 0, t.w, t.h);
    }
    blendCore(t, workSrc_, hasClip, nil, opacity, mode, readTex, writeTex, writeX, writeY);
}

void MetalRenderBackendImpl::blendCore(const TileRect& t, id<MTLTexture> srcTex, bool hasClip, id<MTLTexture> maskTex,
                                       float opacity, BlendMode mode, id<MTLTexture> readTex,
                                       id<MTLTexture> writeTex, int writeX, int writeY) {
    int readX = writeX;
    int readY = writeY;
    if (readTex == nil) {
        copyRegion(writeTex, writeX, writeY, workDst_, 0, 0, t.w, t.h);
        readTex = workDst_;
        readX = 0;
        readY = 0;
    }

    EsqBlendUniforms u{};
    u.readOrigin = simd_make_int2(readX, readY);
    u.writeOrigin = simd_make_int2(writeX, writeY);
    u.size = simd_make_int2(t.w, t.h);
    u.opacity = opacity;
    u.blendMode = static_cast<int>(mode);
    u.hasClip = hasClip ? 1 : 0;
    u.hasMask = maskTex != nil ? 1 : 0;

    id<MTLComputeCommandEncoder> enc = computeEncoder();
    [enc setTexture:srcTex atIndex:0];
    [enc setTexture:readTex atIndex:1];
    [enc setTexture:(hasClip ? workClip_ : dummy_) atIndex:2];
    [enc setTexture:writeTex atIndex:3];
    [enc setTexture:(maskTex != nil ? maskTex : dummy_) atIndex:4];
    [enc setBytes:&u length:sizeof(u) atIndex:0];
    dispatch(enc, compositePso_, t.w, t.h);
}

void MetalRenderBackendImpl::compositeTile(Composite which, int tx, int ty, const std::uint8_t* pixels,
                                           float opacity, BlendMode mode, const std::uint8_t* clipBase) {
    if (!ready_ || pixels == nullptr) {
        return;
    }
    const std::uint8_t opByte = pixel_math::floatToByte(std::clamp(opacity, 0.0f, 1.0f));
    if (opByte == 0) {
        return;
    }
    const TileRect t = tileRect(tx, ty);
    if (t.rect.empty()) {
        return;
    }
    @autoreleasepool {
        blendTile(t, pixels, clipBase, static_cast<float>(opByte) / 255.0f, mode, nil,
                  which == Composite::Below ? below_ : above_, t.rect.x0, t.rect.y0);
    }
}

void MetalRenderBackendImpl::endComposite(Composite which) {
    (void)which;
}

void MetalRenderBackendImpl::setActiveOpacity(float opacity) {
    activeOpacity_ = static_cast<float>(pixel_math::floatToByte(opacity)) / 255.0f;
}

void MetalRenderBackendImpl::setActiveClipped(bool clipped) {
    activeClipped_ = clipped;
}

void MetalRenderBackendImpl::uploadClipBaseTile(int tx, int ty, const std::uint8_t* pixels) {
    if (!ready_) {
        return;
    }
    const TileRect t = tileRect(tx, ty);
    if (t.rect.empty()) {
        return;
    }
    @autoreleasepool {
        if (pixels == nullptr) {
            if (clipBase_ != nil) {
                clearRegion(clipBase_, t.rect, 1);
            }
            return;
        }
        if (clipBase_ == nil) {
            clipBase_ = makeTexture(MTLPixelFormatR8Unorm, canvasW_, canvasH_,
                                    MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
            if (clipBase_ == nil) {
                return;
            }
            clearTexture(clipBase_);
        }
        const Staged s = stage(static_cast<std::size_t>(t.w) * static_cast<std::size_t>(t.h));
        packTileAlpha(pixels, t.localX, t.localY, t.w, t.h, s.ptr);
        uploadRegion(s, 0, 1, clipBase_, t.rect.x0, t.rect.y0, t.w, t.h);
    }
}

void MetalRenderBackendImpl::setFinalMode(bool enabled) {
    finalMode_ = enabled;
}

void MetalRenderBackendImpl::dispatchFinalBegin(int stage, id<MTLTexture> out, const TileRect& t) {
    EsqFinalUniforms u{};
    u.stroke = strokeUniforms();
    u.origin = simd_make_int2(t.rect.x0, t.rect.y0);
    u.size = simd_make_int2(t.w, t.h);
    u.activeOpacity = activeOpacity_;
    u.activeClipped = activeClipped_ ? 1 : 0;
    u.hasClipBase = clipBase_ != nil ? 1 : 0;
    u.hasSel = selectionOn() ? 1 : 0;
    u.stage = stage;
    u.maskTarget = (activeTarget_ == ActiveTarget::Mask && maskedLayer_ != nil) ? 1 : 0;

    id<MTLComputeCommandEncoder> enc = computeEncoder();
    [enc setTexture:below_ atIndex:0];
    [enc setTexture:active_ atIndex:1];
    [enc setTexture:wet_ atIndex:2];
    [enc setTexture:(selectionOn() ? sel_ : dummy_) atIndex:3];
    [enc setTexture:(clipBase_ != nil ? clipBase_ : dummy_) atIndex:4];
    [enc setTexture:out atIndex:5];
    [enc setTexture:(u.maskTarget != 0 ? maskedLayer_ : dummy_) atIndex:6];
    const EsqLive live = liveUniforms();
    [enc setTexture:(live.useWetCol != 0 ? wetCol_ : dummy_) atIndex:7];
    [enc setTexture:(live.useClone != 0 ? cloneTex_ : dummy_) atIndex:8];
    [enc setTexture:paper_ atIndex:9];
    [enc setBytes:&u length:sizeof(u) atIndex:0];
    [enc setBytes:&live length:sizeof(live) atIndex:1];
    dispatch(enc, finalBeginPso_, t.w, t.h);
}

void MetalRenderBackendImpl::finalTileBegin(int tx, int ty) {
    if (!ready_) {
        return;
    }
    groupDepth_ = 0;
    groupedActive_ = false;
    finalTx_ = tx;
    finalTy_ = ty;
    const TileRect t = tileRect(tx, ty);
    if (t.rect.empty()) {
        return;
    }
    @autoreleasepool {
        const bool blendActive = activeBlendMode_ != BlendMode::Normal && ensureGroupWork();
        dispatchFinalBegin(blendActive ? 1 : 0, final_[static_cast<std::size_t>(finalCurrent_)], t);
        if (blendActive) {
            dispatchFinalBegin(2, activeSrc_, t);
            blendIntoTarget(t, activeSrc_, false, nil, 1.0f, activeBlendMode_);
        }
    }
}

void MetalRenderBackendImpl::finalTileApply(const std::uint8_t* pixels, float opacity, BlendMode mode,
                                            const std::uint8_t* clipBase) {
    if (!ready_ || pixels == nullptr) {
        return;
    }
    const std::uint8_t opByte = pixel_math::floatToByte(std::clamp(opacity, 0.0f, 1.0f));
    if (opByte == 0) {
        return;
    }
    const TileRect t = tileRect(finalTx_, finalTy_);
    if (t.rect.empty()) {
        return;
    }
    @autoreleasepool {
        const int iso = topIsolated();
        if (iso == 0) {
            const int next = 1 - finalCurrent_;
            blendTile(t, pixels, clipBase, static_cast<float>(opByte) / 255.0f, mode,
                      final_[static_cast<std::size_t>(finalCurrent_)], final_[static_cast<std::size_t>(next)], 0, 0);
            finalCurrent_ = next;
        } else {
            // Niveau de groupe : fusion sur place (la zone est d'abord copiée dans workDst_).
            blendTile(t, pixels, clipBase, static_cast<float>(opByte) / 255.0f, mode, nil,
                      groupLevels_[static_cast<std::size_t>(iso - 1)], 0, 0);
        }
    }
}

void MetalRenderBackendImpl::finalTileEnd() {
    // Une pile restée ouverte est abandonnée sans fusion : seul le niveau 0 est publié.
    groupDepth_ = 0;
    groupedActive_ = false;
    if (!ready_) {
        return;
    }
    const TileRect t = tileRect(finalTx_, finalTy_);
    if (t.rect.empty()) {
        return;
    }
    @autoreleasepool {
        copyRegion(final_[static_cast<std::size_t>(finalCurrent_)], 0, 0, above_, t.rect.x0, t.rect.y0, t.w, t.h);
    }
}

// ------------------------------------------------------------------------------------------------
// Mode final de groupe (évolution 19, §3.2 et §3.3)
// ------------------------------------------------------------------------------------------------

int MetalRenderBackendImpl::topIsolated() const noexcept {
    for (int d = groupDepth_; d >= 1; --d) {
        if (!groupPass_[static_cast<std::size_t>(d - 1)]) {
            return d;
        }
    }
    return 0;
}

id<MTLTexture> MetalRenderBackendImpl::targetTexture(int isolatedDepth) const noexcept {
    return isolatedDepth == 0 ? final_[static_cast<std::size_t>(finalCurrent_)]
                              : groupLevels_[static_cast<std::size_t>(isolatedDepth - 1)];
}

id<MTLTexture> MetalRenderBackendImpl::ensureGroupLevel(int depth) {
    if (depth < 1 || depth > static_cast<int>(groupLevels_.size())) {
        return nil;
    }
    const auto index = static_cast<std::size_t>(depth - 1);
    if (groupLevels_[index] == nil) {
        groupLevels_[index] = makeTexture(MTLPixelFormatRGBA8Unorm, kTileSize, kTileSize,
                                          MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
    }
    return groupLevels_[index];
}

// Source du calque actif et masque de tuile : pris à l'entrée d'une tuile groupée, un échec se voit alors (repli).
bool MetalRenderBackendImpl::ensureGroupWork() {
    if (activeSrc_ == nil) {
        activeSrc_ = makeTexture(MTLPixelFormatRGBA8Unorm, kTileSize, kTileSize,
                                 MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
    }
    if (groupMask_ == nil) {
        groupMask_ = makeTexture(MTLPixelFormatR8Unorm, kTileSize, kTileSize, MTLTextureUsageShaderRead);
    }
    return activeSrc_ != nil && groupMask_ != nil;
}

bool MetalRenderBackendImpl::uploadGroupMask(const std::uint8_t* maskTile) {
    if (maskTile == nullptr || !ensureGroupWork()) {
        return false;
    }
    const std::size_t bytes = static_cast<std::size_t>(kTileSize) * static_cast<std::size_t>(kTileSize);
    const Staged s = stage(bytes);
    if (s.ptr == nullptr) {
        return false;
    }
    std::memcpy(s.ptr, maskTile, bytes);
    uploadRegion(s, 0, 1, groupMask_, 0, 0, kTileSize, kTileSize);
    return true;
}

void MetalRenderBackendImpl::freeGroupLevels(int fromDepth) {
    for (int d = std::max(1, fromDepth); d <= static_cast<int>(groupLevels_.size()); ++d) {
        groupLevels_[static_cast<std::size_t>(d - 1)] = nil;
        groupPass_[static_cast<std::size_t>(d - 1)] = false;
    }
}

void MetalRenderBackendImpl::blendIntoTarget(const TileRect& t, id<MTLTexture> srcTex, bool hasClip,
                                             id<MTLTexture> maskTex, float opacity, BlendMode mode) {
    const int iso = topIsolated();
    if (iso == 0) {
        const int next = 1 - finalCurrent_;
        blendCore(t, srcTex, hasClip, maskTex, opacity, mode, final_[static_cast<std::size_t>(finalCurrent_)],
                  final_[static_cast<std::size_t>(next)], 0, 0);
        finalCurrent_ = next;
    } else {
        blendCore(t, srcTex, hasClip, maskTex, opacity, mode, nil, groupLevels_[static_cast<std::size_t>(iso - 1)],
                  0, 0);
    }
}

void MetalRenderBackendImpl::setMaxGroupDepth(int depth) {
    maxGroupDepth_ = std::clamp(depth, 1, static_cast<int>(groupLevels_.size()));
    if (groupDepth_ > maxGroupDepth_) {
        groupDepth_ = 0;
        groupedActive_ = false;
    }
    freeGroupLevels(maxGroupDepth_ + 1);
}

int MetalRenderBackendImpl::finalGroupBufferBytes() const {
    int bytes = 0;
    for (id<MTLTexture> level : groupLevels_) {
        if (level != nil) {
            bytes += static_cast<int>(kTileBytes);
        }
    }
    if (activeSrc_ != nil) {
        bytes += static_cast<int>(kTileBytes);
    }
    if (groupMask_ != nil) {
        bytes += kTileSize * kTileSize;
    }
    return bytes;
}

void MetalRenderBackendImpl::releaseGroupBuffers() {
    groupDepth_ = 0;
    groupedActive_ = false;
    freeGroupLevels(1);
    activeSrc_ = nil;
    groupMask_ = nil;
}

bool MetalRenderBackendImpl::finalTileBeginGrouped(int tx, int ty, bool clearBase) {
    if (!ready_ || !caps_.groupedFinalReady) {
        return false;
    }
    groupDepth_ = 0;
    groupedActive_ = false;
    finalTx_ = tx;
    finalTy_ = ty;
    const TileRect t = tileRect(tx, ty);
    if (t.rect.empty()) {
        return false;
    }
    @autoreleasepool {
        if (!ensureGroupWork()) {
            return false;
        }
        dispatchFinalBegin(clearBase ? 3 : 1, final_[static_cast<std::size_t>(finalCurrent_)], t);
    }
    groupedActive_ = true;
    return true;
}

bool MetalRenderBackendImpl::finalGroupPush() {
    if (!ready_ || !groupedActive_ || groupDepth_ >= maxGroupDepth_) {
        return false;
    }
    @autoreleasepool {
        const int depth = groupDepth_ + 1;
        id<MTLTexture> level = ensureGroupLevel(depth);
        if (level == nil) {
            return false;
        }
        clearRegion(level, CanvasRect{0, 0, kTileSize, kTileSize}, kTileChannels);
        groupPass_[static_cast<std::size_t>(depth - 1)] = false;
        groupDepth_ = depth;
    }
    return true;
}

bool MetalRenderBackendImpl::finalGroupPushPassThrough() {
    if (!ready_ || !groupedActive_ || groupDepth_ >= maxGroupDepth_) {
        return false;
    }
    const TileRect t = tileRect(finalTx_, finalTy_);
    if (t.rect.empty()) {
        return false;
    }
    @autoreleasepool {
        const int depth = groupDepth_ + 1;
        id<MTLTexture> level = ensureGroupLevel(depth);
        if (level == nil) {
            return false;
        }
        // S = copie du niveau courant ; la cible ne change pas, les enfants dessinent dessus.
        copyRegion(targetTexture(topIsolated()), 0, 0, level, 0, 0, t.w, t.h);
        groupPass_[static_cast<std::size_t>(depth - 1)] = true;
        groupDepth_ = depth;
    }
    return true;
}

void MetalRenderBackendImpl::finalApplyActive() {
    if (!ready_ || !groupedActive_ || activeSrc_ == nil) {
        return;
    }
    const TileRect t = tileRect(finalTx_, finalTy_);
    if (t.rect.empty()) {
        return;
    }
    @autoreleasepool {
        // Source du calque actif (+ masque humide, cible Masque, écrêtage, opacité) dans une tuile, puis fusion avec son mode.
        dispatchFinalBegin(2, activeSrc_, t);
        blendIntoTarget(t, activeSrc_, false, nil, 1.0f, activeBlendMode_);
    }
}

void MetalRenderBackendImpl::finalGroupPop(float opacity, BlendMode mode, const std::uint8_t* clipBase,
                                           const std::uint8_t* maskTile) {
    if (!ready_ || !groupedActive_ || groupDepth_ <= 0 || groupPass_[static_cast<std::size_t>(groupDepth_ - 1)]) {
        return;
    }
    const int depth = groupDepth_;
    groupDepth_ = depth - 1;   // la cible redevient celle du dessous
    const std::uint8_t opByte = pixel_math::floatToByte(std::clamp(opacity, 0.0f, 1.0f));
    const TileRect t = tileRect(finalTx_, finalTy_);
    if (opByte == 0 || t.rect.empty()) {
        return;
    }
    @autoreleasepool {
        const bool hasMask = uploadGroupMask(maskTile);
        const bool hasClip = (clipBase != nullptr);
        if (hasClip) {
            const std::size_t pixelCount = static_cast<std::size_t>(t.w) * static_cast<std::size_t>(t.h);
            const Staged s = stage(pixelCount);
            if (s.ptr == nullptr) {
                return;
            }
            packTileAlpha(clipBase, t.localX, t.localY, t.w, t.h, s.ptr);
            uploadRegion(s, 0, 1, workClip_, 0, 0, t.w, t.h);
        }
        blendIntoTarget(t, groupLevels_[static_cast<std::size_t>(depth - 1)], hasClip, hasMask ? groupMask_ : nil,
                        static_cast<float>(opByte) / 255.0f, mode);
    }
}

void MetalRenderBackendImpl::finalGroupPopPassThrough(float opacity, const std::uint8_t* maskTile) {
    if (!ready_ || !groupedActive_ || groupDepth_ <= 0 || !groupPass_[static_cast<std::size_t>(groupDepth_ - 1)] ||
        groupPassPso_ == nil) {
        return;
    }
    const int depth = groupDepth_;
    groupDepth_ = depth - 1;   // la cible n'a jamais changé : c'est celle du niveau isolé le plus proche
    const TileRect t = tileRect(finalTx_, finalTy_);
    if (t.rect.empty()) {
        return;
    }
    @autoreleasepool {
        const bool hasMask = uploadGroupMask(maskTile);
        EsqPassUniforms u{};
        u.size = simd_make_int2(t.w, t.h);
        u.opacity = static_cast<float>(pixel_math::floatToByte(std::clamp(opacity, 0.0f, 1.0f))) / 255.0f;
        u.hasMask = hasMask ? 1 : 0;

        const int iso = topIsolated();
        id<MTLTexture> accTex = nil;
        id<MTLTexture> outTex = nil;
        int next = finalCurrent_;
        if (iso == 0) {
            next = 1 - finalCurrent_;
            accTex = final_[static_cast<std::size_t>(finalCurrent_)];
            outTex = final_[static_cast<std::size_t>(next)];
        } else {
            outTex = groupLevels_[static_cast<std::size_t>(iso - 1)];
            copyRegion(outTex, 0, 0, workDst_, 0, 0, t.w, t.h);
            accTex = workDst_;
        }
        id<MTLComputeCommandEncoder> enc = computeEncoder();
        [enc setTexture:accTex atIndex:0];
        [enc setTexture:groupLevels_[static_cast<std::size_t>(depth - 1)] atIndex:1];
        [enc setTexture:(hasMask ? groupMask_ : dummy_) atIndex:2];
        [enc setTexture:outTex atIndex:3];
        [enc setBytes:&u length:sizeof(u) atIndex:0];
        dispatch(enc, groupPassPso_, t.w, t.h);
        finalCurrent_ = next;
    }
}

// ------------------------------------------------------------------------------------------------
// Cible d'édition Masque (évolution 19, §4.3)
// ------------------------------------------------------------------------------------------------

bool MetalRenderBackendImpl::setActiveTarget(ActiveTarget target) {
    if (target == ActiveTarget::Pixels) {
        maskedLayer_ = nil;
        activeTarget_ = ActiveTarget::Pixels;
        return true;
    }
    if (!ready_ || finalBeginPso_ == nil) {
        return false;
    }
    @autoreleasepool {
        if (maskedLayer_ == nil) {
            maskedLayer_ = makeTexture(MTLPixelFormatRGBA8Unorm, canvasW_, canvasH_,
                                       MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
            if (maskedLayer_ == nil) {
                return false;
            }
            clearTexture(maskedLayer_);
        }
    }
    activeTarget_ = ActiveTarget::Mask;
    return true;
}

bool MetalRenderBackendImpl::uploadMaskedLayerTile(int tx, int ty, const std::uint8_t* pixels) {
    if (!ready_ || activeTarget_ != ActiveTarget::Mask || maskedLayer_ == nil) {
        return false;
    }
    const TileRect t = tileRect(tx, ty);
    if (t.rect.empty()) {
        return true;
    }
    @autoreleasepool {
        if (pixels == nullptr) {
            clearRegion(maskedLayer_, t.rect, kTileChannels);
            return true;
        }
        const Staged s = stage(static_cast<std::size_t>(t.w) * static_cast<std::size_t>(t.h) * kTileChannels);
        if (s.ptr == nullptr) {
            return false;
        }
        packTileRows(pixels, t.localX, t.localY, t.w, t.h, kTileChannels, s.ptr);
        uploadRegion(s, 0, kTileChannels, maskedLayer_, t.rect.x0, t.rect.y0, t.w, t.h);
    }
    return true;
}

// ------------------------------------------------------------------------------------------------
// Aperçu de transformation, sélection, voile
// ------------------------------------------------------------------------------------------------

bool MetalRenderBackendImpl::liftedBegin(int originX, int originY, int texW, int texH, int texel) {
    if (!ready_ || texW <= 0 || texH <= 0 || texel <= 0 || texW > caps_.maxTextureSize ||
        texH > caps_.maxTextureSize) {
        return false;
    }
    @autoreleasepool {
        lift_ = makeTexture(MTLPixelFormatRGBA8Unorm, texW, texH, MTLTextureUsageShaderRead);
    }
    liftW_ = texW;
    liftH_ = texH;
    liftOriginX_ = originX;
    liftOriginY_ = originY;
    liftTexel_ = texel;
    liftDrawn_ = false;
    return lift_ != nil;
}

void MetalRenderBackendImpl::liftedUploadRect(int x, int y, int w, int h, const std::uint8_t* rgba) {
    if (lift_ == nil || rgba == nullptr || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > liftW_ || y + h > liftH_) {
        return;
    }
    @autoreleasepool {
        const std::size_t bytes = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * kTileChannels;
        const Staged s = stage(bytes);
        if (s.ptr == nullptr) {
            return;
        }
        std::memcpy(s.ptr, rgba, bytes);
        uploadRegion(s, 0, kTileChannels, lift_, x, y, w, h);
    }
}

void MetalRenderBackendImpl::liftedSetTransform(const float m[6]) {
    if (lift_ == nil || m == nullptr) {
        return;
    }
    const double a = m[0], b = m[1], c = m[2], d = m[3], tx = m[4], ty = m[5];
    const double det = a * d - b * c;
    if (!std::isfinite(det) || std::abs(det) < 1e-12) {
        liftDrawn_ = false;
        return;
    }
    const double ia = d / det, ib = -b / det, ic = -c / det, id_ = a / det;
    liftInv_[0] = static_cast<float>(ia);
    liftInv_[1] = static_cast<float>(ib);
    liftInv_[2] = static_cast<float>(ic);
    liftInv_[3] = static_cast<float>(id_);
    liftInv_[4] = static_cast<float>(-(ia * tx + ic * ty));
    liftInv_[5] = static_cast<float>(-(ib * tx + id_ * ty));
    liftDrawn_ = true;
}

void MetalRenderBackendImpl::liftedEnd() {
    lift_ = nil;
    liftDrawn_ = false;
}

void MetalRenderBackendImpl::setSelectionActive(bool active) {
    if (!ready_) {
        return;
    }
    if (active && sel_ == nil) {
        // Tuiles jamais fournies = couverture 0 : la texture démarre vide.
        @autoreleasepool {
            sel_ = makeTexture(MTLPixelFormatR8Unorm, canvasW_, canvasH_,
                               MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
            if (sel_ == nil) {
                selActive_ = false;
                return;
            }
            clearTexture(sel_);
        }
    }
    selActive_ = active;
}

void MetalRenderBackendImpl::uploadMaskTile(id<MTLTexture> tex, int tx, int ty, const std::uint8_t* cov) {
    const TileRect t = tileRect(tx, ty);
    if (t.rect.empty()) {
        return;
    }
    @autoreleasepool {
        if (cov == nullptr) {
            clearRegion(tex, t.rect, 1);
            return;
        }
        const Staged s = stage(static_cast<std::size_t>(t.w) * static_cast<std::size_t>(t.h));
        if (s.ptr == nullptr) {
            return;
        }
        packTileRows(cov, t.localX, t.localY, t.w, t.h, 1, s.ptr);
        uploadRegion(s, 0, 1, tex, t.rect.x0, t.rect.y0, t.w, t.h);
    }
}

void MetalRenderBackendImpl::setSelectionTile(int tx, int ty, const std::uint8_t* cov) {
    if (!ready_ || !selectionOn()) {
        return;
    }
    uploadMaskTile(sel_, tx, ty, cov);
}

void MetalRenderBackendImpl::setSelectionVeil(float alpha) {
    if (!ready_) {
        return;
    }
    if (!(alpha > 0.0f)) { // inclut NaN
        veil_ = nil;
        veilAlpha_ = 0.0f;
        veilXform_ = false;
        return;
    }
    if (veil_ == nil) {
        // Tuiles jamais fournies = couverture 0 : tout est voilé tant que le moteur n'a rien envoyé.
        @autoreleasepool {
            veil_ = makeTexture(MTLPixelFormatR8Unorm, canvasW_, canvasH_,
                                MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
            if (veil_ == nil) {
                veilAlpha_ = 0.0f;
                return;
            }
            clearTexture(veil_);
        }
    }
    veilAlpha_ = std::min(alpha, 1.0f);
}

void MetalRenderBackendImpl::setVeilTile(int tx, int ty, const std::uint8_t* cov) {
    if (!ready_ || veil_ == nil) {
        return;
    }
    uploadMaskTile(veil_, tx, ty, cov);
}

void MetalRenderBackendImpl::setVeilTransform(const float m[6]) {
    if (m == nullptr) {
        veilXform_ = false;
        return;
    }
    const double a = m[0], b = m[1], c = m[2], d = m[3], tx = m[4], ty = m[5];
    const double det = a * d - b * c;
    if (!std::isfinite(det) || std::abs(det) < 1e-12) {
        // Matrice non inversible : le contenu est masqué, donc rien n'est « dans » la sélection.
        veilInv_[0] = veilInv_[1] = veilInv_[2] = veilInv_[3] = 0.0f;
        veilInv_[4] = veilInv_[5] = -1.0e6f;
        veilXform_ = true;
        return;
    }
    const double ia = d / det, ib = -b / det, ic = -c / det, id_ = a / det;
    veilInv_[0] = static_cast<float>(ia);
    veilInv_[1] = static_cast<float>(ib);
    veilInv_[2] = static_cast<float>(ic);
    veilInv_[3] = static_cast<float>(id_);
    veilInv_[4] = static_cast<float>(-(ia * tx + ic * ty));
    veilInv_[5] = static_cast<float>(-(ib * tx + id_ * ty));
    veilXform_ = true;
}

// ------------------------------------------------------------------------------------------------
// Affichage
// ------------------------------------------------------------------------------------------------

void MetalRenderBackendImpl::setPresentOptions(const PresentOptions& options) {
    options_ = options;
}

void MetalRenderBackendImpl::present(const float view[9], const CanvasRect& dirty,
                                     const Dab* screenOnlyDabs, int nScreenOnly) {
    if (!ready_) {
        return;
    }
    const int screenW = layer_ != nil ? static_cast<int>(layer_.drawableSize.width) : requestedSurfaceW_;
    const int screenH = layer_ != nil ? static_cast<int>(layer_.drawableSize.height) : requestedSurfaceH_;
    if (screenW <= 0 || screenH <= 0) {
        return;
    }

    const float identity[9] = {1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    const float* viewRow = (view != nullptr) ? view : identity;
    float invViewRow[9]{};
    if (!invertMat3f(viewRow, invViewRow)) {
        return;
    }

    @autoreleasepool {
        if (surface_ == nil || static_cast<int>(surface_.width) != screenW ||
            static_cast<int>(surface_.height) != screenH) {
            surface_ = makeTexture(MTLPixelFormatRGBA8Unorm, screenW, screenH,
                                   MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
            surfaceValid_ = false;
            if (surface_ == nil) {
                return;
            }
        }

        const bool partial = !dirty.empty() && surfaceValid_;
        // Motif raccordable : la feuille et ses voisines, chacune avec son rectangle sale. Sans motif, une seule.
        const MosaicCopies mosaic = mosaicCopies(tileableMode_, canvasW_, canvasH_);
        std::array<std::array<float, 9>, 9> copyView{};
        std::array<MTLScissorRect, 9> sheetBox{};
        std::array<MTLScissorRect, 9> dirtyBox{};
        const auto screenBox = [screenW, screenH](const float* m, float left, float top, float right,
                                                  float bottom) {
            const float xs[2] = {left, right};
            const float ys[2] = {top, bottom};
            float minX = 0.0f, maxX = 0.0f, minY = 0.0f, maxY = 0.0f;
            for (int iy = 0; iy < 2; ++iy) {
                for (int ix = 0; ix < 2; ++ix) {
                    float px = 0.0f, py = 0.0f;
                    transformPoint2D(m, xs[ix], ys[iy], px, py);
                    if (ix == 0 && iy == 0) {
                        minX = maxX = px;
                        minY = maxY = py;
                    } else {
                        minX = std::min(minX, px);
                        maxX = std::max(maxX, px);
                        minY = std::min(minY, py);
                        maxY = std::max(maxY, py);
                    }
                }
            }
            // Marge de 2 px : évite une frange de filtrage au bord d'une zone effacée (clearWet).
            const int x0 = std::max(0, static_cast<int>(std::floor(minX)) - 2);
            const int y0 = std::max(0, static_cast<int>(std::floor(minY)) - 2);
            const int x1 = std::min(screenW, static_cast<int>(std::ceil(maxX)) + 2);
            const int y1 = std::min(screenH, static_cast<int>(std::ceil(maxY)) + 2);
            return MTLScissorRect{static_cast<NSUInteger>(x0), static_cast<NSUInteger>(y0),
                                  static_cast<NSUInteger>(std::max(0, x1 - x0)),
                                  static_cast<NSUInteger>(std::max(0, y1 - y0))};
        };
        const auto empty = [](const MTLScissorRect& r) { return r.width == 0 || r.height == 0; };
        const auto overlaps = [](const MTLScissorRect& a, const MTLScissorRect& b) {
            return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
        };
        bool anyBox = false;
        for (int c = 0; c < mosaic.count; ++c) {
            const auto k = static_cast<std::size_t>(c);
            const auto [dx, dy] = mosaic.offsets[k];
            mosaicView(viewRow, dx, dy, copyView[k].data());
            sheetBox[k] = screenBox(copyView[k].data(), 0.0f, 0.0f, static_cast<float>(canvasW_),
                                    static_cast<float>(canvasH_));
            dirtyBox[k] = partial
                              ? screenBox(copyView[k].data(), static_cast<float>(dirty.x0),
                                          static_cast<float>(dirty.y0), static_cast<float>(dirty.x1),
                                          static_cast<float>(dirty.y1))
                              : MTLScissorRect{0, 0, static_cast<NSUInteger>(screenW),
                                               static_cast<NSUInteger>(screenH)};
            anyBox = anyBox || !empty(dirtyBox[k]);
        }
        if (!anyBox) {
            return;
        }
        const int regions = partial ? mosaic.count : 1;

        float wsColor[3]{};
        unpackColorRgb(options_.workspaceColor, wsColor);
        if (options_.grayscale) {
            const float lum = 0.2126f * wsColor[0] + 0.7152f * wsColor[1] + 0.0722f * wsColor[2];
            wsColor[0] = wsColor[1] = wsColor[2] = lum;
        }

        float paperColor[3]{};
        float strokeColor[3]{};
        unpackColorRgb(options_.paperColor, paperColor);
        unpackColorRgb(style_.rgba, strokeColor);
        const float screenStrokeOpacity = std::clamp(style_.opacity, 0.0f, 1.0f) * activeOpacity_;
        const bool drawDabs = screenOnlyDabs != nullptr && nScreenOnly > 0 &&
                              pixel_math::floatToByte(screenStrokeOpacity) > 0 &&
                              !(style_.erase && style_.alphaLock);
        id<MTLTexture> tipTex = drawDabs ? bitmapTipTexture(bitmapTipId_) : nil;
        Staged dabs;
        int drawDabCount = nScreenOnly;
        if (drawDabs) {
            const Dab* srcDabs = screenOnlyDabs;
            if (tileableMode_ != 0) {
                expandTileableDabs(screenOnlyDabs, nScreenOnly, 0u, wrappedDabsScratch_, wrappedIndicesScratch_);
                srcDabs = wrappedDabsScratch_.data();
                drawDabCount = static_cast<int>(wrappedDabsScratch_.size());
            }
            if (drawDabCount > 0) {
                const std::size_t bytes = static_cast<std::size_t>(drawDabCount) * sizeof(Dab);
                dabs = stage(bytes);
                if (dabs.ptr != nullptr) {
                    std::memcpy(dabs.ptr, srcDabs, bytes);
                }
            }
        }

        EsqViewUniforms vu{};
        vu.view.columns[0] = simd_make_float3(viewRow[0], viewRow[3], viewRow[6]);
        vu.view.columns[1] = simd_make_float3(viewRow[1], viewRow[4], viewRow[7]);
        vu.view.columns[2] = simd_make_float3(viewRow[2], viewRow[5], viewRow[8]);
        vu.canvasSize = simd_make_float2(static_cast<float>(canvasW_), static_cast<float>(canvasH_));
        vu.viewportSize = simd_make_float2(static_cast<float>(screenW), static_cast<float>(screenH));

        const float zoom = computeViewZoom(viewRow, canvasW_, canvasH_);
        const bool exactPixels = zoom >= 1.0f - 1e-4f;
        const bool drawVeil = (veil_ != nil && veilAlpha_ > 0.0f);
        const bool drawLift = (lift_ != nil && liftDrawn_);

        EsqPresentUniforms u{};
        u.stroke = strokeUniforms();
        u.paperColor = simd_make_float4(paperColor[0], paperColor[1], paperColor[2], 1.0f);
        u.gridColor = simd_make_float4(static_cast<float>((options_.gridColor >> 16) & 0xFFu) / 255.0f,
                                       static_cast<float>((options_.gridColor >> 8) & 0xFFu) / 255.0f,
                                       static_cast<float>(options_.gridColor & 0xFFu) / 255.0f,
                                       static_cast<float>((options_.gridColor >> 24) & 0xFFu) / 255.0f);
        u.view2x2 = simd_make_float4(viewRow[0], viewRow[1], viewRow[3], viewRow[4]);
        u.invView2x2 = simd_make_float4(invViewRow[0], invViewRow[1], invViewRow[3], invViewRow[4]);
        u.liftInv = simd_make_float4(liftInv_[0], liftInv_[1], liftInv_[2], liftInv_[3]);
        u.veilInv = simd_make_float4(veilInv_[0], veilInv_[1], veilInv_[2], veilInv_[3]);
        u.liftInvT = simd_make_float2(liftInv_[4], liftInv_[5]);
        u.veilInvT = simd_make_float2(veilInv_[4], veilInv_[5]);
        u.liftOrigin = simd_make_float2(static_cast<float>(liftOriginX_), static_cast<float>(liftOriginY_));
        u.liftTexSize = simd_make_float2(static_cast<float>(liftW_), static_cast<float>(liftH_));
        u.canvasSize = vu.canvasSize;
        u.paperGrain = std::max(0.0f, options_.paperGrain);
        u.activeOpacity = activeOpacity_;
        u.gridSpacing = options_.gridSpacing;
        u.liftTexel = static_cast<float>(liftTexel_);
        u.veilAlpha = veilAlpha_;
        u.activeClipped = activeClipped_ ? 1 : 0;
        u.hasClipBase = clipBase_ != nil ? 1 : 0;
        u.finalMode = finalMode_ ? 1 : 0;
        u.activeBlendMode = static_cast<int>(activeBlendMode_);
        u.grayscale = options_.grayscale ? 1 : 0;
        u.negative = options_.negative ? 1 : 0;
        u.gridType = static_cast<int>(options_.grid);
        u.hasSel = selectionOn() ? 1 : 0;
        u.hasLift = drawLift ? 1 : 0;
        u.veilMode = drawVeil ? (veilXform_ ? 3 : (exactPixels ? 1 : 2)) : 0;
        const bool presentMaskTarget = (activeTarget_ == ActiveTarget::Mask && maskedLayer_ != nil);
        u.maskTarget = presentMaskTarget ? 1 : 0;

        id<MTLSamplerState> canvasSampler = exactPixels ? nearestSampler_ : linearSampler_;

        endEncoding();
        passDesc_.colorAttachments[0].texture = surface_;
        passDesc_.colorAttachments[0].loadAction = partial ? MTLLoadActionLoad : MTLLoadActionClear;
        passDesc_.colorAttachments[0].storeAction = MTLStoreActionStore;
        passDesc_.colorAttachments[0].clearColor = MTLClearColorMake(wsColor[0], wsColor[1], wsColor[2], 1.0);
        id<MTLRenderCommandEncoder> enc = [commandBuffer() renderCommandEncoderWithDescriptor:passDesc_];

        // 1. Fond de l'espace de travail (déjà posé par l'effacement quand toute la surface est recomposée). Tous les
        //    fonds avant la première feuille : deux régions voisines peuvent se recouvrir.
        if (partial) {
            const simd_float4 fill = simd_make_float4(wsColor[0], wsColor[1], wsColor[2], 1.0f);
            [enc setRenderPipelineState:fillPso_];
            [enc setFragmentBytes:&fill length:sizeof(fill) atIndex:0];
            for (int r = 0; r < regions; ++r) {
                const MTLScissorRect region = dirtyBox[static_cast<std::size_t>(r)];
                if (!empty(region)) {
                    [enc setScissorRect:region];
                    [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                }
            }
        }

        const auto setCopyView = [&](std::size_t k, NSUInteger index) {
            const float* m = copyView[k].data();
            vu.view.columns[0] = simd_make_float3(m[0], m[3], m[6]);
            vu.view.columns[1] = simd_make_float3(m[1], m[4], m[7]);
            vu.view.columns[2] = simd_make_float3(m[2], m[5], m[8]);
            [enc setVertexBytes:&vu length:sizeof(vu) atIndex:index];
        };

        // 2. Feuille papier + below + active (+ wet, écrêtage) + above (ou above seul en mode final) + grille.
        [enc setRenderPipelineState:presentCanvasPso_];
        [enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
        [enc setFragmentSamplerState:canvasSampler atIndex:0];
        [enc setFragmentTexture:below_ atIndex:0];
        [enc setFragmentTexture:active_ atIndex:1];
        [enc setFragmentTexture:wet_ atIndex:2];
        [enc setFragmentTexture:above_ atIndex:3];
        [enc setFragmentTexture:paper_ atIndex:4];
        [enc setFragmentTexture:(clipBase_ != nil ? clipBase_ : dummy_) atIndex:5];
        [enc setFragmentTexture:(drawLift ? lift_ : dummy_) atIndex:6];
        [enc setFragmentTexture:(selectionOn() ? sel_ : dummy_) atIndex:7];
        [enc setFragmentTexture:(drawVeil ? veil_ : dummy_) atIndex:8];
        [enc setFragmentTexture:(presentMaskTarget ? maskedLayer_ : dummy_) atIndex:9];
        const EsqLive live = liveUniforms();
        [enc setFragmentTexture:(live.useWetCol != 0 ? wetCol_ : dummy_) atIndex:10];
        [enc setFragmentTexture:(live.useClone != 0 ? cloneTex_ : dummy_) atIndex:11];
        [enc setFragmentBytes:&live length:sizeof(live) atIndex:1];
        for (int r = 0; r < regions; ++r) {
            const MTLScissorRect region = dirtyBox[static_cast<std::size_t>(r)];
            if (empty(region)) {
                continue;
            }
            [enc setScissorRect:region];
            for (int c = 0; c < mosaic.count; ++c) {
                const auto k = static_cast<std::size_t>(c);
                if (mosaic.count > 1 && !overlaps(region, sheetBox[k])) {
                    continue;
                }
                setCopyView(k, 0);
                [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
            }
        }

        // 3. Tampons provisoires/prédits à l'écran uniquement (sans toucher wet ni active).
        if (drawDabs && dabs.ptr != nullptr && drawDabCount > 0) {
            EsqDabUniforms du{};
            const float* color = style_.erase ? paperColor : strokeColor;
            du.color = simd_make_float4(color[0], color[1], color[2], 1.0f);
            du.canvasSize = vu.canvasSize;
            du.hardness = style_.hardness;
            const bool lift = style_.erase && style_.grainLift;
            du.opacity = lift ? std::clamp(style_.opacity, 0.0f, 1.0f) : screenStrokeOpacity;
            du.grainLift = lift ? activeOpacity_ : -1.0f;
            du.grainStrength = std::max(0.0f, style_.grainStrength);
            du.contourNoise = contourNoise_;
            du.dualTipScale = dualTipScale_;
            du.dualTipStrength = dualTipStrength_;
            du.dualGrain = dualGrain_;
            du.dualGrainScale = dualGrainScale_;
            du.dualTipShape = dualTipShape_;
            du.bitmapTipOn = (tipTex != nil) ? 1 : 0;
            du.strokeSeed16 = static_cast<unsigned int>(strokeSeed_ & 0xFFFFu);
            du.hasSel = selectionOn() ? 1 : 0;
            du.activeClipped = activeClipped_ ? 1 : 0;
            du.hasClipBase = clipBase_ != nil ? 1 : 0;
            du.grayscale = options_.grayscale ? 1 : 0;
            du.negative = options_.negative ? 1 : 0;

            [enc setRenderPipelineState:presentDabsPso_];
            [enc setVertexBuffer:dabs.buffer offset:dabs.offset atIndex:0];
            [enc setFragmentBytes:&du length:sizeof(du) atIndex:0];
            [enc setFragmentSamplerState:canvasSampler atIndex:0];
            [enc setFragmentTexture:paper_ atIndex:0];
            [enc setFragmentTexture:(clipBase_ != nil ? clipBase_ : dummy_) atIndex:1];
            [enc setFragmentTexture:(selectionOn() ? sel_ : dummy_) atIndex:2];
            [enc setFragmentTexture:(tipTex != nil ? tipTex : dummy_) atIndex:3];
            // Une passe par feuille, limitée à sa région : chaque pixel d'une feuille ne les mélange qu'une fois.
            for (int c = 0; c < mosaic.count; ++c) {
                const auto k = static_cast<std::size_t>(c);
                const MTLScissorRect region = dirtyBox[k];
                if (empty(region) || (mosaic.count > 1 && !overlaps(region, sheetBox[k]))) {
                    continue;
                }
                [enc setScissorRect:region];
                setCopyView(k, 1);
                [enc drawPrimitives:MTLPrimitiveTypeTriangleStrip
                        vertexStart:0
                        vertexCount:4
                      instanceCount:static_cast<NSUInteger>(drawDabCount)];
            }
        }
        [enc endEncoding];
        surfaceValid_ = true;

        // Le drawable est pris le plus tard possible : il n'y en a que deux.
        if (layer_ != nil) {
            id<CAMetalDrawable> drawable = [layer_ nextDrawable];
            if (drawable != nil) {
                passDesc_.colorAttachments[0].texture = drawable.texture;
                passDesc_.colorAttachments[0].loadAction = MTLLoadActionDontCare;
                id<MTLRenderCommandEncoder> out = [commandBuffer() renderCommandEncoderWithDescriptor:passDesc_];
                [out setRenderPipelineState:blitDrawablePso_];
                [out setFragmentTexture:surface_ atIndex:0];
                [out drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                [out endEncoding];
                [commandBuffer() presentDrawable:drawable];
            }
        }
        passDesc_.colorAttachments[0].texture = nil;
        commit();
    }
}

} // namespace

std::unique_ptr<MetalRenderBackend> createMetalRenderBackend(void* mtlDevice) {
    id<MTLDevice> device = mtlDevice != nullptr ? (__bridge id<MTLDevice>)mtlDevice : MTLCreateSystemDefaultDevice();
    if (device == nil) {
        return nullptr;
    }
    auto backend = std::make_unique<MetalRenderBackendImpl>(device);
    if (!backend->valid()) {
        return nullptr;
    }
    return backend;
}

} // namespace esquisse

extern "C" {

void* es_metal_backend_create(void* ca_metal_layer) {
    auto backend = esquisse::createMetalRenderBackend(nullptr);
    if (!backend) {
        return nullptr;
    }
    backend->setLayer(ca_metal_layer);
    // es_engine_create attend le pointeur de la classe de base.
    return static_cast<esquisse::RenderBackend*>(backend.release());
}

void es_metal_backend_destroy(void* backend) {
    delete static_cast<esquisse::RenderBackend*>(backend);
}

void es_metal_backend_release_memory(void* backend) {
    if (backend != nullptr) {
        static_cast<esquisse::MetalRenderBackend*>(static_cast<esquisse::RenderBackend*>(backend))->releaseMemory();
    }
}

} // extern "C"
