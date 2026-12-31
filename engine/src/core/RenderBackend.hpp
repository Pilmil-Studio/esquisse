#pragma once
// Contrat entre le cœur du moteur (engine/src/core) et un rendu (CPU de référence, GLES 3.0, plus tard Metal).
// Référence : docs/architecture.md §2, §6. Ne pas modifier sans mettre à jour ce document.
//
// Conventions :
// - pixels RGBA8, alpha prémultiplié, mélange en espace sRGB (D7) ;
// - coordonnées de toile en pixels, origine en haut à gauche ;
// - tuile = 256×256 pixels (kTileSize), indices (tx, ty) ;
// - toutes les méthodes sont appelées depuis un seul thread (le thread GL sur Android).
#include <cstdint>
#include <vector>

#include "brush/BrushParams.hpp"
#include "doc/doc_state.hpp"

namespace esquisse {

struct CanvasRect {            // rectangle en pixels de toile, bornes incluses-exclues [x0, x1) × [y0, y1)
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool empty() const noexcept { return x1 <= x0 || y1 <= y0; }
};

// Contrat v2 (29 nov. 2026). Noms français (Photoshop FR) : Produit, Superposition (Screen), Incrustation (Overlay),
// Assombrir, Éclaircir. Formules séparables standard sur couleurs prémultipliées (W3C Compositing Level 1).
enum class BlendMode : std::int32_t {
    Normal = 0,
    Multiply = 1,
    Screen = 2,
    Overlay = 3,
    Darken = 4,
    Lighten = 5,
    ColorDodge = 6,
    Add = 7,
    SoftLight = 8,
    Hue = 9,
    Color = 10,
    // Évolution 19 (W3C Compositing Level 1) : valeurs identiques aux constantes ES_BLEND_*.
    ColorBurn = 11,
    HardLight = 12,
    Difference = 13,
    Exclusion = 14,
    Saturation = 15,
    Luminosity = 16,
};

// Options d'affichage (n'affectent jamais les pixels du document).
enum class GridType : std::int32_t { None = 0, Dots = 1, Squares = 2, Isometric = 3, Thirds = 4 };
struct PresentOptions {
    std::uint32_t paperColor = 0xFFF7F4EEu;    // fond de feuille, non prémultiplié
    float paperGrain = 0.03f;                  // grain visuel du papier (0 = uni)
    std::uint32_t workspaceColor = 0xFF262628u;
    bool grayscale = false;                    // aperçu en niveaux de gris (luminance Rec. 709)
    GridType grid = GridType::None;
    float gridSpacing = 64.0f;                 // pixels de toile
    std::uint32_t gridColor = 0x33000000u;     // ARGB, alpha = opacité de la grille
    bool negative = false;                     // feuille affichée en négatif (espace de travail inchangé)
};

// Brosses à mélange (estompe) : appliquées directement au calque actif, tampon par tampon, dans l'ordre.
// Pour chaque tampon (couverture c, flow f) : k = c × f × strength ;
// active(p) = active(p) × (1 − k) + active_avant(p − d) × k, où d = déplacement depuis le tampon précédent
// et active_avant = le calque actif lu AVANT ce tampon. Le premier tampon d'un trait ne fait rien.
struct DirectParams {
    float strength = 0.6f;
};

// Style d'un trait en cours, fixé à beginStroke.
struct StrokeStyle {
    std::uint32_t rgba = 0xFF000000u;  // couleur non prémultipliée, 0xAARRGGBB (A ignoré)
    float opacity = 1.0f;              // opacité du trait : plafond de couverture appliqué à la fusion
    bool erase = false;                // gomme : destination-out
    float hardness = 0.7f;             // dureté de la pointe (BrushParams::hardness)
    float grainStrength = 0.0f;        // grain papier ; un rendu peut l'ignorer (le CPU de référence l'ignore)
    GrainAnchor grainAnchor = GrainAnchor::Stroke; // ancrage du grain (toile = corrélé entre traits)
    float mixRatio = 0.0f;             // part de mélange sous-jacent après dépôt (gouache)
    bool alphaLock = false;            // verrou alpha : la fusion ne change pas l'alpha du calque actif
    // Mélange pigmentaire approché à la fusion : Kubelka-Munk par canal, en linéaire (sRGB → linéaire par
    // puissance 2,2). Pour chaque canal R : K/S = (1 − R)² / (2R) (R borné à [0,001 ; 1]) ;
    // K/S mélangé = (1 − t) × K/S(dessous) + t × K/S(couleur), t = wet × opacité ;
    // R = 1 + K/S − sqrt(K/S² + 2 K/S) ; alpha = a + t(1 − a). Si le dessous est transparent : source-over.
    bool pigment = false;
    // Mélange spectral (pixel_math::blendSpectral) à la place du pigment simple ; prime sur pigment.
    bool spectral = false;
    // Gomme « mie de pain » : à la fusion, l'opacité de gommage a devient pixel_math::grainLift(grain, a), lu dans le
    // grain de la feuille au pixel de toile. Les tampons n'appliquent alors aucun grain.
    bool grainLift = false;
};

// Ticket de relecture asynchrone d'une tuile du calque actif.
using ReadbackTicket = std::uint64_t;

// Ce que la texture `active` contient pendant une édition (évolution 19).
enum class ActiveTarget : std::int32_t { Pixels = 0, Mask = 1 };

class RenderBackend {
public:
    virtual ~RenderBackend() = default;

    // --- Ressources -----------------------------------------------------------------------------
    // Alloue below, active, wet (couverture 16 bits : en 8 bits l'accumulation plafonne sous l'opacité aux faibles flows), above à la taille de la toile. Contenu initial : transparent.
    virtual bool init(int canvasW, int canvasH) = 0;
    // Libère toutes les ressources. Toute relecture en cours est perdue : l'appelant fait flushReadbacks() avant.
    virtual void release() = 0;
    virtual bool ready() const = 0;

    // --- Calque actif ---------------------------------------------------------------------------
    // Remplace une tuile du calque actif. pixels == nullptr : tuile transparente.
    virtual void uploadActiveTile(int tx, int ty, const std::uint8_t* pixels) = 0;

    // --- Trait en cours (masque humide, §6.2) ---------------------------------------------------
    virtual void beginStroke(const StrokeStyle& style) = 0;
    // Tamponne dans le masque humide. Accumulation : wet = wet + (1 − wet) × couverture × flow, bornée à 1.
    // Un passage répété au même endroit ne dépasse donc jamais l'opacité du trait.
    virtual void stampWet(const Dab* dabs, int n) = 0;
    // Remet le masque humide à zéro sur ce rectangle (annulation d'un trait provisoire, ou avant de retamponner).
    virtual void clearWet(const CanvasRect& r) = 0;
    // Le prochain tampon est le premier du trait pour le bruit de contour et le clonage (indice de tampon dans le trait) :
    // à appeler avant de retamponner tout le trait après clearWet, pour retrouver l'indice du rejeu.
    virtual void restartStrokeDabCounter() noexcept {}
    // Fusionne le masque humide dans le calque actif sur ce rectangle, avec le style du trait, puis l'efface.
    // Normal : active = active ⊕ (couleur × wet × opacité) ; gomme : active × (1 − wet × opacité).
    virtual void commitWet(const CanvasRect& r) = 0;

    // --- Relecture du calque actif vers le magasin (§6.4) ---------------------------------------
    virtual ReadbackTicket requestReadback(int tx, int ty) = 0;
    // true quand la tuile est disponible ; écrit alors 256×256×4 octets dans out. Un ticket ne se lit qu'une fois.
    virtual bool pollReadback(ReadbackTicket t, std::uint8_t* out) = 0;
    // Termine toutes les relectures en cours (attente bloquante). Les tickets restent lisibles par pollReadback.
    virtual void flushReadbacks() = 0;
    // Émet les relectures que le rendu a différées faute d'emplacement libre (jamais bloquant). Par défaut : rien.
    // Un ticket rend toujours le contenu du calque actif au moment de requestReadback.
    virtual void pumpReadbacks() {}
    // Attend la plus ancienne relecture en cours, sans forcer celles que le rendu a différées (travail de fond).
    // Par défaut : flushReadbacks().
    virtual void waitOldestReadback() { flushReadbacks(); }

    // --- Composites below / above, reconstruits tuile par tuile (§6.5) --------------------------
    enum class Composite { Below, Above };
    // Vide le composite (transparent), puis l'appelant envoie les tuiles des calques du bas vers le haut.
    virtual void beginComposite(Composite which) = 0;
    // clipBase non nul : masque d'écrêtage, la source est multipliée par l'alpha de cette tuile de base.
    virtual void compositeTile(Composite which, int tx, int ty, const std::uint8_t* pixels,
                               float opacity, BlendMode mode, const std::uint8_t* clipBase) = 0;
    virtual void endComposite(Composite which) = 0;

    // --- Calque actif écrêté (v2) ------------------------------------------------------------------
    // Quand le calque actif est écrêté, l'affichage multiplie (active + wet) par l'alpha de la base.
    virtual void setActiveOpacity(float opacity) = 0;
    virtual void setActiveClipped(bool clipped) = 0;
    virtual void uploadClipBaseTile(int tx, int ty, const std::uint8_t* pixels) = 0;  // nullptr = transparent

    // --- Mode « final » (v2, §6.1) ------------------------------------------------------------------
    // Quand un calque non Normal est au-dessus du calque actif, `above` ne peut pas être pré-fusionné. Le moteur
    // passe alors en mode final : il recompose lui-même, tuile par tuile, l'image finale dans la texture `above`
    // (below + active + wet + pile du dessus) pour les tuiles touchées, et present() affiche `above` seule.
    virtual void setFinalMode(bool enabled) = 0;
    // below, puis l'actif (+ wet, écrêtage, opacité) fusionné avec le mode donné à setActiveBlendMode. present() hors
    // mode final applique le même mode.
    virtual void finalTileBegin(int tx, int ty) = 0;
    virtual void finalTileApply(const std::uint8_t* pixels, float opacity, BlendMode mode,
                                const std::uint8_t* clipBase) = 0;
    virtual void finalTileEnd() = 0;                   // écrit le résultat dans `above` à (tx, ty)

    // --- Mode final des groupes (évolution 19) -----------------------------------------------------
    virtual bool supportsGroupedFinal() const { return false; }
    virtual void setMaxGroupDepth(int) {}
    virtual void setActiveBlendMode(BlendMode) {}
    // clearBase : le moteur envoie toute la pile, depuis un fond transparent.
    virtual bool finalTileBeginGrouped(int, int, bool = false) { return false; }
    virtual bool finalGroupPush() { return false; }
    virtual bool finalGroupPushPassThrough() { return false; }
    virtual void finalApplyActive() {}
    virtual void finalGroupPop(float, BlendMode, const std::uint8_t*, const std::uint8_t*) {}
    virtual void finalGroupPopPassThrough(float, const std::uint8_t*) {}
    virtual void releaseGroupBuffers() {}

    // --- Brosses à mélange (v2) ---------------------------------------------------------------------
    virtual void stampDirect(const Dab* dabs, int n, const DirectParams& params) = 0;
    // Annule l'effet des stampDirect du trait en cours sur ce rectangle en rechargeant les tuiles d'avant :
    // l'appelant renvoie lui-même les tuiles par uploadActiveTile. (Aucune méthode dédiée.)

    // --- Profil d'appareil (évolution 17, phase 1) --------------------------------------------------
    // Nombre d'emplacements de relecture asynchrone (anneau PBO), pris en compte au prochain init().
    // Implémentation par défaut : sans effet (le rendu CPU relit sans anneau).
    virtual void setReadbackRingSize(int slots) { (void)slots; }

    // --- Historique récent sur le GPU (évolution 17, phase 4) ---------------------------------------
    // Atlas d'emplacements de 256×256 qui gardent l'ancien contenu de tuiles du calque actif. Capacité demandée avant
    // init() ; gpuSnapshotCapacity() donne la capacité réelle après init() (0 = fonction absente, rendu CPU par défaut).
    virtual void setGpuSnapshotCapacity(int slots) { (void)slots; }
    virtual int gpuSnapshotCapacity() const { return 0; }
    // Copie la tuile (tx, ty) du calque actif dans l'emplacement (copie GPU, sans synchronisation CPU).
    virtual void gpuSnapshotTile(int slot, int tx, int ty) { (void)slot; (void)tx; (void)ty; }
    // Échange le contenu de l'emplacement et de la tuile (tx, ty) du calque actif (annuler / rétablir).
    virtual void gpuSwapTile(int slot, int tx, int ty) { (void)slot; (void)tx; (void)ty; }
    // Relecture asynchrone d'un emplacement (tuile (tx, ty) pour le découpage au bord de la toile) ; lue par
    // pollReadback comme les autres. Un ticket rend le contenu de l'emplacement au moment de la demande.
    virtual ReadbackTicket requestGpuSnapshotReadback(int slot, int tx, int ty) {
        (void)slot; (void)tx; (void)ty;
        return 0;
    }
    // Relecture immédiate (bloquante) d'un emplacement vers out (kTileBytes octets).
    virtual bool readGpuSnapshotNow(int slot, int tx, int ty, std::uint8_t* out) {
        (void)slot; (void)tx; (void)ty; (void)out;
        return false;
    }

    // --- Affichage (v2) -----------------------------------------------------------------------------
    virtual void setPresentOptions(const PresentOptions& options) = 0;
    /// Expérimentation : mipmaps des pointes bitmap (ignoré par les rendus qui ne l'implémentent pas).
    virtual void setTipMipmaps(bool) {}

    // --- Aperçu de transformation (v3) --------------------------------------------------------------
    // Contenu soulevé d'une transformation : texture réduite (au plus 2048 px de côté) couvrant la boîte de toile
    // [originX, originX + texW × texel) × [originY, originY + texH × texel), un texel = moyenne de texel × texel
    // pixels (texel = 1 ou une puissance de 2). Contenu initial : indéfini, l'appelant envoie tous les sous-rectangles.
    // Implémentations par défaut : sans effet (un rendu qui ne gère pas l'aperçu renvoie false).
    virtual bool liftedBegin(int originX, int originY, int texW, int texH, int texel) {
        (void)originX; (void)originY; (void)texW; (void)texH; (void)texel;
        return false;
    }
    // Envoie le sous-rectangle [x, x + w) × [y, y + h) de la texture (en texels) : RGBA8 prémultiplié, w×h×4 octets.
    virtual void liftedUploadRect(int x, int y, int w, int h, const std::uint8_t* rgba) {
        (void)x; (void)y; (void)w; (void)h; (void)rgba;
    }
    // m = {a, b, c, d, tx, ty} : x' = a·x + c·y + tx, y' = b·x + d·y + ty (toile → toile, pixels d'origine → arrivée).
    // L'affichage dessine le contenu par-dessus le calque actif (au-dessus de tout en mode final), en mode Normal,
    // échantillonné en bilinéaire ; hors de la texture : transparent. Une matrice non inversible masque le contenu.
    virtual void liftedSetTransform(const float m[6]) { (void)m; }
    // Libère la texture : l'affichage redevient normal.
    virtual void liftedEnd() {}

    // --- Peindre dans la sélection (v3, partie C) -------------------------------------------------------
    // Quand elle est active, la couverture de sélection (8 bits, par tuile) multiplie :
    //  - le masque humide, à la fusion (commitWet), à l'affichage (present, finalTileBegin) et pour les tampons
    //    provisoires dessinés à l'écran seulement : wet' = wet × couverture / 255 (gomme et pigment compris, la
    //    couche humide de l'aquarelle est masquée comme les autres) ;
    //  - le coefficient k de l'estompe (stampDirect) : k' = k × couverture / 255.
    // Une tuile dont la couverture n'a pas été fournie compte pour 0. Inactive : comportement d'origine, au bit près.
    // L'appelant fournit les tuiles touchées par le trait avant de tamponner. Implémentations par défaut : sans effet.
    virtual void setSelectionActive(bool active) { (void)active; }
    // cov : 256×256 octets (ligne par ligne, tuile entière même au bord de la toile), nullptr = couverture 0.
    virtual void setSelectionTile(int tx, int ty, const std::uint8_t* cov) { (void)tx; (void)ty; (void)cov; }

    // --- Voile hors sélection (affichage seul) ----------------------------------------------------------
    // À l'affichage, la toile est assombrie (noir, opacité `alpha`) là où la couverture de sélection n'est pas totale :
    // pixel' = pixel × (1 − alpha × (1 − couverture / 255)). Le contour progressif donne donc un voile progressif. Rien
    // n'est écrit dans les calques ni dans les exports, et le voile ne dépasse pas la feuille. La couverture est celle
    // de SelectionMask (même texture de tuiles que « peindre dans la sélection », mais indépendante : un trait ne la
    // modifie pas). alpha <= 0 : pas de voile, texture libérée. Une tuile jamais fournie compte pour 0 (voilée).
    // Implémentations par défaut : sans effet.
    virtual void setSelectionVeil(float alpha) { (void)alpha; }
    // cov : 256×256 octets (ligne par ligne, tuile entière même au bord de la toile), nullptr = couverture 0.
    virtual void setVeilTile(int tx, int ty, const std::uint8_t* cov) { (void)tx; (void)ty; (void)cov; }
    // Transformation affine en cours : la couverture suit le contenu (couverture'(p) = couverture(M⁻¹ p), échantillonnée
    // en bilinéaire, 0 hors toile), avec la même convention que liftedSetTransform. nullptr = couverture telle quelle.
    virtual void setVeilTransform(const float m[6]) { (void)m; }

    // --- Cible d'édition Masque (évolution 19, §4.3) ---------------------------------------------
    // Mask : la texture `active` contient le masque 8 bits du calque actif en niveaux de gris (R = G = B = niveau,
    // alpha 255) ; les traits y sont fusionnés et relus comme des pixels (le moteur garde le canal R). present() et
    // finalApplyActive doivent alors multiplier les pixels envoyés par uploadMaskedLayerTile par le canal R.
    // Par défaut false (rendu sans affichage en direct du masque) : le moteur garde les pixels du calque dans `active`
    // pendant le trait, n'y peint le masque qu'au lever puis met l'affichage à jour.
    virtual bool setActiveTarget(ActiveTarget target) { (void)target; return false; }
    // Pixels du calque sous le masque (RGBA8 prémultiplié, nullptr = transparent), en cible Mask seulement.
    virtual bool uploadMaskedLayerTile(int tx, int ty, const std::uint8_t* pixels) {
        (void)tx; (void)ty; (void)pixels;
        return false;
    }

    // --- Dynamique étendue, tampons bitmap, clonage, tuile sans couture, mélange humide (Jalon 4/5) ---
    virtual bool registerBitmapTip(std::int32_t id, const std::uint8_t* alpha, int w, int h) {
        (void)id; (void)alpha; (void)w; (void)h;
        return false;
    }
    virtual void unregisterBitmapTip(std::int32_t id) { (void)id; }
    virtual void clearBitmapTips() {}
    virtual void setExtendedBrushDynamics(const BrushParams& params, std::uint64_t seed = 0) {
        (void)params; (void)seed;
    }
    virtual void setCloneSource(float srcX, float srcY, int layerId, bool aligned) {
        (void)srcX; (void)srcY; (void)layerId; (void)aligned;
    }
    virtual void clearCloneSource() {}
    virtual void setCloneSourceTile(int tx, int ty, const std::uint8_t* pixels) {
        (void)tx; (void)ty; (void)pixels;
    }
    virtual void clearCloneSourceTiles() {}
    virtual void setCloneActiveBrush(bool active) noexcept { (void)active; }
    // Décalage source - tampon d'un clonage aligné (fixé au premier tampon qui suit la source) : lu pour être persisté,
    // rendu après la réouverture. Rendu sans clonage : false / sans effet.
    virtual bool cloneOffset(float& x, float& y) const noexcept { (void)x; (void)y; return false; }
    virtual void setCloneOffset(float x, float y) noexcept { (void)x; (void)y; }
    virtual bool hasCloneSource() const noexcept { return false; }
    virtual void stampClone(const Dab* dabs, int n) { (void)dabs; (void)n; }
    virtual void setTileablePreview(bool enabled) noexcept { (void)enabled; }
    virtual bool tileablePreview() const noexcept { return false; }
    virtual void setTileableMode(int mode) noexcept { setTileablePreview(mode != 0); }
    virtual int tileableMode() const noexcept { return tileablePreview() ? 1 : 0; }
    virtual void setActiveLayerId(int layerId) noexcept { (void)layerId; }
    virtual float sampleWetPickup(int layerId, float x, float y, float radius,
                                  std::uint32_t* outPickedArgb = nullptr) {
        (void)layerId; (void)x; (void)y; (void)radius; (void)outPickedArgb;
        return 0.0f;
    }
    virtual void touchWetTile(int layerId, int tx, int ty, float wetness, std::uint32_t pigmentArgb) {
        (void)layerId; (void)tx; (void)ty; (void)wetness; (void)pigmentArgb;
    }
    virtual void dryWetTiles(float decayFactor) { (void)decayFactor; }
    virtual void clearWetTiles() {}
    virtual std::vector<WetTileEntry> exportWetTileEntries() const { return {}; }

    // --- Affichage --------------------------------------------------------------------------------
    // view : matrice 3×3 ligne par ligne, toile → écran. Compose : fond papier, below, active (+ wet avec le style
    // du trait), above, puis les tampons provisoires et prédits, à l'écran seulement (jamais dans wet ni active).
    // dirty : rectangle de toile à recomposer ; vide = tout l'écran.
    virtual void present(const float view[9], const CanvasRect& dirty,
                         const Dab* screenOnlyDabs, int nScreenOnly) = 0;
};

} // namespace esquisse
