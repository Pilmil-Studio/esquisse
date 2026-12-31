package fr.pilmil.esquisse.brush

import androidx.annotation.StringRes
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.BrushDynamics
import fr.pilmil.esquisse.engine.ColorShift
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

/** Seconde pointe qui module la première. */
data class DualTip(val shape: BrushTipShape, val scale: Float, val strength: Float)

/**
 * Résumé lisible de la dynamique d'une brosse, pour l'afficher ou la comparer. Une réponse absente du préréglage est celle
 * de la brosse de base.
 */
data class BrushDynamicsProfile(
    /** Exposant de la réponse à la pression : sous 1, une pression légère marque davantage. */
    val pressureGamma: Float,
    val velocityResponse: Float,
    val tiltResponse: Float,
    val hueJitter: Float,
    val saturationJitter: Float,
    val lightnessJitter: Float,
    val contourNoise: Float,
    val dualTip: DualTip?,
    /** La couleur varie d'un trait à l'autre ou suit la pression, l'inclinaison ou la vitesse. */
    val hasColorShift: Boolean = false,
) {
    val hasColorJitter: Boolean
        get() = hasColorShift || hueJitter > 0f || saturationJitter > 0f || lightnessJitter > 0f

    companion object {
        fun of(adjustment: BrushAdjustment, base: BrushDescriptor): BrushDynamicsProfile {
            val d = adjustment.dynamics ?: BrushDynamics.NEUTRAL
            return BrushDynamicsProfile(
                pressureGamma = d.pressureGamma,
                velocityResponse = adjustment.speedSensitivity ?: base.defaultSpeedSensitivity,
                tiltResponse = adjustment.tiltResponse ?: base.defaultTiltResponse,
                hueJitter = d.hueJitter,
                saturationJitter = d.satJitter,
                lightnessJitter = d.lightJitter,
                contourNoise = d.contourNoise,
                dualTip = BrushTipShape.entries.firstOrNull { it.engineValue == d.dualTipShape && d.dualTipStrength > 0f }
                    ?.let { DualTip(it, d.dualTipScale, d.dualTipStrength) },
                hasColorShift = listOf(d.strokeColor, d.pressureColor, d.tiltColor, d.speedColor)
                    .any { it != ColorShift.NONE },
            )
        }
    }
}

/** Brosse ouverte dans l'éditeur. */
sealed interface BrushEditSource {
    /** Brosse essentielle du Carnet. */
    data class Essential(val presetId: Int) : BrushEditSource
    data class Extended(val preset: AtelierBrushPreset) : BrushEditSource
    data class Custom(val brush: CustomBrush) : BrushEditSource
}

/** Ce que l'enregistrement de l'éditeur doit écrire. */
sealed interface BrushEditResult {
    /** Réglage personnel d'une brosse essentielle, réversible : la brosse livrée reste intacte. */
    data class AdjustEssential(val presetId: Int, val adjustment: BrushAdjustment) : BrushEditResult
    data class SaveCustom(val brush: CustomBrush) : BrushEditResult
}

/** Une famille du catalogue, brosses essentielles d'abord. */
data class BrushFamilySection(
    val family: BrushFamily,
    val essentials: List<BrushDescriptor>,
    val extended: List<AtelierBrushPreset>,
)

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
    val dynamicsProfile: BrushDynamicsProfile
        get() = BrushDynamicsProfile.of(adjustment, getBrushDescriptor(basePresetId))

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

    /** Jeu léger affiché directement en mode Carnet (les autres brosses essentielles restent repliées). */
    val CARNET_CORE_BRUSH_IDS: Set<Int> = linkedSetOf(
        EsquisseConstants.BRUSH_PENCIL,
        EsquisseConstants.BRUSH_PEN,
        EsquisseConstants.BRUSH_BRUSH,
        EsquisseConstants.BRUSH_MARKER,
        EsquisseConstants.BRUSH_SOFT,
        EsquisseConstants.BRUSH_WATERCOLOR,
        EsquisseConstants.BRUSH_SMUDGE,
    )

    val ATELIER_EXTENDED_BRUSHES: List<AtelierBrushPreset> = listOf(
        // Croquis & fusain (4)
        AtelierBrushPreset(
            id = "atelier_graphite_6b",
            nameRes = R.string.tool_atelier_graphite_6b,
            family = BrushFamily.SKETCH_CHARCOAL,
            basePresetId = EsquisseConstants.BRUSH_PENCIL,
            adjustment = BrushAdjustment(
                grain = 0.90f,
                hardness = 0.52f,
                edgeStyle = BrushEdgeStyle.SOFT,
                tiltResponse = 0.95f,
                fixedAspect = 0.78f,
                dynamics = BrushDynamics(contourNoise = 0.14f, pressureGamma = 0.85f),
            ),
            minSizePx = 2f,
            maxSizePx = 48f,
            defaultSizePx = 12f,
            defaultOpacity = 0.92f,
        ),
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
                dynamics = BrushDynamics(lightJitter = 0.05f, contourNoise = 0.18f),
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
                dynamics = BrushDynamics(hueJitter = 0.02f, contourNoise = 0.12f, pressureGamma = 1.15f),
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
                dynamics = BrushDynamics(contourNoise = 0.30f, dualTipShape = BrushTipShape.DRY.engineValue, dualTipScale = 1.6f, dualTipStrength = 0.35f),
            ),
            minSizePx = 4f,
            maxSizePx = 96f,
            defaultSizePx = 20f,
            defaultOpacity = 0.82f,
        ),
        // Encrage (4)
        AtelierBrushPreset(
            id = "atelier_technical_pen",
            nameRes = R.string.tool_atelier_technical_pen,
            family = BrushFamily.INKING,
            basePresetId = EsquisseConstants.BRUSH_PEN,
            adjustment = BrushAdjustment(
                grain = 0.0f,
                hardness = 0.98f,
                speedSensitivity = 0.20f,
                edgeStyle = BrushEdgeStyle.ROUND,
            ),
            minSizePx = 1f,
            maxSizePx = 24f,
            defaultSizePx = 3f,
            defaultOpacity = 1.0f,
        ),
        AtelierBrushPreset(
            id = "atelier_dry_ink_brush",
            nameRes = R.string.tool_atelier_dry_ink_brush,
            family = BrushFamily.INKING,
            basePresetId = EsquisseConstants.BRUSH_BRUSH_PEN,
            adjustment = BrushAdjustment(
                grain = 0.55f,
                hardness = 0.86f,
                edgeStyle = BrushEdgeStyle.TAPERED,
                tipShape = BrushTipShape.DRY,
                dynamics = BrushDynamics(
                    contourNoise = 0.24f,
                    dualTipShape = BrushTipShape.DRY.engineValue,
                    dualTipScale = 1.35f,
                    dualTipStrength = 0.35f,
                ),
            ),
            minSizePx = 2f,
            maxSizePx = 48f,
            defaultSizePx = 14f,
            defaultOpacity = 0.96f,
        ),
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
                dynamics = BrushDynamics(contourNoise = 0.08f, pressureGamma = 0.80f),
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
        // Aquarelle & gouache (4)
        AtelierBrushPreset(
            id = "atelier_impasto_gouache",
            nameRes = R.string.tool_atelier_impasto_gouache,
            family = BrushFamily.PAINT_WASH,
            basePresetId = EsquisseConstants.BRUSH_GOUACHE,
            adjustment = BrushAdjustment(
                grain = 0.42f,
                hardness = 0.78f,
                edgeStyle = BrushEdgeStyle.SOFT,
                fixedAspect = 0.52f,
                tipShape = BrushTipShape.FLAT,
                wetPickup = 0.40f,
                dynamics = BrushDynamics(lightJitter = 0.05f, satJitter = 0.03f, contourNoise = 0.10f),
            ),
            minSizePx = 6f,
            maxSizePx = 128f,
            defaultSizePx = 30f,
            defaultOpacity = 0.98f,
        ),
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
                dynamics = BrushDynamics(lightJitter = 0.04f, satJitter = 0.04f),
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
                dynamics = BrushDynamics(contourNoise = 0.20f, dualTipShape = BrushTipShape.DRY.engineValue, dualTipScale = 1.4f, dualTipStrength = 0.40f),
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
        // Textures & tampons (4)
        AtelierBrushPreset(
            id = "atelier_sponge_texture",
            nameRes = R.string.tool_atelier_sponge_texture,
            family = BrushFamily.TEXTURES_STAMPS,
            basePresetId = EsquisseConstants.BRUSH_SPLATTER,
            adjustment = BrushAdjustment(
                grain = 0.78f,
                hardness = 0.50f,
                edgeStyle = BrushEdgeStyle.SOFT,
                scatter = 1.85f,
                tipShape = BrushTipShape.DRY,
                dynamics = BrushDynamics(
                    lightJitter = 0.08f,
                    opacityJitter = 0.30f,
                    dualTipShape = BrushTipShape.DRY.engineValue,
                    dualTipScale = 1.75f,
                    dualTipStrength = 0.45f,
                ),
            ),
            minSizePx = 8f,
            maxSizePx = 128f,
            defaultSizePx = 36f,
            defaultOpacity = 0.72f,
        ),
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
                dynamics = BrushDynamics(lightJitter = 0.06f, opacityJitter = 0.25f),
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

    /** Brosse livrée avec le Carnet : son préréglage n'est jamais remplacé. */
    fun isProtectedPreset(presetId: Int): Boolean = presetId in ESSENTIAL_FAMILIES

    /** Identifiant réservé aux brosses livrées : une brosse personnelle ne peut pas le prendre. */
    fun isReservedId(id: String): Boolean = findExtendedBrush(id) != null

    /**
     * Destination d'une modification faite dans l'éditeur. Une brosse Atelier partage l'identifiant moteur d'une brosse
     * essentielle : l'enregistrer comme réglage de cet identifiant changerait la brosse du Carnet. Elle devient donc
     * toujours une nouvelle brosse personnelle.
     */
    fun resolveEdit(source: BrushEditSource, adjustment: BrushAdjustment, name: String): BrushEditResult = when (source) {
        is BrushEditSource.Essential -> BrushEditResult.AdjustEssential(source.presetId, adjustment)
        is BrushEditSource.Extended ->
            BrushEditResult.SaveCustom(source.preset.toCustomBrush(name).copy(adjustment = adjustment))
        is BrushEditSource.Custom -> {
            val id = source.brush.id.takeUnless(::isReservedId) ?: UUID.randomUUID().toString()
            BrushEditResult.SaveCustom(source.brush.copy(id = id, name = name, adjustment = adjustment))
        }
    }

    /** Familles de l'Atelier avec leurs brosses ; sans brosses étendues en Carnet et sur un appareil modeste. */
    fun familySections(isAtelierMode: Boolean, deviceClass: DeviceClass): List<BrushFamilySection> =
        catalogByFamily(isAtelierMode, deviceClass).map { (family, items) ->
            BrushFamilySection(
                family = family,
                essentials = items.filterIsInstance<BrushCatalogItem.Essential>().map { it.descriptor },
                extended = items.filterIsInstance<BrushCatalogItem.Extended>().map { it.preset },
            )
        }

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
