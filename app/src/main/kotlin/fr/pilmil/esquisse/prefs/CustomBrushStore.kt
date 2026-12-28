package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.engine.BrushDynamics
import fr.pilmil.esquisse.engine.ColorShift
import fr.pilmil.esquisse.engine.BrushOverrides
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.library.SimpleJson
import java.io.File
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.UUID

enum class BrushEdgeStyle(val engineValue: Int, val wireName: String) {
    ROUND(1, "round"),
    SOFT(2, "soft"),
    TAPERED(3, "tapered");

    companion object {
        fun fromWire(raw: String?): BrushEdgeStyle? =
            entries.firstOrNull { it.wireName.equals(raw, ignoreCase = true) }

        fun fromEngine(v: Int): BrushEdgeStyle? =
            entries.firstOrNull { it.engineValue == v }
    }
}

enum class BrushTipShape(val engineValue: Int, val wireName: String) {
    CIRCLE(0, "circle"),
    FLAT(EsquisseConstants.BRUSH_TIP_FLAT, "flat"),
    SQUARE(EsquisseConstants.BRUSH_TIP_SQUARE, "square"),
    DRY(EsquisseConstants.BRUSH_TIP_DRY, "dry");

    companion object {
        fun fromWire(raw: String?): BrushTipShape? = entries.firstOrNull { it.wireName == raw }
    }
}

/**
 * Réglages utilisateur appliqués par-dessus un preset de brosse.
 * `null` signifie « conserver la valeur d'origine du preset ».
 */
data class BrushAdjustment(
    val grain: Float? = null,
    val hardness: Float? = null,
    val speedSensitivity: Float? = null,
    val edgeStyle: BrushEdgeStyle? = null,
    val scatter: Float? = null,
    val tiltResponse: Float? = null,
    val fixedAspect: Float? = null,
    val tipShape: BrushTipShape? = null,
    val wetPickup: Float? = null,
    /** Dynamique étendue (jitters, contour, double pointe, gamma, pointe bitmap) ; `null` = celle du preset. */
    val dynamics: BrushDynamics? = null,
) {
    val isDefault: Boolean
        get() = grain == null && hardness == null && speedSensitivity == null &&
            edgeStyle == null && scatter == null && tiltResponse == null && fixedAspect == null && tipShape == null &&
            wetPickup == null && toDynamics() == null

    fun toDynamics(): BrushDynamics? = dynamics?.takeUnless { it.isNeutral }

    fun toOverrides(): BrushOverrides? {
        if (copy(dynamics = null).isDefault) return null
        return BrushOverrides(
            grainStrength = grain ?: -1f,
            hardness = hardness ?: -1f,
            speedSensitivity = speedSensitivity ?: -1f,
            startStyle = edgeStyle?.engineValue ?: -1,
            endStyle = edgeStyle?.engineValue ?: -1,
            scatter = scatter ?: -1f,
            tiltResponse = tiltResponse ?: -1f,
            fixedAspect = fixedAspect ?: -1f,
            tipShape = tipShape?.engineValue ?: -1,
            wetPickup = wetPickup ?: 0f,
        )
    }
}

data class CustomBrush(
    val id: String,
    val name: String,
    val basePresetId: Int,
    val adjustment: BrushAdjustment,
    val sizePx: Float? = null,
    val opacity: Float? = null,
)

/**
 * Stockage atomique des brosses personnelles (`brushes.json`) et import/export `.esqbrush`.
 */
class CustomBrushStore(private val file: File) {

    fun loadAll(): List<CustomBrush> {
        if (!file.exists()) return emptyList()
        val text = runCatching { file.readText(Charsets.UTF_8) }.getOrNull() ?: return emptyList()
        val root = SimpleJson.parseObjectOrNull(text) ?: return emptyList()
        val version = (root["version"] as? Number)?.toInt() ?: return emptyList()
        if (version != FORMAT_VERSION) return emptyList()
        val list = root["brushes"] as? List<*> ?: return emptyList()
        return list.mapNotNull { item ->
            val map = item as? Map<*, *> ?: return@mapNotNull null
            decodeCustomBrush(map)
        }.take(MAX_CUSTOM_BRUSHES)
    }

    fun saveAll(brushes: List<CustomBrush>): Boolean {
        val bounded = brushes.take(MAX_CUSTOM_BRUSHES)
        val root = mapOf(
            "version" to FORMAT_VERSION,
            "brushes" to bounded.map { encodeCustomBrush(it, includeId = true) },
        )
        return writeAtomic(SimpleJson.formatObject(root))
    }

    fun addOrUpdate(brush: CustomBrush): List<CustomBrush>? {
        val current = loadAll().toMutableList()
        val idx = current.indexOfFirst { it.id == brush.id }
        if (idx >= 0) {
            current[idx] = brush
        } else {
            if (current.size >= MAX_CUSTOM_BRUSHES) return null
            current.add(brush)
        }
        return if (saveAll(current)) current else null
    }

    fun delete(brushId: String): List<CustomBrush> {
        val updated = loadAll().filterNot { it.id == brushId }
        saveAll(updated)
        return updated
    }

    private fun writeAtomic(content: String): Boolean {
        return runCatching {
            file.parentFile?.mkdirs()
            val tmp = File(file.parentFile, "${file.name}.tmp.${UUID.randomUUID()}")
            tmp.writeText(content, Charsets.UTF_8)
            Files.move(tmp.toPath(), file.toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE)
            true
        }.getOrElse {
            // Fallback si ATOMIC_MOVE n'est pas supporté sur le système de fichiers cible
            runCatching {
                file.parentFile?.mkdirs()
                val tmp = File(file.parentFile, "${file.name}.tmp.${UUID.randomUUID()}")
                tmp.writeText(content, Charsets.UTF_8)
                Files.move(tmp.toPath(), file.toPath(), StandardCopyOption.REPLACE_EXISTING)
                true
            }.getOrDefault(false)
        }
    }

    companion object {
        const val FORMAT_VERSION = 1
        const val MAX_CUSTOM_BRUSHES = 24
        const val MAX_NAME_LENGTH = 40

        private val VALID_BASE_PRESETS = setOf(
            EsquisseConstants.BRUSH_PENCIL,
            EsquisseConstants.BRUSH_PEN,
            EsquisseConstants.BRUSH_BRUSH,
            EsquisseConstants.BRUSH_MARKER,
            EsquisseConstants.BRUSH_SOFT,
            EsquisseConstants.BRUSH_WATERCOLOR,
            EsquisseConstants.BRUSH_SMUDGE,
            EsquisseConstants.BRUSH_CHARCOAL,
            EsquisseConstants.BRUSH_BRUSH_PEN,
            EsquisseConstants.BRUSH_GOUACHE,
            EsquisseConstants.BRUSH_AIRBRUSH,
            EsquisseConstants.BRUSH_G_PEN,
            EsquisseConstants.BRUSH_MECHANICAL_PENCIL,
            EsquisseConstants.BRUSH_CALLIGRAPHY,
            EsquisseConstants.BRUSH_SPLATTER,
        )

        fun isValidBasePreset(presetId: Int): Boolean = presetId in VALID_BASE_PRESETS

        fun encodeEsqBrush(brush: CustomBrush): String =
            SimpleJson.formatObject(encodeCustomBrush(brush, includeId = false))

        fun decodeEsqBrush(jsonText: String): CustomBrush? {
            val map = SimpleJson.parseObjectOrNull(jsonText) ?: return null
            val version = (map["version"] as? Number)?.toInt() ?: return null
            if (version != FORMAT_VERSION) return null
            return decodeCustomBrush(map, generateIdIfMissing = true)
        }

        private fun encodeCustomBrush(brush: CustomBrush, includeId: Boolean): Map<String, Any?> {
            val out = linkedMapOf<String, Any?>(
                "version" to FORMAT_VERSION,
                "nom" to brush.name.trim().take(MAX_NAME_LENGTH),
                "base" to brush.basePresetId,
            )
            if (includeId) {
                out["id"] = brush.id
            }
            brush.adjustment.grain?.let { out["grain"] = it }
            brush.adjustment.hardness?.let { out["durete"] = it }
            brush.adjustment.speedSensitivity?.let { out["vitesse"] = it }
            brush.adjustment.edgeStyle?.let { out["effilement"] = it.wireName }
            brush.adjustment.scatter?.let { out["dispersion"] = it }
            brush.adjustment.tiltResponse?.let { out["inclinaison"] = it }
            brush.adjustment.fixedAspect?.let { out["aplatissement"] = it }
            brush.adjustment.tipShape?.let { tip ->
                if (tip == BrushTipShape.DRY) out["pointeSeche"] = true else out["pointe"] = tip.wireName
            }
            brush.adjustment.wetPickup?.let { out["melangeHumide"] = it }
            brush.adjustment.toDynamics()?.let { out["dynamique"] = encodeDynamics(it, includeTip = includeId) }
            brush.sizePx?.let { out["taille"] = it }
            brush.opacity?.let { out["opacite"] = it }
            return out
        }

        private fun decodeCustomBrush(
            map: Map<*, *>,
            generateIdIfMissing: Boolean = false,
        ): CustomBrush? {
            val rawName = (map["nom"] as? String)?.trim() ?: return null
            if (rawName.isEmpty() || rawName.length > MAX_NAME_LENGTH) return null
            val base = (map["base"] as? Number)?.toInt() ?: return null
            if (!isValidBasePreset(base)) return null

            val id = (map["id"] as? String)?.takeIf { it.isNotBlank() }
                ?: if (generateIdIfMissing) UUID.randomUUID().toString() else return null

            val grain = readUnitFloat(map["grain"]) ?: return null
            val hardness = readUnitFloat(map["durete"]) ?: return null
            val speed = readBoundedFloat(map["vitesse"], 0.05f, 3.0f) ?: return null
            val edgeRaw = map["effilement"]
            val edgeStyle = if (edgeRaw == null) {
                null
            } else {
                BrushEdgeStyle.fromWire(edgeRaw as? String) ?: return null
            }
            val scatter = readBoundedFloat(map["dispersion"], 0f, 4.0f) ?: return null
            val tilt = readUnitFloat(map["inclinaison"]) ?: return null
            val aspect = readBoundedFloat(map["aplatissement"], 0.05f, 1.0f) ?: return null
            val sizePx = readBoundedFloat(map["taille"], 1f, 320f) ?: return null
            val opacity = readUnitFloat(map["opacite"]) ?: return null
            val wetPickup = readUnitFloat(map["melangeHumide"]) ?: return null
            val dynamics = when (val raw = map["dynamique"]) {
                null -> null
                else -> decodeDynamics(raw as? Map<*, *> ?: return null) ?: return null
            }

            val tip = when (val rawTip = map["pointe"]) {
                null -> BrushTipShape.DRY.takeIf { map["pointeSeche"] == true }
                else -> BrushTipShape.fromWire(rawTip as? String) ?: return null
            }
            return CustomBrush(
                id = id,
                name = rawName,
                basePresetId = base,
                adjustment = BrushAdjustment(
                    grain = grain.value,
                    hardness = hardness.value,
                    speedSensitivity = speed.value,
                    edgeStyle = edgeStyle,
                    scatter = scatter.value,
                    tiltResponse = tilt.value,
                    fixedAspect = aspect.value,
                    tipShape = tip,
                    wetPickup = wetPickup.value,
                    dynamics = dynamics,
                ),
                sizePx = sizePx.value,
                opacity = opacity.value,
            )
        }

        // La pointe bitmap reste dans l'appareil : un `.esqbrush` partagé n'en porte que la référence locale.
        private fun encodeDynamics(d: BrushDynamics, includeTip: Boolean): Map<String, Any?> {
            val n = BrushDynamics.NEUTRAL
            val out = linkedMapOf<String, Any?>()
            if (d.spacingRatio >= 0f) out["espacement"] = d.spacingRatio
            if (d.hueJitter != n.hueJitter) out["teinte"] = d.hueJitter
            if (d.satJitter != n.satJitter) out["saturation"] = d.satJitter
            if (d.lightJitter != n.lightJitter) out["clarte"] = d.lightJitter
            if (d.opacityJitter != n.opacityJitter) out["opacite"] = d.opacityJitter
            if (d.contourNoise != n.contourNoise) out["contour"] = d.contourNoise
            if (d.dualTipShape != n.dualTipShape) {
                out["doublePointe"] = d.dualTipShape
                out["doubleEchelle"] = d.dualTipScale
                out["doubleForce"] = d.dualTipStrength
            }
            if (d.strokeColor != n.strokeColor) out["couleurTrait"] = d.strokeColor.toList()
            if (d.pressureColor != n.pressureColor) out["couleurPression"] = d.pressureColor.toList()
            if (d.tiltColor != n.tiltColor) out["couleurInclinaison"] = d.tiltColor.toList()
            if (d.speedColor != n.speedColor) out["couleurVitesse"] = d.speedColor.toList()
            if (d.dualGrain != n.dualGrain) out["doubleGrain"] = d.dualGrain
            if (d.dualGrainScale != n.dualGrainScale) out["doubleGrainEchelle"] = d.dualGrainScale
            if (d.pressureGamma != n.pressureGamma) out["gammaPression"] = d.pressureGamma
            if (d.liftTaper != n.liftTaper) out["leveePointe"] = d.liftTaper
            if (d.spectralMix) out["melangeSpectral"] = true
            if (d.dryAccumulation) out["brosseSeche"] = true
            if (d.wetEvolve) out["melangeEvolutif"] = true
            if (includeTip && d.bitmapTipId >= 0) out["pointeBitmap"] = d.bitmapTipId
            return out
        }

        private fun decodeDynamics(map: Map<*, *>): BrushDynamics? {
            val spacing = readBoundedFloat(
                map["espacement"], BrushDynamics.SPACING_MIN, BrushDynamics.SPACING_MAX,
            ) ?: return null
            val hue = readUnitFloat(map["teinte"]) ?: return null
            val sat = readUnitFloat(map["saturation"]) ?: return null
            val light = readUnitFloat(map["clarte"]) ?: return null
            val opacity = readUnitFloat(map["opacite"]) ?: return null
            val contour = readUnitFloat(map["contour"]) ?: return null
            val dualScale = readBoundedFloat(
                map["doubleEchelle"], BrushDynamics.DUAL_SCALE_MIN, BrushDynamics.DUAL_SCALE_MAX,
            ) ?: return null
            val dualStrength = readUnitFloat(map["doubleForce"]) ?: return null
            val gamma = readBoundedFloat(
                map["gammaPression"], BrushDynamics.GAMMA_MIN, BrushDynamics.GAMMA_MAX,
            ) ?: return null
            val strokeColor = readColorShift(map["couleurTrait"], 0f) ?: return null
            val pressureColor = readColorShift(map["couleurPression"], -1f) ?: return null
            val tiltColor = readColorShift(map["couleurInclinaison"], -1f) ?: return null
            val speedColor = readColorShift(map["couleurVitesse"], -1f) ?: return null
            val dualGrain = readUnitFloat(map["doubleGrain"]) ?: return null
            val grainScale = readBoundedFloat(
                map["doubleGrainEchelle"], BrushDynamics.DUAL_GRAIN_SCALE_MIN, BrushDynamics.DUAL_GRAIN_SCALE_MAX,
            ) ?: return null
            val lift = readUnitFloat(map["leveePointe"]) ?: return null
            val dualShape = (map["doublePointe"] as? Number)?.toInt()?.takeIf { it in 0..3 }
            val tip = (map["pointeBitmap"] as? Number)?.toInt()?.takeIf { it >= 0 }
            val n = BrushDynamics.NEUTRAL
            return BrushDynamics(
                spacingRatio = spacing.value ?: n.spacingRatio,
                hueJitter = hue.value ?: n.hueJitter,
                satJitter = sat.value ?: n.satJitter,
                lightJitter = light.value ?: n.lightJitter,
                opacityJitter = opacity.value ?: n.opacityJitter,
                contourNoise = contour.value ?: n.contourNoise,
                dualTipShape = dualShape ?: n.dualTipShape,
                dualTipScale = dualScale.value ?: n.dualTipScale,
                dualTipStrength = dualStrength.value ?: n.dualTipStrength,
                pressureGamma = gamma.value ?: n.pressureGamma,
                bitmapTipId = tip ?: n.bitmapTipId,
                strokeColor = strokeColor,
                pressureColor = pressureColor,
                tiltColor = tiltColor,
                speedColor = speedColor,
                dualGrain = dualGrain.value ?: n.dualGrain,
                dualGrainScale = grainScale.value ?: n.dualGrainScale,
                liftTaper = lift.value ?: n.liftTaper,
                spectralMix = map["melangeSpectral"] == true,
                dryAccumulation = map["brosseSeche"] == true,
                wetEvolve = map["melangeEvolutif"] == true,
            )
        }

        private fun ColorShift.toList(): List<Float> = listOf(hue, sat, light)

        private fun readColorShift(raw: Any?, min: Float): ColorShift? {
            if (raw == null) return ColorShift.NONE
            val values = (raw as? List<*>)?.takeIf { it.size == 3 } ?: return null
            val read = values.map { readBoundedFloat(it, min, 1f)?.value ?: return null }
            return ColorShift(read[0], read[1], read[2])
        }

        private data class OptionalFloat(val value: Float?)

        private fun readUnitFloat(raw: Any?): OptionalFloat? = readBoundedFloat(raw, 0f, 1f)

        private fun readBoundedFloat(raw: Any?, min: Float, max: Float): OptionalFloat? {
            if (raw == null) return OptionalFloat(null)
            val num = raw as? Number ?: return null
            val f = num.toFloat()
            if (!f.isFinite() || f < min || f > max) return null
            return OptionalFloat(f)
        }
    }
}
