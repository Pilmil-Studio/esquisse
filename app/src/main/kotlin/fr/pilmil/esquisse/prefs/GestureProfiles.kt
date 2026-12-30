package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.input.PressureCurve
import java.net.URLDecoder
import java.net.URLEncoder

/** Réglages de tracé portés par un profil : lissage des tremblements (0 à 100 %) et courbe de pression. */
data class DrawingSettings(
    val stabilizationPct: Float,
    val pressureCurve: PressureCurve,
    /** Plage de vitesse (dp/ms) de la pression simulée au doigt, issue de la calibration ; 0 = moteur par défaut. */
    val simSpeedMin: Float = 0f,
    val simSpeedRange: Float = 0f,
)

/** Calibration appliquée à un profil : réglages d'avant (pour rétablir) et plage de vitesse mesurée. */
data class Calibration(
    val previousStabilizationPct: Float,
    val previousMinP: Float,
    val previousMaxP: Float,
    val simSpeedMin: Float = 0f,
    val simSpeedRange: Float = 0f,
)

/** Mesures d'une calibration ; null = non mesuré ou rien à changer. */
data class CalibrationMeasure(
    val stabilizationPct: Int? = null,
    val pressureBounds: Pair<Float, Float>? = null,
    val simSpeed: Pair<Float, Float>? = null,
) {
    val isEmpty: Boolean get() = stabilizationPct == null && pressureBounds == null && simSpeed == null

    /** Bornes telles qu'elles seront enregistrées : [PressureCurve] les ramène dans sa plage. */
    val effectivePressureBounds: Pair<Float, Float>?
        get() = pressureBounds?.let { (lo, hi) ->
            PressureCurve.LINEAR.withBounds(lo, hi).let { it.minP to it.maxP }
        }
}

data class GestureProfile(
    val id: String,
    val name: String,
    val stabilizationPct: Float,
    val pressureCurve: PressureCurve,
    val calibration: Calibration? = null,
) {
    val settings: DrawingSettings
        get() = DrawingSettings(
            stabilizationPct,
            pressureCurve,
            calibration?.simSpeedMin ?: 0f,
            calibration?.simSpeedRange ?: 0f,
        )
}

/**
 * Profils de geste nommés, un pour le doigt et un pour le stylet (peuvent être le même). Modèle pur : chaque
 * opération renvoie une nouvelle valeur, la liste n'est jamais vide et les deux profils actifs existent toujours.
 */
data class GestureProfiles(
    val profiles: List<GestureProfile>,
    val activeForFinger: String,
    val activeForStylus: String,
) {
    val canDelete: Boolean get() = profiles.size > 1

    /** Profil dont les valeurs sont recopiées dans les anciennes clés (relues par une version précédente). */
    val mirrorProfile: GestureProfile get() = byId(DEFAULT_ID) ?: profiles.first()

    fun byId(id: String): GestureProfile? = profiles.firstOrNull { it.id == id }

    fun activeId(isStylus: Boolean): String = if (isStylus) activeForStylus else activeForFinger

    fun effectiveFor(isStylus: Boolean): GestureProfile = byId(activeId(isStylus)) ?: profiles.first()

    fun withSettings(id: String, settings: DrawingSettings): GestureProfiles = copy(
        profiles = profiles.map {
            if (it.id == id) {
                it.copy(
                    stabilizationPct = settings.stabilizationPct.coerceIn(0f, 100f),
                    pressureCurve = settings.pressureCurve,
                )
            } else {
                it
            }
        },
    )

    /** Applique les mesures au profil [id] ; les réglages d'avant la première calibration restent rétablissables. */
    fun calibrated(id: String, measure: CalibrationMeasure): GestureProfiles {
        if (measure.isEmpty) return this
        return copy(
            profiles = profiles.map { p ->
                if (p.id != id) return@map p
                val before = p.calibration ?: Calibration(
                    p.stabilizationPct,
                    p.pressureCurve.minP,
                    p.pressureCurve.maxP,
                )
                p.copy(
                    stabilizationPct = measure.stabilizationPct?.toFloat() ?: p.stabilizationPct,
                    pressureCurve = measure.pressureBounds?.let { (lo, hi) -> p.pressureCurve.withBounds(lo, hi) }
                        ?: p.pressureCurve,
                    calibration = measure.simSpeed?.let { (min, range) ->
                        before.copy(simSpeedMin = min, simSpeedRange = range)
                    } ?: before,
                )
            },
        )
    }

    /** Annule la calibration : lissage et bornes d'avant, pression simulée par défaut. */
    fun restored(id: String): GestureProfiles = copy(
        profiles = profiles.map { p ->
            val before = p.calibration
            if (p.id != id || before == null) return@map p
            p.copy(
                stabilizationPct = before.previousStabilizationPct,
                pressureCurve = p.pressureCurve.withBounds(before.previousMinP, before.previousMaxP),
                calibration = null,
            )
        },
    )

    /** Nouveau profil recopié depuis [sourceId] (ou le premier) ; il n'est affecté à aucun outil. */
    fun created(name: String, sourceId: String? = null): GestureProfiles {
        if (profiles.size >= MAX_PROFILES) return this
        val source = sourceId?.let(::byId) ?: profiles.first()
        val next = (profiles.mapNotNull { it.id.removePrefix("p").toIntOrNull() }.maxOrNull() ?: 0) + 1
        val fresh = source.copy(id = "p$next", name = cleanName(name, "Profil $next"))
        return copy(profiles = profiles + fresh)
    }

    fun renamed(id: String, name: String): GestureProfiles {
        val current = byId(id) ?: return this
        val clean = cleanName(name, current.name)
        return copy(profiles = profiles.map { if (it.id == id) it.copy(name = clean) else it })
    }

    /** Refusé (valeur inchangée) pour le dernier profil ; les outils qui l'utilisaient passent au premier restant. */
    fun deleted(id: String): GestureProfiles {
        if (!canDelete || byId(id) == null) return this
        val rest = profiles.filterNot { it.id == id }
        val fallback = rest.first().id
        return GestureProfiles(
            rest,
            if (activeForFinger == id) fallback else activeForFinger,
            if (activeForStylus == id) fallback else activeForStylus,
        )
    }

    /** Ne touche qu'à l'outil demandé. */
    fun selected(isStylus: Boolean, id: String): GestureProfiles {
        if (byId(id) == null) return this
        return if (isStylus) copy(activeForStylus = id) else copy(activeForFinger = id)
    }

    fun encode(): String = buildString {
        append(FORMAT_TAG).append(";F=").append(activeForFinger).append(";S=").append(activeForStylus)
        profiles.forEach { p ->
            append(";P=").append(p.id).append(',')
                .append(URLEncoder.encode(p.name, "UTF-8")).append(',')
                .append(p.stabilizationPct).append(',')
                .append(p.pressureCurve.x).append(',').append(p.pressureCurve.y).append(',')
                .append(p.pressureCurve.minP).append(',').append(p.pressureCurve.maxP)
        }
        // Segment à part : une version antérieure l'ignore et garde les profils.
        profiles.forEach { p ->
            val c = p.calibration ?: return@forEach
            append(";C=").append(p.id).append(',').append(c.previousStabilizationPct).append(',')
                .append(c.previousMinP).append(',').append(c.previousMaxP).append(',')
                .append(c.simSpeedMin).append(',').append(c.simSpeedRange)
        }
    }

    companion object {
        const val DEFAULT_ID = "default"
        const val MAX_PROFILES = 12
        private const val FORMAT_TAG = "P1"
        private const val MAX_NAME = 24

        private fun cleanName(raw: String, fallback: String): String =
            raw.trim().take(MAX_NAME).ifBlank { fallback }

        /** Migration : un profil « par défaut » issu des anciennes clés, affecté au doigt et au stylet. */
        fun migrated(
            stabilizationPct: Float,
            pressureCurve: PressureCurve,
            defaultName: String = "Par défaut",
        ): GestureProfiles = GestureProfiles(
            profiles = listOf(GestureProfile(DEFAULT_ID, defaultName, stabilizationPct.coerceIn(0f, 100f), pressureCurve)),
            activeForFinger = DEFAULT_ID,
            activeForStylus = DEFAULT_ID,
        )

        /** Tolérant : absent ou corrompu, on retombe sur la migration des anciennes valeurs. */
        fun decode(
            raw: String?,
            legacyStabilizationPct: Float,
            legacyCurve: PressureCurve,
            defaultName: String = "Par défaut",
        ): GestureProfiles {
            val fallback = migrated(legacyStabilizationPct, legacyCurve, defaultName)
            if (raw.isNullOrBlank()) return fallback
            val parts = raw.split(';')
            if (parts.firstOrNull() != FORMAT_TAG) return fallback
            var finger = ""
            var stylus = ""
            val list = mutableListOf<GestureProfile>()
            val calibrations = mutableMapOf<String, Calibration>()
            for (part in parts.drop(1)) {
                when {
                    part.startsWith("F=") -> finger = part.substring(2)
                    part.startsWith("S=") -> stylus = part.substring(2)
                    part.startsWith("P=") -> decodeProfile(part.substring(2))
                        ?.takeIf { p -> list.none { it.id == p.id } }
                        ?.let(list::add)
                    part.startsWith("C=") -> decodeCalibration(part.substring(2))?.let { calibrations += it }
                }
            }
            if (list.isEmpty()) return fallback
            val first = list.first().id
            return GestureProfiles(
                list.take(MAX_PROFILES).map { it.copy(calibration = calibrations[it.id]) },
                finger.takeIf { id -> list.any { it.id == id } } ?: first,
                stylus.takeIf { id -> list.any { it.id == id } } ?: first,
            )
        }

        private fun decodeCalibration(raw: String): Pair<String, Calibration>? {
            val f = raw.split(',')
            if (f.size != 6) return null
            val n = f.drop(1).map { it.toFloatOrNull()?.takeIf(Float::isFinite) ?: return null }
            return f[0] to Calibration(
                previousStabilizationPct = n[0].coerceIn(0f, 100f),
                previousMinP = n[1],
                previousMaxP = n[2],
                simSpeedMin = n[3].coerceAtLeast(0f),
                simSpeedRange = n[4].coerceAtLeast(0f),
            )
        }

        private fun decodeProfile(raw: String): GestureProfile? {
            val f = raw.split(',')
            if (f.size != 7 || f[0].isBlank()) return null
            val name = runCatching { URLDecoder.decode(f[1], "UTF-8") }.getOrNull()?.trim()?.take(MAX_NAME)
            if (name.isNullOrBlank()) return null
            val nums = f.drop(2).map { it.toFloatOrNull()?.takeIf(Float::isFinite) ?: return null }
            return GestureProfile(
                id = f[0],
                name = name,
                stabilizationPct = nums[0].coerceIn(0f, 100f),
                pressureCurve = PressureCurve.of(nums[1], nums[2], nums[3], nums[4]),
            )
        }
    }
}

/**
 * Brouillon local de l'éditeur « Dessin » : rien n'est écrit tant que [adopt] n'est pas appelé. [comparing] bascule
 * l'aperçu entre le réglage adopté et le brouillon.
 */
data class DrawingDraft(
    val adopted: DrawingSettings,
    val draft: DrawingSettings = adopted,
    val comparing: Boolean = false,
) {
    val isDirty: Boolean get() = draft != adopted

    /** Réglage montré par l'aperçu. */
    val shown: DrawingSettings get() = if (comparing) adopted else draft

    fun editStabilization(pct: Float): DrawingDraft =
        copy(draft = draft.copy(stabilizationPct = pct.coerceIn(0f, 100f)), comparing = false)

    fun editCurve(curve: PressureCurve): DrawingDraft = copy(draft = draft.copy(pressureCurve = curve), comparing = false)

    fun toggleCompare(): DrawingDraft = if (isDirty) copy(comparing = !comparing) else this

    /** Abandon : aucune écriture, le réglage adopté est inchangé. */
    fun cancel(): DrawingDraft = DrawingDraft(adopted)

    /** Écrit le brouillon (une seule fois, et seulement s'il diffère) puis le prend pour réglage adopté. */
    fun adopt(write: (DrawingSettings) -> Unit): DrawingDraft {
        if (!isDirty) return this
        write(draft)
        return DrawingDraft(draft)
    }
}
