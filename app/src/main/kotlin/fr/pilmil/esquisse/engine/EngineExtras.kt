package fr.pilmil.esquisse.engine

import kotlin.math.abs
import kotlin.math.roundToInt
import kotlin.math.sqrt

/** Valeurs du contrat C (`esquisse_engine.h`) que [EsquisseConstants] ne porte pas. */
object EngineExtras {
    const val BRUSH_CLONE = 17

    // es_canvas_transform
    const val CANVAS_FLIP_H = 0
    const val CANVAS_FLIP_V = 1
    const val CANVAS_ROTATE_CW = 2
    const val CANVAS_ROTATE_CCW = 3

    /** es_canvas_resize : ancre sur une grille 3 x 3, 4 = centre. */
    const val ANCHOR_CENTER = 4

    const val TEXT_ALIGN_LEFT = 0
    const val TEXT_ALIGN_CENTER = 1
    const val TEXT_ALIGN_RIGHT = 2

    /** Tailles des tampons de `es_text_layer_info`, terminateur compris. */
    const val TEXT_FONT_ID_BYTES = 64
    const val TEXT_UTF8_BYTES = 1024

    /** Pas, en pixels de toile, d'un appui sur « dilater » ou « contracter ». */
    const val SELECTION_EXPAND_STEP_PX = 4f

    /** Bornes du moteur : dilatation (`SelectionDesc::expand`) et contour progressif (`selectionFeather`). */
    const val SELECTION_EXPAND_MAX_PX = 20f
    const val SELECTION_FEATHER_MAX_PX = 32f

    /** Tampon de `es_doc_imported_paper`, terminateur compris. */
    const val PAPER_GRAIN_ID_BYTES = 64

    /** Valeur de `es_layer_set_opacity_preview` qui retire l'aperçu. */
    const val OPACITY_PREVIEW_CLEAR = -1f
}

/** Point de passage d'une courbe de ton, valeurs 0..1. */
data class ToneCurve(
    val shadows: Float = 0.25f,
    val mids: Float = 0.5f,
    val highlights: Float = 0.75f,
) {
    val isIdentity: Boolean
        get() = abs(shadows - 0.25f) < EPS && abs(mids - 0.5f) < EPS && abs(highlights - 0.75f) < EPS

    /** Table de 256 entrées : spline monotone (Fritsch-Carlson) par (0,0), les trois points et (1,1). */
    fun lut(): ByteArray {
        val ys = floatArrayOf(0f, shadows.coerceIn(0f, 1f), mids.coerceIn(0f, 1f), highlights.coerceIn(0f, 1f), 1f)
        val slopes = tangents(ys)
        return ByteArray(LUT_SIZE) { i ->
            val x = i / (LUT_SIZE - 1).toFloat()
            val k = minOf((x / STEP).toInt(), SEGMENTS - 1)
            val t = (x - k * STEP) / STEP
            val t2 = t * t
            val t3 = t2 * t
            val y = (2 * t3 - 3 * t2 + 1) * ys[k] + (t3 - 2 * t2 + t) * STEP * slopes[k] +
                (-2 * t3 + 3 * t2) * ys[k + 1] + (t3 - t2) * STEP * slopes[k + 1]
            (y * 255f).roundToInt().coerceIn(0, 255).toByte()
        }
    }

    companion object {
        const val LUT_SIZE = 256
        private const val EPS = 0.004f
        private const val SEGMENTS = 4
        private const val STEP = 1f / SEGMENTS

        /** Relit les trois points d'une table (à 1/255 près pour une table issue de [lut]). */
        fun fromLut(lut: ByteArray, offset: Int = 0): ToneCurve {
            fun at(i: Int) = (lut[offset + i].toInt() and 0xFF) / 255f
            val read = ToneCurve(at(LUT_SIZE / 4), at(LUT_SIZE / 2), at(LUT_SIZE * 3 / 4 - 1))
            return if (read.isIdentity) ToneCurve() else read
        }

        private fun tangents(ys: FloatArray): FloatArray {
            val d = FloatArray(SEGMENTS) { (ys[it + 1] - ys[it]) / STEP }
            val m = FloatArray(SEGMENTS + 1)
            m[0] = d[0]
            m[SEGMENTS] = d[SEGMENTS - 1]
            for (i in 1 until SEGMENTS) {
                m[i] = if (d[i - 1] * d[i] <= 0f) 0f else (d[i - 1] + d[i]) / 2f
            }
            for (i in 0 until SEGMENTS) {
                if (d[i] == 0f) {
                    m[i] = 0f
                    m[i + 1] = 0f
                    continue
                }
                val a = m[i] / d[i]
                val b = m[i + 1] / d[i]
                val s = a * a + b * b
                if (s > 9f) {
                    val t = 3f / sqrt(s)
                    m[i] = t * a * d[i]
                    m[i + 1] = t * b * d[i]
                }
            }
            return m
        }
    }
}

/** Décalage de couleur R, V, B, de -1 à +1. */
data class Rgb(val r: Float = 0f, val g: Float = 0f, val b: Float = 0f)

data class ColorBalance(
    val shadows: Rgb = Rgb(),
    val mids: Rgb = Rgb(),
    val highlights: Rgb = Rgb(),
)

/** Tampons plats échangés avec le JNI (voir `esquisse_jni.cpp`, `fillAdjust` / `readAdjust`). */
class PackedAdjust(
    val floats: FloatArray = FloatArray(FLOATS),
    val luts: ByteArray = ByteArray(LUT_BYTES),
    val ints: IntArray = IntArray(INTS),
) {
    companion object {
        const val FLOATS = 22
        const val LUT_BYTES = 4 * ToneCurve.LUT_SIZE
        const val INTS = 3
    }
}

/** Réglages v2 (`es_adjust_v2`) : les valeurs par défaut ne changent rien à l'image. */
data class AdjustV2(
    val hueDeg: Float = 0f,
    val saturation: Float = 0f,
    val lightness: Float = 0f,
    val contrast: Float = 0f,
    val blurPx: Float = 0f,
    val lumaCurve: ToneCurve = ToneCurve(),
    val redCurve: ToneCurve = ToneCurve(),
    val greenCurve: ToneCurve = ToneCurve(),
    val blueCurve: ToneCurve = ToneCurve(),
    val balance: ColorBalance = ColorBalance(),
    val gradientMapEnabled: Boolean = false,
    val gradientColor0: Int = 0xFF000000.toInt(),
    val gradientColor1: Int = 0xFFFFFFFF.toInt(),
    val motionBlurPx: Float = 0f,
    val motionAngleDeg: Float = 0f,
    val radialBlurPx: Float = 0f,
    val radialCx: Float = 0f,
    val radialCy: Float = 0f,
    val sharpen: Float = 0f,
    val grain: Float = 0f,
    val halftonePx: Float = 0f,
) {
    /** Vrai quand l'application ne changerait rien (centre, angle et couleurs sont sans effet aux valeurs nulles). */
    val isIdentity: Boolean
        get() = copy(
            radialCx = 0f,
            radialCy = 0f,
            motionAngleDeg = 0f,
            gradientColor0 = DEFAULT.gradientColor0,
            gradientColor1 = DEFAULT.gradientColor1,
        ) == DEFAULT

    fun pack(): PackedAdjust {
        val p = PackedAdjust()
        val f = p.floats
        f[0] = hueDeg
        f[1] = saturation
        f[2] = lightness
        f[3] = contrast
        f[4] = blurPx
        writeRgb(f, 5, balance.shadows)
        writeRgb(f, 8, balance.mids)
        writeRgb(f, 11, balance.highlights)
        f[14] = motionBlurPx
        f[15] = motionAngleDeg
        f[16] = radialBlurPx
        f[17] = radialCx
        f[18] = radialCy
        f[19] = sharpen
        f[20] = grain
        f[21] = halftonePx
        listOf(lumaCurve, redCurve, greenCurve, blueCurve).forEachIndexed { i, c ->
            c.lut().copyInto(p.luts, i * ToneCurve.LUT_SIZE)
        }
        p.ints[0] = if (gradientMapEnabled) 1 else 0
        p.ints[1] = gradientColor0
        p.ints[2] = gradientColor1
        return p
    }

    companion object {
        val DEFAULT = AdjustV2()

        fun unpack(p: PackedAdjust): AdjustV2 {
            val f = p.floats
            val n = ToneCurve.LUT_SIZE
            return AdjustV2(
                hueDeg = f[0], saturation = f[1], lightness = f[2], contrast = f[3], blurPx = f[4],
                lumaCurve = ToneCurve.fromLut(p.luts, 0),
                redCurve = ToneCurve.fromLut(p.luts, n),
                greenCurve = ToneCurve.fromLut(p.luts, 2 * n),
                blueCurve = ToneCurve.fromLut(p.luts, 3 * n),
                balance = ColorBalance(readRgb(f, 5), readRgb(f, 8), readRgb(f, 11)),
                gradientMapEnabled = p.ints[0] != 0,
                gradientColor0 = p.ints[1],
                gradientColor1 = p.ints[2],
                motionBlurPx = f[14], motionAngleDeg = f[15],
                radialBlurPx = f[16], radialCx = f[17], radialCy = f[18],
                sharpen = f[19], grain = f[20], halftonePx = f[21],
            )
        }

        private fun writeRgb(f: FloatArray, at: Int, c: Rgb) {
            f[at] = c.r
            f[at + 1] = c.g
            f[at + 2] = c.b
        }

        private fun readRgb(f: FloatArray, at: Int) = Rgb(f[at], f[at + 1], f[at + 2])
    }
}

/** Décalage de teinte, saturation et clarté : -1..1 (0..1 pour le tirage par trait). */
data class ColorShift(val hue: Float = 0f, val sat: Float = 0f, val light: Float = 0f) {
    companion object {
        val NONE = ColorShift()
    }
}

/**
 * Dynamique étendue d'une brosse (`es_brush_dynamics`). Pour spacingRatio, angleJitter, dwellBoost, grainAnchor,
 * dualTipShape et bitmapTipId, une valeur négative garde celle du preset.
 */
data class BrushDynamics(
    val spacingRatio: Float = -1f,
    val angleJitter: Float = -1f,
    val dwellBoost: Float = -1f,
    val grainAnchor: Int = -1,
    val hueJitter: Float = 0f,
    val satJitter: Float = 0f,
    val lightJitter: Float = 0f,
    val opacityJitter: Float = 0f,
    val contourNoise: Float = 0f,
    val dualTipShape: Int = -1,
    val dualTipScale: Float = 1f,
    val dualTipStrength: Float = 0f,
    val pressureGamma: Float = 1f,
    val bitmapTipId: Int = -1,
    /** Couleur : tirage commun à tout le trait (0..1), puis réponses à la pression, à l'inclinaison, à la vitesse. */
    val strokeColor: ColorShift = ColorShift.NONE,
    val pressureColor: ColorShift = ColorShift.NONE,
    val tiltColor: ColorShift = ColorShift.NONE,
    val speedColor: ColorShift = ColorShift.NONE,
    /** Grain du papier dans la seconde pointe (0..1) et sa taille. */
    val dualGrain: Float = 0f,
    val dualGrainScale: Float = 1f,
    /** Finition de pointe à la levée (0..1). */
    val liftTaper: Float = 0f,
    /** Mélange pigmentaire spectral avec la peinture du dessous. */
    val spectralMix: Boolean = false,
    /** Brosse sèche : les passages lents s'accumulent sur le grain. */
    val dryAccumulation: Boolean = false,
    /** Le mélange humide se charge et se vide le long du geste. */
    val wetEvolve: Boolean = false,
) {
    /** Vrai quand le moteur recevrait exactement ce que donne un trait sans dynamique. */
    val isNeutral: Boolean get() = this == NEUTRAL

    /** Ordre lu par `nativeStrokeBeginDynamics`. */
    fun floats(): FloatArray = floatArrayOf(
        spacingRatio, angleJitter, dwellBoost, hueJitter, satJitter, lightJitter, opacityJitter,
        contourNoise, dualTipScale, dualTipStrength, pressureGamma,
        strokeColor.hue, strokeColor.sat, strokeColor.light,
        pressureColor.hue, pressureColor.sat, pressureColor.light,
        tiltColor.hue, tiltColor.sat, tiltColor.light,
        speedColor.hue, speedColor.sat, speedColor.light,
        dualGrain, dualGrainScale, liftTaper,
    )

    fun ints(): IntArray = intArrayOf(grainAnchor, dualTipShape, bitmapTipId, if (spectralMix) 1 else 0, if (dryAccumulation) 1 else 0, if (wetEvolve) 1 else 0)

    companion object {
        val NEUTRAL = BrushDynamics()

        const val GAMMA_MIN = 0.4f
        const val GAMMA_MAX = 2.5f
        const val DUAL_SCALE_MIN = 0.3f
        const val DUAL_SCALE_MAX = 3f
        const val DUAL_GRAIN_SCALE_MIN = 0.25f
        const val DUAL_GRAIN_SCALE_MAX = 8f

        /** Espacement des tampons, en part du rayon (bornes du moteur). */
        const val SPACING_MIN = 0.05f
        const val SPACING_MAX = 4f
    }
}

/** Pointe bitmap : alpha 8 bits, [width] x [height], enregistrée dans le moteur sous [id]. */
class BrushTipBitmap(val id: Int, val width: Int, val height: Int, val alpha: ByteArray)

/**
 * Source du tampon de clonage : calque échantillonné ([ACTIVE_LAYER], [VISIBLE_COMPOSITE] ou un identifiant de nœud)
 * et mode aligné (la source suit le déplacement du trait).
 */
data class CloneSourceMode(val layerId: Int, val aligned: Boolean) {
    companion object {
        /** Le calque actif au moment du trait. */
        const val ACTIVE_LAYER = -1

        /** Tous les calques visibles, sans le papier. */
        const val VISIBLE_COMPOSITE = 0

        /** [requested] si le moteur l'accepte, sinon le calque actif (calque supprimé, valeur inconnue). */
        fun resolveLayerId(requested: Int, nodeIds: Collection<Int>): Int = when {
            requested == VISIBLE_COMPOSITE -> VISIBLE_COMPOSITE
            requested > 0 && requested in nodeIds -> requested
            else -> ACTIVE_LAYER
        }
    }
}

/** Raccords montrés par l'aperçu motif (`es_set_tileable_preview`). */
enum class TileableMode(val engineCode: Int) {
    OFF(0),
    BOTH(1),
    HORIZONTAL(2),
    VERTICAL(3),
    ;

    companion object {
        fun fromCode(code: Int): TileableMode = entries.firstOrNull { it.engineCode == code } ?: OFF

        fun of(enabled: Boolean): TileableMode = if (enabled) BOTH else OFF
    }
}

/** Modes de `es_liquify_stroke`. */
enum class LiquifyMode(val engineCode: Int) {
    PUSH(0),
    BLOAT(1),
    PINCH(2),
    SWIRL(3),

    /** Rend peu à peu l'état du début de session ; sans session ouverte, le moteur ne fait rien. */
    RECONSTRUCT(4),
    ;

    val needsSession: Boolean get() = this == RECONSTRUCT

    companion object {
        fun fromCode(code: Int): LiquifyMode? = entries.firstOrNull { it.engineCode == code }
    }
}

/** Aimantation du trait à la grille affichée (`es_set_grid_snap`). */
data class GridSnap(
    val enabled: Boolean = false,
    val gridType: Int = EsquisseConstants.GRID_NONE,
    val spacingPx: Float = 0f,
) {
    /** Sans grille choisie, l'aimantation n'a rien à suivre. */
    val isActive: Boolean get() = enabled && gridType != EsquisseConstants.GRID_NONE
}

/** Papier lu dans un document importé (`es_doc_imported_paper`) ; [strength] a l'échelle du grain d'affichage. */
data class ImportedPaper(val argb: Int, val strength: Float, val grainId: String)

/** Calque texte rééditable (`es_text_layer_info`). */
data class TextLayerInfo(
    val x: Float,
    val y: Float,
    val fontPx: Float,
    val angleDeg: Float,
    val argb: Int,
    val align: Int,
    val fontId: String,
    val text: String,
    /** Espacement ajouté entre les lettres, en fraction de [fontPx]. */
    val letterSpacing: Float = 0f,
)

object TextLayerRules {
    /** Tronque [text] à ce que `utf8_text` contient (1023 octets), sans couper un caractère en deux. */
    fun clampText(text: String): String {
        val max = EngineExtras.TEXT_UTF8_BYTES - 1
        if (text.toByteArray(Charsets.UTF_8).size <= max) return text
        var bytes = 0
        var end = 0
        while (end < text.length) {
            val cp = text.codePointAt(end)
            val len = String(Character.toChars(cp)).toByteArray(Charsets.UTF_8).size
            if (bytes + len > max) break
            bytes += len
            end += Character.charCount(cp)
        }
        return text.substring(0, end)
    }
}
