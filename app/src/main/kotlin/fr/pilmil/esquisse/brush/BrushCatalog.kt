package fr.pilmil.esquisse.brush

import androidx.annotation.StringRes
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.prefs.BrushAdjustment
import fr.pilmil.esquisse.prefs.BrushEdgeStyle
import fr.pilmil.esquisse.prefs.BrushTipShape
import fr.pilmil.esquisse.prefs.CustomBrush
import fr.pilmil.esquisse.ui.ALL_BRUSHES
import fr.pilmil.esquisse.ui.BrushDescriptor
import fr.pilmil.esquisse.ui.getBrushDescriptor
import java.util.UUID

enum class BrushFamily(val wireName: String, @StringRes val labelRes: Int) {
    SKETCH_CHARCOAL("sketch_charcoal", R.string.brush_family_sketch),
    INKING("inking", R.string.brush_family_inking),
    PAINT_WASH("paint_wash", R.string.brush_family_paint),
    TEXTURES_STAMPS("textures_stamps", R.string.brush_family_textures),
}

/**
 * Brosse intégrée supplémentaire réservée au mode Atelier (hors classe [DeviceClass.MODEST]).
 * Construite uniquement à partir d'un preset moteur existant et d'un [BrushAdjustment] supporté par [BrushOverrides],
 * afin de préserver les identifiants moteur existants et la relecture des feuillets/journaux.
 */
data class AtelierBrushPreset(
    val id: String,
    @StringRes val nameRes: Int,
    val family: BrushFamily,
    val basePresetId: Int,
    val adjustment: BrushAdjustment,
    val minSizePx: Float,
    val maxSizePx: Float,
    val defaultSizePx: Float,
    val defaultOpacity: Float,
) {
    fun toBrushDescriptor(): BrushDescriptor {
        val base = getBrushDescriptor(basePresetId)
        return base.copy(
            nameRes = nameRes,
            minSizePx = minSizePx,
            maxSizePx = maxSizePx,
            defaultSizePx = defaultSizePx,
            defaultOpacity = defaultOpacity,
            defaultGrain = adjustment.grain ?: base.defaultGrain,
            defaultHardness = adjustment.hardness ?: base.defaultHardness,
            defaultSpeedSensitivity = adjustment.speedSensitivity ?: base.defaultSpeedSensitivity,
            defaultEdgeStyle = adjustment.edgeStyle ?: base.defaultEdgeStyle,
            defaultScatter = adjustment.scatter ?: base.defaultScatter,
            defaultTiltResponse = adjustment.tiltResponse ?: base.defaultTiltResponse,
            defaultFixedAspect = adjustment.fixedAspect ?: base.defaultFixedAspect,
        )
    }

    fun toCustomBrush(name: String): CustomBrush = CustomBrush(
        id = UUID.randomUUID().toString(),
        name = name,
        basePresetId = basePresetId,
        adjustment = adjustment,
        sizePx = defaultSizePx,
        opacity = defaultOpacity,
    )
}

sealed interface BrushCatalogItem {
    val family: BrushFamily

    data class Essential(
        val descriptor: BrushDescriptor,
        override val family: BrushFamily,
    ) : BrushCatalogItem

    data class Extended(
        val preset: AtelierBrushPreset,
    ) : BrushCatalogItem {
        override val family: BrushFamily get() = preset.family
    }
}

object BrushCatalog {

    val ATELIER_EXTENDED_BRUSHES: List<AtelierBrushPreset> = listOf(
        // Croquis & fusain
        AtelierBrushPreset(
            id = "atelier_pastel",
            nameRes = R.string.tool_atelier_pastel,
            family = BrushFamily.SKETCH_CHARCOAL,
            basePresetId = EsquisseConstants.BRUSH_CHARCOAL,
            adjustment = BrushAdjustment(
                grain = 0.85f,
                hardness = 0.55f,
                edgeStyle = BrushEdgeStyle.SOFT,
                tiltResponse = 0.85f,
                fixedAspect = 0.72f,
                tipShape = BrushTipShape.SQUARE,
            ),
            minSizePx = 6f,
            maxSizePx = 96f,
            defaultSizePx = 24f,
            defaultOpacity = 0.88f,
        ),
        AtelierBrushPreset(
            id = "atelier_sanguine",
            nameRes = R.string.tool_atelier_sanguine,
            family = BrushFamily.SKETCH_CHARCOAL,
            basePresetId = EsquisseConstants.BRUSH_PENCIL,
            adjustment = BrushAdjustment(
                grain = 0.75f,
                hardness = 0.68f,
                edgeStyle = BrushEdgeStyle.SOFT,
                tiltResponse = 0.90f,
                fixedAspect = 0.60f,
                tipShape = BrushTipShape.SQUARE,
            ),
            minSizePx = 2f,
            maxSizePx = 48f,
            defaultSizePx = 10f,
            defaultOpacity = 0.90f,
        ),
        AtelierBrushPreset(
            id = "atelier_dry_charcoal",
            nameRes = R.string.tool_atelier_dry_charcoal,
            family = BrushFamily.SKETCH_CHARCOAL,
            basePresetId = EsquisseConstants.BRUSH_CHARCOAL,
            adjustment = BrushAdjustment(
                grain = 0.95f,
                hardness = 0.45f,
                edgeStyle = BrushEdgeStyle.SOFT,
                tipShape = BrushTipShape.DRY,
            ),
            minSizePx = 4f,
            maxSizePx = 96f,
            defaultSizePx = 20f,
            defaultOpacity = 0.82f,
        ),
        // Encrage
        AtelierBrushPreset(
            id = "atelier_reed_pen",
            nameRes = R.string.tool_atelier_reed_pen,
            family = BrushFamily.INKING,
            basePresetId = EsquisseConstants.BRUSH_G_PEN,
            adjustment = BrushAdjustment(
                grain = 0.35f,
                hardness = 0.92f,
                edgeStyle = BrushEdgeStyle.TAPERED,
                fixedAspect = 0.45f,
                tipShape = BrushTipShape.DRY,
            ),
            minSizePx = 2f,
            maxSizePx = 36f,
            defaultSizePx = 7f,
            defaultOpacity = 1.0f,
        ),
        AtelierBrushPreset(
            id = "atelier_chisel_marker",
            nameRes = R.string.tool_atelier_chisel_marker,
            family = BrushFamily.INKING,
            basePresetId = EsquisseConstants.BRUSH_MARKER,
            adjustment = BrushAdjustment(
                hardness = 0.94f,
                edgeStyle = BrushEdgeStyle.ROUND,
                fixedAspect = 0.35f,
                tipShape = BrushTipShape.SQUARE,
            ),
            minSizePx = 6f,
            maxSizePx = 72f,
            defaultSizePx = 18f,
            defaultOpacity = 0.95f,
        ),
        // Aquarelle & gouache
        AtelierBrushPreset(
            id = "atelier_flat_bristle",
            nameRes = R.string.tool_atelier_flat_bristle,
            family = BrushFamily.PAINT_WASH,
            basePresetId = EsquisseConstants.BRUSH_GOUACHE,
            adjustment = BrushAdjustment(
                grain = 0.18f,
                hardness = 0.72f,
                edgeStyle = BrushEdgeStyle.SOFT,
                fixedAspect = 0.40f,
                tipShape = BrushTipShape.FLAT,
            ),
            minSizePx = 6f,
            maxSizePx = 128f,
            defaultSizePx = 28f,
            defaultOpacity = 0.95f,
        ),
        AtelierBrushPreset(
            id = "atelier_dry_brush",
            nameRes = R.string.tool_atelier_dry_brush,
            family = BrushFamily.PAINT_WASH,
            basePresetId = EsquisseConstants.BRUSH_BRUSH,
            adjustment = BrushAdjustment(
                grain = 0.70f,
                hardness = 0.62f,
                speedSensitivity = 0.75f,
                edgeStyle = BrushEdgeStyle.TAPERED,
                tipShape = BrushTipShape.DRY,
            ),
            minSizePx = 4f,
            maxSizePx = 96f,
            defaultSizePx = 22f,
            defaultOpacity = 0.85f,
        ),
        AtelierBrushPreset(
            id = "atelier_wet_wash",
            nameRes = R.string.tool_atelier_wet_wash,
            family = BrushFamily.PAINT_WASH,
            basePresetId = EsquisseConstants.BRUSH_WATERCOLOR,
            adjustment = BrushAdjustment(
                grain = 0.30f,
                hardness = 0.12f,
                edgeStyle = BrushEdgeStyle.ROUND,
                wetPickup = 0.55f,
            ),
            minSizePx = 10f,
            maxSizePx = 160f,
            defaultSizePx = 44f,
            defaultOpacity = 0.58f,
        ),
        // Textures & tampons
        AtelierBrushPreset(
            id = "atelier_mist_spray",
            nameRes = R.string.tool_atelier_mist_spray,
            family = BrushFamily.TEXTURES_STAMPS,
            basePresetId = EsquisseConstants.BRUSH_SPLATTER,
            adjustment = BrushAdjustment(
                grain = 0.45f,
                hardness = 0.35f,
                edgeStyle = BrushEdgeStyle.ROUND,
                scatter = 2.40f,
                fixedAspect = 0.85f,
            ),
            minSizePx = 8f,
            maxSizePx = 128f,
            defaultSizePx = 32f,
            defaultOpacity = 0.65f,
        ),
        AtelierBrushPreset(
            id = "atelier_square_stamp",
            nameRes = R.string.tool_atelier_square_stamp,
            family = BrushFamily.TEXTURES_STAMPS,
            basePresetId = EsquisseConstants.BRUSH_SPLATTER,
            adjustment = BrushAdjustment(
                hardness = 0.88f,
                edgeStyle = BrushEdgeStyle.ROUND,
                scatter = 0.90f,
                fixedAspect = 0.65f,
                tipShape = BrushTipShape.SQUARE,
            ),
            minSizePx = 6f,
            maxSizePx = 96f,
            defaultSizePx = 22f,
            defaultOpacity = 0.88f,
        ),
        AtelierBrushPreset(
            id = "atelier_textured_smudge",
            nameRes = R.string.tool_atelier_textured_smudge,
            family = BrushFamily.TEXTURES_STAMPS,
            basePresetId = EsquisseConstants.BRUSH_SMUDGE,
            adjustment = BrushAdjustment(
                grain = 0.50f,
                hardness = 0.40f,
                edgeStyle = BrushEdgeStyle.ROUND,
                tipShape = BrushTipShape.DRY,
            ),
            minSizePx = 6f,
            maxSizePx = 128f,
            defaultSizePx = 26f,
            defaultOpacity = 0.72f,
        ),
    )

    private val ESSENTIAL_FAMILIES: Map<Int, BrushFamily> = mapOf(
        EsquisseConstants.BRUSH_PENCIL to BrushFamily.SKETCH_CHARCOAL,
        EsquisseConstants.BRUSH_MECHANICAL_PENCIL to BrushFamily.SKETCH_CHARCOAL,
        EsquisseConstants.BRUSH_CHARCOAL to BrushFamily.SKETCH_CHARCOAL,
        EsquisseConstants.BRUSH_PEN to BrushFamily.INKING,
        EsquisseConstants.BRUSH_G_PEN to BrushFamily.INKING,
        EsquisseConstants.BRUSH_BRUSH_PEN to BrushFamily.INKING,
        EsquisseConstants.BRUSH_CALLIGRAPHY to BrushFamily.INKING,
        EsquisseConstants.BRUSH_MARKER to BrushFamily.INKING,
        EsquisseConstants.BRUSH_BRUSH to BrushFamily.PAINT_WASH,
        EsquisseConstants.BRUSH_GOUACHE to BrushFamily.PAINT_WASH,
        EsquisseConstants.BRUSH_WATERCOLOR to BrushFamily.PAINT_WASH,
        EsquisseConstants.BRUSH_SOFT to BrushFamily.PAINT_WASH,
        EsquisseConstants.BRUSH_AIRBRUSH to BrushFamily.TEXTURES_STAMPS,
        EsquisseConstants.BRUSH_SPLATTER to BrushFamily.TEXTURES_STAMPS,
        EsquisseConstants.BRUSH_SMUDGE to BrushFamily.TEXTURES_STAMPS,
    )

    fun familyOfPreset(brushId: Int): BrushFamily =
        ESSENTIAL_FAMILIES[brushId] ?: BrushFamily.SKETCH_CHARCOAL

    fun essentialBrushes(): List<BrushDescriptor> = ALL_BRUSHES

    fun isExtendedCatalogEnabled(isAtelierMode: Boolean, deviceClass: DeviceClass): Boolean =
        isAtelierMode && deviceClass != DeviceClass.MODEST

    fun findExtendedBrush(id: String?): AtelierBrushPreset? =
        if (id == null) null else ATELIER_EXTENDED_BRUSHES.firstOrNull { it.id == id }

    fun catalogByFamily(
        isAtelierMode: Boolean,
        deviceClass: DeviceClass,
        familyFilter: BrushFamily? = null,
    ): Map<BrushFamily, List<BrushCatalogItem>> {
        val includeExtended = isExtendedCatalogEnabled(isAtelierMode, deviceClass)
        val families = if (familyFilter != null) listOf(familyFilter) else BrushFamily.entries
        val grouped = linkedMapOf<BrushFamily, List<BrushCatalogItem>>()
        for (family in families) {
            val items = buildList {
                ALL_BRUSHES
                    .filter { familyOfPreset(it.id) == family }
                    .forEach { add(BrushCatalogItem.Essential(it, family)) }
                if (includeExtended) {
                    ATELIER_EXTENDED_BRUSHES
                        .filter { it.family == family }
                        .forEach { add(BrushCatalogItem.Extended(it)) }
                }
            }
            if (items.isNotEmpty()) {
                grouped[family] = items
            }
        }
        return grouped
    }
}
