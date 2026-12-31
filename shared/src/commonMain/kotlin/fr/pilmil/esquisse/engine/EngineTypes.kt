package fr.pilmil.esquisse.engine

/**
 * Codes et constantes publics du moteur C (`esquisse_engine.h`).
 */
object EsquisseConstants {
    const val ES_OK = 0
    const val ES_ERR_MEMORY = -1
    const val ES_ERR_IO = -2
    const val ES_ERR_CORRUPTED = -3
    const val ES_ERR_ARGUMENT = -4
    const val ES_ERR_UNSUPPORTED = -5
    const val ES_ERR_STATE = -6

    /** Profondeur de groupes ou nombre de calques au-delà des limites de l'appareil (document inchangé). */
    const val ES_ERR_LIMIT = -7

    // es_history_state
    const val HISTORY_CAN_UNDO = 1
    const val HISTORY_CAN_REDO = 2

    /** Immobilité (ms) après avoir tracé pour que QuickShape reconnaisse la forme (miroir de ES_QUICKSHAPE_HOLD_MS). */
    const val QUICKSHAPE_HOLD_MS = 350

    const val BRUSH_PENCIL = 0
    const val BRUSH_PEN = 1
    const val BRUSH_BRUSH = 2
    const val BRUSH_ERASER = 3

    // Constantes v2
    const val BRUSH_MARKER = 4
    const val BRUSH_SOFT = 5
    const val BRUSH_WATERCOLOR = 6
    const val BRUSH_SMUDGE = 7

    // Constantes v4 : brosses étendues
    const val BRUSH_CHARCOAL = 8
    const val BRUSH_BRUSH_PEN = 9
    const val BRUSH_GOUACHE = 10
    const val BRUSH_AIRBRUSH = 11
    const val BRUSH_G_PEN = 12
    const val BRUSH_MECHANICAL_PENCIL = 13
    const val BRUSH_CALLIGRAPHY = 14
    const val BRUSH_KNEADED_ERASER = 15
    const val BRUSH_SPLATTER = 16

    const val BLEND_NORMAL = 0
    const val BLEND_MULTIPLY = 1
    const val BLEND_SCREEN = 2
    const val BLEND_OVERLAY = 3
    const val BLEND_DARKEN = 4
    const val BLEND_LIGHTEN = 5
    const val BLEND_COLOR_DODGE = 6
    const val BLEND_ADD = 7
    const val BLEND_SOFT_LIGHT = 8
    const val BLEND_HUE = 9
    const val BLEND_COLOR = 10
    const val BLEND_COLOR_BURN = 11
    const val BLEND_HARD_LIGHT = 12
    const val BLEND_DIFFERENCE = 13
    const val BLEND_EXCLUSION = 14
    const val BLEND_SATURATION = 15
    const val BLEND_LUMINOSITY = 16

    /** Transmettre : réservé aux groupes. */
    const val BLEND_PASS_THROUGH = 32

    // es_node_info.kind
    const val NODE_LAYER = 0
    const val NODE_GROUP = 1
    const val NODE_ADJUSTMENT = 2
    const val NODE_VECTOR = 3

    // es_export_svg : drapeaux
    const val SVG_EXPORT_WITH_PAPER = 1
    const val SVG_EXPORT_VECTORIZE_JOURNAL = 2
    const val SVG_EXPORT_EMBED_RASTER = 4

    // es_layer_mask_add : mode initial du masque
    const val MASK_REVEAL_ALL = 0
    const val MASK_HIDE_ALL = 1
    const val MASK_FROM_SELECTION = 2

    // es_edit_target_* : ce que reçoivent le pinceau, la gomme et le remplissage
    const val TARGET_PIXELS = 0
    const val TARGET_MASK = 1

    const val SYM_NONE = 0
    const val SYM_VERTICAL = 1
    const val SYM_HORIZONTAL = 2
    const val SYM_BOTH = 3
    const val SYM_RADIAL = 4

    const val GRID_NONE = 0
    const val GRID_DOTS = 1
    const val GRID_SQUARES = 2
    const val GRID_ISO = 3
    const val GRID_THIRDS = 4

    const val IMPORT_NORMAL = 0
    const val IMPORT_EXTRACT_LINE = 1

    const val TRIM_RUNNING_LOW = 1
    const val TRIM_RUNNING_CRITICAL = 2

    // Sélection (es_selection_lasso : mode)
    const val SELECTION_REPLACE = 0
    const val SELECTION_ADD = 1
    const val SELECTION_SUBTRACT = 2

    /** Échelles admises par es_transform_update : de 1/256 à 256. */
    const val TRANSFORM_MIN_SCALE = 1f / 256f
    const val TRANSFORM_MAX_SCALE = 256f

    const val BRUSH_TIP_FLAT = 1
    const val BRUSH_TIP_SQUARE = 2
    const val BRUSH_TIP_DRY = 3

    const val SAMPLE_FLOAT_STRIDE = 6
    const val MEM_STATS_COUNT = 10
}

/** Marqueur d'événement clé dans le journal d'historique. */
data class HistoryMarker(
    val step: Int,
    val kind: Int,
    val layerId: Int,
)

/** Surcharges optionnelles de brosse pour `strokeBeginCustom` (< 0 = valeur du preset). */
data class BrushOverrides(
    val grainStrength: Float = -1f,
    val hardness: Float = -1f,
    val speedSensitivity: Float = -1f,
    val startStyle: Int = -1,
    val endStyle: Int = -1,
    val scatter: Float = -1f,
    val tiltResponse: Float = -1f,
    val fixedAspect: Float = -1f,
    val tipShape: Int = -1,
    val wetPickup: Float = 0f,
)

/**
 * Tampon réutilisable d'échantillons bruts sans allocation par événement.
 * Disposition de [floats] par échantillon : `[sx, sy, pressure, touchMajor, tilt, orientation]`.
 */
class RawSampleBuffer(initialCapacity: Int = 64) {
    var floats: FloatArray = FloatArray(initialCapacity * EsquisseConstants.SAMPLE_FLOAT_STRIDE)
        private set
    var timestamps: DoubleArray = DoubleArray(initialCapacity)
        private set
    var count: Int = 0
        private set

    fun clear() {
        count = 0
    }

    fun add(
        sx: Float,
        sy: Float,
        tMs: Double,
        pressure: Float,
        touchMajor: Float,
        tilt: Float,
        orientation: Float,
    ) {
        ensureCapacity(count + 1)
        val base = count * EsquisseConstants.SAMPLE_FLOAT_STRIDE
        floats[base + 0] = sx
        floats[base + 1] = sy
        floats[base + 2] = pressure
        floats[base + 3] = touchMajor
        floats[base + 4] = tilt
        floats[base + 5] = orientation
        timestamps[count] = tMs
        count += 1
    }

    fun copyFrom(other: RawSampleBuffer) {
        clear()
        if (other.count == 0) return
        ensureCapacity(other.count)
        other.floats.copyInto(
            destination = floats,
            destinationOffset = 0,
            startIndex = 0,
            endIndex = other.count * EsquisseConstants.SAMPLE_FLOAT_STRIDE,
        )
        other.timestamps.copyInto(
            destination = timestamps,
            destinationOffset = 0,
            startIndex = 0,
            endIndex = other.count,
        )
        count = other.count
    }

    private fun ensureCapacity(required: Int) {
        if (required <= timestamps.size) return
        var newCap = timestamps.size.coerceAtLeast(16)
        while (newCap < required) {
            newCap *= 2
        }
        floats = floats.copyOf(newCap * EsquisseConstants.SAMPLE_FLOAT_STRIDE)
        timestamps = timestamps.copyOf(newCap)
    }
}

/** Calque tel que le moteur le décrit (index 0 = calque du bas). */
data class EngineLayer(
    val id: Int,
    val name: String,
    val opacity: Float,
    val blendMode: Int,
    val visible: Boolean,
    val alphaLock: Boolean,
    val clip: Boolean,
    val hasMask: Boolean = false,
    val isVector: Boolean = false,
)

/** Nœud d'une courbe de Bézier cubique vectorielle (coordonnées absolues en px de toile). */
data class VectorNodeData(
    val x: Float,
    val y: Float,
    val inX: Float = x,
    val inY: Float = y,
    val outX: Float = x,
    val outY: Float = y,
    val width: Float = 4f,
)

/** Chemin vectoriel appartenant à un calque [EsquisseConstants.NODE_VECTOR]. */
data class VectorPathData(
    val id: Int = 0,
    val strokeArgb: Int = 0xFF000000.toInt(),
    val fillArgb: Int = 0,
    val strokeWidth: Float = 4f,
    val opacity: Float = 1f,
    val cap: Int = 0,
    val join: Int = 0,
    val closed: Boolean = false,
    val variableWidth: Boolean = false,
    val nodes: List<VectorNodeData> = emptyList(),
)

/**
 * Nœud de l'arbre des calques (`es_node_info`). La liste du moteur est plate, du bas vers le haut, et un groupe
 * précède ses enfants. [depth] : pour un groupe, 1 à la racine ; pour un calque, profondeur de son groupe parent.
 */
data class EngineNode(
    val id: Int,
    val name: String,
    val isGroup: Boolean = false,
    val parentId: Int = 0,
    val depth: Int = 0,
    val expanded: Boolean = false,
    val opacity: Float = 1f,
    val blendMode: Int = EsquisseConstants.BLEND_NORMAL,
    val visible: Boolean = true,
    val alphaLock: Boolean = false,
    val clip: Boolean = false,
    val hasMask: Boolean = false,
    val maskEnabled: Boolean = false,
    val maskDefault: Int = 255,
    val isVector: Boolean = false,
    /** Relief d'empâtement affiché et déposé sur ce calque. */
    val relief: Boolean = false,
) {
    fun toLayer(): EngineLayer =
        EngineLayer(id, name, opacity, blendMode, visible, alphaLock, clip, hasMask, isVector)
}
