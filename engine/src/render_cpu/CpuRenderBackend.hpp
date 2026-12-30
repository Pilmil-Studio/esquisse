#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "core/RenderBackend.hpp"
#include "render_cpu/PixelMath.hpp"

namespace esquisse {

/**
 * Rendu CPU de référence implémentant RenderBackend.
 * Sert aux tests hôtes du moteur et de référence de pixels pour le rendu GLES.
 *
 * Conventions :
 * - below_, active_, above_ et screen_ sont en RGBA8 prémultiplié, origine en haut à gauche ;
 * - wet_ est un masque 16 bits pleine toile (en 8 bits, l'accumulation plafonnait sous l'opacité aux faibles flows) ;
 * - le grain ancré au trait (GrainAnchor::Stroke) est volontairement ignoré ici, celui ancré à la toile est appliqué.
 */
class CpuRenderBackend final : public RenderBackend {
public:
    CpuRenderBackend() = default;
    ~CpuRenderBackend() override = default;

    bool init(int canvasW, int canvasH) override;
    void release() override;
    bool ready() const override;

    void uploadActiveTile(int tx, int ty, const std::uint8_t* pixels) override;

    void beginStroke(const StrokeStyle& style) override;
    void stampWet(const Dab* dabs, int n) override;
    void clearWet(const CanvasRect& r) override;
    void restartStrokeDabCounter() noexcept override { strokeDabCounter_ = 0; }
    void commitWet(const CanvasRect& r) override;

    ReadbackTicket requestReadback(int tx, int ty) override;
    bool pollReadback(ReadbackTicket t, std::uint8_t* out) override;
    void flushReadbacks() override;

    void beginComposite(Composite which) override;
    void compositeTile(Composite which, int tx, int ty, const std::uint8_t* pixels,
                       float opacity, BlendMode mode, const std::uint8_t* clipBase) override;
    void endComposite(Composite which) override;

    void setActiveOpacity(float opacity) override;
    void setActiveClipped(bool clipped) override;
    void uploadClipBaseTile(int tx, int ty, const std::uint8_t* pixels) override;

    void setFinalMode(bool enabled) override;
    void setActiveBlendMode(BlendMode mode) override { activeBlendMode_ = mode; }
    void finalTileBegin(int tx, int ty) override;
    void finalTileApply(const std::uint8_t* pixels, float opacity, BlendMode mode,
                        const std::uint8_t* clipBase) override;
    void finalTileEnd() override;

    void stampDirect(const Dab* dabs, int n, const DirectParams& params) override;

    void setSelectionActive(bool active) override;
    void setSelectionTile(int tx, int ty, const std::uint8_t* cov) override;

    void setSelectionVeil(float alpha) override;
    void setVeilTile(int tx, int ty, const std::uint8_t* cov) override;
    void setVeilTransform(const float m[6]) override;

    bool liftedBegin(int originX, int originY, int texW, int texH, int texel) override;
    void liftedUploadRect(int x, int y, int w, int h, const std::uint8_t* rgba) override;
    void liftedSetTransform(const float m[6]) override;
    void liftedEnd() override;

    void setPresentOptions(const PresentOptions& options) override;

    void present(const float view[9], const CanvasRect& dirty,
                 const Dab* screenOnlyDabs, int nScreenOnly) override;

    // --- Dynamique étendue, tampons bitmap, clonage, tuile sans couture, mélange humide (Jalon 4/5) ---
    struct WetTileState {
        std::uint64_t tileKey = 0;
        float wetness = 0.0f;
        std::uint32_t pigmentArgb = 0;
        std::uint64_t lastTouchSeq = 0;
    };

    static constexpr std::size_t kMaxWetTiles = 512;

    bool registerBitmapTip(std::int32_t id, const std::uint8_t* alpha, int w, int h) override;
    void unregisterBitmapTip(std::int32_t id) override;
    void clearBitmapTips() override;

    void setExtendedBrushDynamics(const BrushParams& params, std::uint64_t seed = 0) override;

    void setCloneSource(float srcX, float srcY, int layerId, bool aligned) override;
    void clearCloneSource() override;
    // Pixels de la source (calque désigné ou composite visible, préparés par l'appelant). Dès qu'une tuile est fournie,
    // elles remplacent l'instantané du calque actif ; une tuile non fournie est transparente.
    void setCloneSourceTile(int tx, int ty, const std::uint8_t* pixels) override;
    void clearCloneSourceTiles() override;
    void setCloneActiveBrush(bool active) noexcept override { cloneBrush_ = active; }
    bool cloneOffset(float& x, float& y) const noexcept override {
        x = cloneOffsetX_;
        y = cloneOffsetY_;
        return cloneActive_ && cloneOffsetSet_;
    }
    void setCloneOffset(float x, float y) noexcept override {
        cloneOffsetX_ = x;
        cloneOffsetY_ = y;
        cloneOffsetSet_ = cloneActive_;
    }
    bool hasCloneSource() const noexcept override { return cloneActive_; }
    void stampClone(const Dab* dabs, int n) override;

    void setTileablePreview(bool enabled) noexcept override { tileMode_ = enabled ? 1 : 0; }
    bool tileablePreview() const noexcept override { return tileMode_ != 0; }
    void setTileableMode(int mode) noexcept override { tileMode_ = pixel_math::sanitizeTileMode(mode); }
    int tileableMode() const noexcept override { return tileMode_; }

    void setActiveLayerId(int layerId) noexcept override { activeLayerId_ = layerId; }
    float sampleWetPickup(int layerId, float x, float y, float radius,
                          std::uint32_t* outPickedArgb = nullptr) override;
    void touchWetTile(int layerId, int tx, int ty, float wetness, std::uint32_t pigmentArgb) override;
    void dryWetTiles(float decayFactor) override;
    void clearWetTiles() override;
    std::vector<WetTileState> exportWetTiles() const;
    std::vector<WetTileEntry> exportWetTileEntries() const override;
    void importWetTiles(const std::vector<WetTileState>& tiles);

    // --- Réglages et accès pour les tests -------------------------------------------------------
    void setScreenSize(int w, int h);
    void setReadbackLatency(int n);

    const std::vector<std::uint8_t>& screen() const noexcept { return screen_; }
    const std::vector<std::uint8_t>& below() const noexcept { return below_; }
    const std::vector<std::uint8_t>& active() const noexcept { return active_; }
    const std::vector<std::uint8_t>& above() const noexcept { return above_; }
    const std::vector<std::uint16_t>& wet() const noexcept { return wet_; }
    const PresentOptions& presentOptions() const noexcept { return options_; }
    // Valeur du masque ramenée sur 8 bits, pour les tests.
    std::uint8_t wetByte(std::size_t idx) const noexcept { return pixel_math::wetToByte(wet_[idx]); }

    int canvasWidth() const noexcept { return canvasW_; }
    int canvasHeight() const noexcept { return canvasH_; }
    int screenWidth() const noexcept { return screenW_; }
    int screenHeight() const noexcept { return screenH_; }

private:
    struct PendingReadback {
        std::vector<std::uint8_t> pixels;
        int remainingPolls = 0;
    };

    static std::uint64_t makeWetTileKey(int layerId, int tx, int ty) noexcept;
    void evictOldestWetTileIfNeeded();
    float sampleBitmapTip(std::int32_t id, const Dab& dab, float dx, float dy) const noexcept;
    float computeDabCoverage(const Dab& dab, const pixel_math::DabFrame& frame,
                             float dx, float dy, std::uint32_t dabIdx) const noexcept;
    void sampleClonePixel(float sx, float sy, std::uint8_t out[4]) const noexcept;
    void applyCloneToPixel(std::uint8_t* dstRgba, int x, int y, std::uint16_t wetU16) const noexcept;

    CanvasRect clipToCanvas(const CanvasRect& r) const noexcept;
    bool wrapX() const noexcept { return pixel_math::tileWrapsX(tileMode_); }
    bool wrapY() const noexcept { return pixel_math::tileWrapsY(tileMode_); }
    // Indice de toile d'un indice brut : replié sur un axe raccordé, inchangé sinon.
    int canvasX(int x) const noexcept { return wrapX() ? pixel_math::wrapIndex(x, canvasW_) : x; }
    int canvasY(int y) const noexcept { return wrapY() ? pixel_math::wrapIndex(y, canvasH_) : y; }
    // Rectangle brut d'un tampon, limité à la toile sur les axes non raccordés.
    CanvasRect dabRect(const Dab& dab) const noexcept;
    // Fixe le décalage source - tampon au premier tampon du clonage.
    void latchCloneOffset(const Dab& first) noexcept;
    // Couverture du voile au point de toile (cx, cy). bilinear : aperçu réduit ou transformation en cours.
    float veilCoverage(double cx, double cy, bool bilinear) const noexcept;
    // Contenu soulevé échantillonné en (cx, cy) (coordonnées de toile continues) : RGBA prémultiplié, 0 hors texture.
    bool sampleLifted(double cx, double cy, std::uint8_t out[4]) const noexcept;
    std::vector<std::uint8_t>& compositeBuffer(Composite which) noexcept;
    // argb non nul : couleur du pixel à la place de celle du style (gigue de couleur).
    void applyWetToPixel(std::uint8_t* rgba, int x, int y, std::uint16_t wetU16, const std::uint32_t* argb = nullptr) const noexcept;
    // Applique le trait en cours au pixel (x, y) : clonage, couleur de gigue ou couleur unie. Même calcul à la fusion et
    // à l'affichage, pour que rien ne change au lever.
    void applyStrokeToPixel(std::uint8_t* rgba, int x, int y, std::uint16_t wetU16) const noexcept;
    // Couverture de sélection au pixel (255 si la sélection n'est pas active, 0 si la tuile n'a pas été fournie).
    std::uint8_t selectionCoverage(int x, int y) const noexcept;
    std::uint16_t maskWet(std::uint16_t w, int x, int y) const noexcept;
    void drawScreenOnlyDab(const Dab& dab, const double invView[9], const double view[9],
                           int sx0, int sy0, int sx1, int sy1);
    float samplePaperGrain(double cx, double cy) const noexcept;
    float computeGridCoverage(double cx, double cy, const double view[9],
                              const double invView[9]) const noexcept;

    int canvasW_ = 0;
    int canvasH_ = 0;
    int screenW_ = 0;
    int screenH_ = 0;
    bool ready_ = false;
    bool customScreenSize_ = false;

    std::vector<std::uint8_t> below_;
    std::vector<std::uint8_t> active_;
    std::vector<std::uint8_t> above_;
    std::vector<std::uint16_t> wet_;
    std::vector<std::uint8_t> screen_;
    std::vector<std::uint8_t> paperGrain_;

    // Aperçu de transformation (v3)
    bool liftActive_ = false;
    bool liftDrawn_ = false;          // matrice inversible
    int liftOriginX_ = 0;
    int liftOriginY_ = 0;
    int liftW_ = 0;
    int liftH_ = 0;
    int liftTexel_ = 1;
    double liftInv_[6] = {1, 0, 0, 1, 0, 0};   // a', b', c', d', tx', ty' de M⁻¹
    std::vector<std::uint8_t> lift_;

    std::uint8_t activeOpacity_ = 255;
    bool activeClipped_ = false;
    std::vector<std::uint8_t> clipBaseAlpha_;

    bool finalMode_ = false;
    BlendMode activeBlendMode_ = BlendMode::Normal;
    int finalTx_ = 0;
    int finalTy_ = 0;
    std::vector<std::uint8_t> finalTileBuf_;

    bool hasPrevDirectDab_ = false;
    Dab prevDirectDab_{};

    // Peindre dans la sélection (v3, partie C) : couverture par tuile, indexée par ty × tilesX + tx.
    bool selActive_ = false;
    int selTilesX_ = 0;
    std::unordered_map<int, std::vector<std::uint8_t>> selTiles_;

    // Voile hors sélection (affichage seul) : couverture par tuile, indépendante de selTiles_.
    float veilAlpha_ = 0.0f;
    bool veilXform_ = false;
    double veilInv_[6] = {1, 0, 0, 1, 0, 0};   // a', b', c', d', tx', ty' de M⁻¹
    std::unordered_map<int, std::vector<std::uint8_t>> veilTiles_;

    PresentOptions options_{};
    StrokeStyle style_{};

    // Dynamique étendue & tampons bitmap
    std::unordered_map<std::int32_t, pixel_math::BitmapTip> bitmapTips_;
    std::int32_t bitmapTipId_ = -1;
    float contourNoise_ = 0.0f;
    std::int32_t dualTipShape_ = -1;
    float dualTipScale_ = 1.0f;
    float dualTipStrength_ = 0.0f;
    float dualGrain_ = 0.0f;
    float dualGrainScale_ = 1.0f;
    std::uint64_t strokeSeed_ = 0;
    // Gigue de couleur H/S/L : couleur moyenne pondérée du masque humide, RVB par pixel (alloué seulement avec gigue).
    BrushParams colourJitterParams_{};
    bool colourJitter_ = false;
    std::vector<std::uint8_t> wetRgb_;
    std::uint32_t strokeDabCounter_ = 0;

    // Mélange humide continu par tuile
    int activeLayerId_ = 0;
    std::unordered_map<std::uint64_t, WetTileState> wetTiles_;
    std::uint64_t wetTouchSeq_ = 0;

    // Tampon de clonage
    bool cloneActive_ = false;
    bool cloneBrush_ = true;      // false : la source reste définie mais la brosse du trait ne clone pas
    bool cloneStroke_ = false;    // le trait en cours clone (fixé à beginStroke)
    float cloneSrcX_ = 0.0f;
    float cloneSrcY_ = 0.0f;
    int cloneLayerId_ = -1;
    bool cloneAligned_ = true;
    bool cloneOffsetSet_ = false;
    float cloneOffsetX_ = 0.0f;
    float cloneOffsetY_ = 0.0f;
    std::vector<std::uint8_t> cloneSnapshot_;   // calque actif au début du trait, sans tuiles fournies
    bool cloneTilesProvided_ = false;
    std::unordered_map<int, std::vector<std::uint8_t>> cloneTiles_;

    // Motif raccordable : 0 = non, 1 = X et Y, 2 = X seul, 3 = Y seul
    int tileMode_ = 0;

    int readbackLatency_ = 0;
    ReadbackTicket nextTicket_ = 1;
    std::unordered_map<ReadbackTicket, PendingReadback> pendingReadbacks_;
};

} // namespace esquisse
