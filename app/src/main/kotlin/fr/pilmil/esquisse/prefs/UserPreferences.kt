package fr.pilmil.esquisse.prefs

import android.content.Context
import androidx.datastore.core.DataStore
import androidx.datastore.preferences.core.MutablePreferences
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.floatPreferencesKey
import androidx.datastore.preferences.core.intPreferencesKey
import androidx.datastore.preferences.core.stringPreferencesKey
import androidx.datastore.preferences.preferencesDataStore
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.input.GestureArbiter
import fr.pilmil.esquisse.input.GestureEvent
import fr.pilmil.esquisse.input.PressureCurve
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map

/** Gestes rapides configurables (retour d'essai : « motion gestures pour actions rapides »). */
enum class QuickGesture {
    FOUR_FINGER_TAP,
    THREE_FINGER_SWIPE_DOWN,
    TWO_FINGER_LONG_PRESS,
    THREE_FINGER_SWIPE_LEFT,
    THREE_FINGER_SWIPE_RIGHT,
    SWIPE_FROM_LAYERS_EDGE,
    SWIPE_FROM_TOOLS_EDGE,
    SWIPE_FROM_BOTTOM,
    ;

    companion object {
        val DEFAULTS: Map<QuickGesture, QuickMenuAction?> = mapOf(
            FOUR_FINGER_TAP to QuickMenuAction.QUICK_MENU,
            THREE_FINGER_SWIPE_DOWN to QuickMenuAction.TOOLS_MENU,
            TWO_FINGER_LONG_PRESS to null,
            THREE_FINGER_SWIPE_LEFT to QuickMenuAction.UNDO,
            THREE_FINGER_SWIPE_RIGHT to QuickMenuAction.REDO,
            SWIPE_FROM_LAYERS_EDGE to QuickMenuAction.LAYERS,
            SWIPE_FROM_TOOLS_EDGE to QuickMenuAction.BRUSHES,
            SWIPE_FROM_BOTTOM to QuickMenuAction.QUICK_MENU,
        )

        /** Format : `GESTE=ACTION;…` ; une action vide désactive le geste. */
        fun decode(raw: String?): Map<QuickGesture, QuickMenuAction?> {
            if (raw.isNullOrBlank()) return DEFAULTS
            val out = DEFAULTS.toMutableMap()
            raw.split(';').forEach { pair ->
                val parts = pair.split('=')
                val g = entries.firstOrNull { it.name == parts.getOrNull(0)?.trim() } ?: return@forEach
                out[g] = QuickMenuAction.entries.firstOrNull { it.name == parts.getOrNull(1)?.trim() }
            }
            return out
        }

        fun encode(map: Map<QuickGesture, QuickMenuAction?>): String =
            entries.joinToString(";") { g -> "${g.name}=${map[g]?.name.orEmpty()}" }
    }
}

enum class Handedness {
    RIGHT_HANDED, // Curseurs à gauche
    LEFT_HANDED, // Curseurs à droite
}

enum class InputProfile {
    FINGER_OR_SIMPLE_STYLUS,
    PRESSURE_STYLUS,
}

enum class OnboardingStep {
    WELCOME,
    SANDBOX,
    ICEBREAKER_CHOICE,
    COMPLETED,
}

enum class QuickMenuAction {
    UNDO,
    REDO,
    MIRROR,
    GRAYSCALE,
    ERASER,
    EYEDROPPER,
    SELECTION,
    NEW_LAYER,
    RESET_VIEW,
    CLEAR_LAYER,
    TOOLS_MENU,
    HISTORY,
    VARIANTS,
    SAVE,
    LOCK_LAYER,
    QUICK_MENU,
    LAYERS,
    BRUSHES,
    FULLSCREEN,
    LASSO_FILL,
    LASSO_ERASE,
    ;

    companion object {
        val DEFAULT_SLOTS: List<QuickMenuAction> = listOf(
            UNDO, REDO, MIRROR, GRAYSCALE, SELECTION, NEW_LAYER,
        )

        fun decodeSlots(raw: String?): List<QuickMenuAction> {
            if (raw.isNullOrBlank()) return DEFAULT_SLOTS
            val parsed = raw.split(",").mapNotNull { name ->
                entries.firstOrNull { it.name == name.trim() }
            }
            return if (parsed.size == 6) parsed else DEFAULT_SLOTS
        }

        fun encodeSlots(slots: List<QuickMenuAction>): String =
            slots.take(6).joinToString(",") { it.name }
    }
}

/**
 * État pur de l'onboarding (3 étapes légères selon `specs/ux-onboarding.md`),
 * testable directement sur JVM.
 */
data class OnboardingState(
    val step: OnboardingStep = OnboardingStep.WELCOME,
    val handedness: Handedness = Handedness.RIGHT_HANDED,
    val inputProfile: InputProfile = InputProfile.FINGER_OR_SIMPLE_STYLUS,
    val hasDrawnStroke: Boolean = false,
    val hasUndoneTwoFingers: Boolean = false,
    val hasTransformedCanvas: Boolean = false,
    val icebreakerActive: Boolean = false,
    val replayMode: Boolean = false,
) {
    val allGesturesCompleted: Boolean
        get() = hasDrawnStroke && hasUndoneTwoFingers && hasTransformedCanvas

    fun updatePreferences(
        handedness: Handedness = this.handedness,
        inputProfile: InputProfile = this.inputProfile,
    ): OnboardingState = copy(handedness = handedness, inputProfile = inputProfile)

    fun startSandbox(): OnboardingState = copy(
        step = OnboardingStep.SANDBOX,
        hasDrawnStroke = false,
        hasUndoneTwoFingers = false,
        hasTransformedCanvas = false,
        replayMode = false,
    )

    fun skipWelcome(): OnboardingState = copy(
        step = OnboardingStep.COMPLETED,
        icebreakerActive = false,
        replayMode = false,
    )

    fun onGestureEvent(event: GestureEvent): OnboardingState {
        if (step != OnboardingStep.SANDBOX) return this
        return when (event) {
            GestureEvent.StrokeStarted -> copy(hasDrawnStroke = true)
            GestureEvent.TwoFingerUndo -> copy(hasUndoneTwoFingers = true)
            GestureEvent.CanvasTransformed -> copy(hasTransformedCanvas = true)
            else -> this
        }
    }

    fun finishSandbox(): OnboardingState = if (replayMode) {
        copy(step = OnboardingStep.COMPLETED, replayMode = false)
    } else {
        copy(step = OnboardingStep.ICEBREAKER_CHOICE)
    }

    fun chooseBlankSheet(): OnboardingState = copy(
        step = OnboardingStep.COMPLETED,
        icebreakerActive = false,
        replayMode = false,
    )

    fun chooseIcebreaker(): OnboardingState = copy(
        step = OnboardingStep.COMPLETED,
        icebreakerActive = true,
        replayMode = false,
    )

    fun dismissIcebreaker(): OnboardingState = copy(icebreakerActive = false)

    fun replayGestures(): OnboardingState = copy(
        step = OnboardingStep.SANDBOX,
        hasDrawnStroke = false,
        hasUndoneTwoFingers = false,
        hasTransformedCanvas = false,
        replayMode = true,
    )
}

/** Classe d'appareil gardée (voir engine/DeviceProfile.kt) : recalculée si une de ces valeurs change. */
data class DeviceClassRecord(
    val deviceClass: String,
    val version: Int,
    val sdkInt: Int,
    val appVersion: String,
)

data class UserPrefsData(
    val onboardingCompleted: Boolean = false,
    val handedness: Handedness = Handedness.RIGHT_HANDED,
    val inputProfile: InputProfile = InputProfile.FINGER_OR_SIMPLE_STYLUS,
    val stylusOnlyMode: Boolean = false,
    val stylusAutoDetected: Boolean = false,
    val palmThresholdMm: Float = GestureArbiter.DEFAULT_PALM_THRESHOLD_MM,
    val recentColors: List<Int> = DEFAULT_RECENT_COLORS,
    val lastCarnetId: String = "",
    val lastFeuilletId: String = "",
    /** Dernière brosse active et état de la gomme (reprise du « même outil »). */
    val activeBrush: Int = EsquisseConstants.BRUSH_PENCIL,
    val eraserSelected: Boolean = false,
    /** Corde tirée en dp (0 = désactivée). */
    val stringPullDp: Float = 0f,
    val quickShape: Boolean = true,
    /** Lissage des tremblements, 0 à 100 %. */
    val stabilizationPct: Float = DEFAULT_STABILIZATION_PCT,
    val quickPinchReset: Boolean = false,
    /** Mode ombrage : coucher la mine au doigt (inclinaison virtuelle), angle en degrés. */
    val shadingMode: Boolean = false,
    val shadingAngleDeg: Float = DEFAULT_SHADING_ANGLE_DEG,
    /** Courbe de pression du stylet (linéaire par défaut). */
    val pressureCurve: PressureCurve = PressureCurve.LINEAR,
    val brushSizes: Map<Int, Float> = emptyMap(),
    val brushOpacities: Map<Int, Float> = emptyMap(),
    val brushAdjustments: Map<Int, BrushAdjustment> = emptyMap(),
    val activeCustomBrushId: String? = null,
    val eraserVariantId: Int = EsquisseConstants.BRUSH_ERASER,
    val favoriteBrushes: Set<String> = emptySet(),
    val recentBrushes: List<String> = emptyList(),
    val quickMenuSlots: List<QuickMenuAction> = QuickMenuAction.DEFAULT_SLOTS,
    /** Bulles d'astuce déjà vues (chacune ne s'affiche qu'une fois). */
    val seenTips: Set<String> = emptySet(),
    /** Barre des curseurs : bord et position (`BORD:fraction`), null = côté déduit de la main. */
    val sliderDock: String? = null,
    val quickGestures: Map<QuickGesture, QuickMenuAction?> = QuickGesture.DEFAULTS,
    val quickMenuTipEnabled: Boolean = true,
    /** Profils de geste (doigt / stylet) ; `stabilizationPct` et `pressureCurve` restent le miroir du profil par défaut. */
    val gestureProfiles: GestureProfiles = GestureProfiles.migrated(stabilizationPct, pressureCurve),
    /** Tolérance mémorisée du dépôt de couleur (ColorDrop) et du remplissage rapide. */
    val colorDropTolerance: Float = 0.15f,
    /** Anneau de survol stylet (`ACTION_HOVER_*`). */
    val showHoverCursor: Boolean = true,
    /** Paliers de taille favoris (max 4, triés croissant). */
    val sizePresetsPx: List<Float> = SizePresets.DEFAULTS,
) {
    /** Réglages de tracé du profil de l'outil ; à lire au début du trait seulement. */
    fun effectiveFor(isStylus: Boolean): DrawingSettings = gestureProfiles.effectiveFor(isStylus).settings

    val allowQuickPinchReset: Boolean get() = quickPinchReset
    fun getBrushSize(brushId: Int, defaultSizePx: Float): Float =
        brushSizes[brushId] ?: defaultSizePx

    fun getBrushOpacity(brushId: Int, defaultOpacity: Float): Float =
        brushOpacities[brushId] ?: defaultOpacity

    companion object {
        const val MAX_RECENT_COLORS = 8
        const val DEFAULT_STABILIZATION_PCT = 25f
        const val MIN_SHADING_ANGLE_DEG = 30f
        const val MAX_SHADING_ANGLE_DEG = 75f
        const val DEFAULT_SHADING_ANGLE_DEG = 60f

        /** Angle d'inclinaison virtuelle en radians pour le moteur, borné à 30–75°. */
        fun shadingAngleRad(angleDeg: Float): Float =
            Math.toRadians(angleDeg.coerceIn(MIN_SHADING_ANGLE_DEG, MAX_SHADING_ANGLE_DEG).toDouble()).toFloat()
        val DEFAULT_RECENT_COLORS: List<Int> = listOf(
            0xFF1E1E20.toInt(),
            0xFF2D4A6E.toInt(),
            0xFF8C3B2B.toInt(),
            0xFF3E6B48.toInt(),
            0xFFC78A28.toInt(),
            0xFF6A3D6B.toInt(),
            0xFF2B5B9E.toInt(),
            0xFF5C5A55.toInt(),
        )

        fun pushRecentColor(current: List<Int>, argb: Int): List<Int> {
            val opaque = argb or 0xFF000000.toInt()
            return (listOf(opaque) + current.filter { it != opaque }).take(MAX_RECENT_COLORS)
        }

        fun encodeColors(colors: List<Int>): String =
            colors.take(MAX_RECENT_COLORS).joinToString(",") { it.toString() }

        fun decodeColors(raw: String?): List<Int> {
            if (raw.isNullOrBlank()) return DEFAULT_RECENT_COLORS
            val parsed = raw.split(",")
                .mapNotNull { it.trim().toIntOrNull() }
                .distinct()
                .take(MAX_RECENT_COLORS)
            return if (parsed.isEmpty()) DEFAULT_RECENT_COLORS else parsed
        }

        fun encodeBrushFloats(values: Map<Int, Float>): String =
            values.entries.joinToString(";") { "${it.key}:${it.value}" }

        fun decodeBrushFloats(raw: String?): Map<Int, Float> {
            if (raw.isNullOrBlank()) return emptyMap()
            return raw.split(";")
                .mapNotNull { entry ->
                    val parts = entry.split(":")
                    if (parts.size == 2) {
                        val key = parts[0].trim().toIntOrNull()
                        val value = parts[1].trim().toFloatOrNull()
                        if (key != null && value != null && value.isFinite()) {
                            key to value
                        } else null
                    } else null
                }
                .toMap()
        }

        fun encodeBrushAdjustments(values: Map<Int, BrushAdjustment>): String =
            values.entries.joinToString(";") { (id, adj) ->
                listOf(
                    id.toString(),
                    adj.grain?.toString() ?: "",
                    adj.hardness?.toString() ?: "",
                    adj.speedSensitivity?.toString() ?: "",
                    adj.edgeStyle?.wireName ?: "",
                    adj.scatter?.toString() ?: "",
                    adj.tiltResponse?.toString() ?: "",
                    adj.fixedAspect?.toString() ?: "",
                    if (adj.tipShape == BrushTipShape.DRY) "1" else "",
                    adj.tipShape?.takeUnless { it == BrushTipShape.DRY }?.wireName.orEmpty(),
                    adj.wetPickup?.toString().orEmpty(),
                ).joinToString(",")
            }

        fun decodeBrushAdjustments(raw: String?): Map<Int, BrushAdjustment> {
            if (raw.isNullOrBlank()) return emptyMap()
            return raw.split(";")
                .mapNotNull { entry ->
                    val parts = entry.split(",")
                    if (parts.size < 5) return@mapNotNull null
                    val id = parts[0].trim().toIntOrNull() ?: return@mapNotNull null
                    val adj = BrushAdjustment(
                        grain = parts[1].toFloatOrNull()?.takeIf { it.isFinite() }?.coerceIn(0f, 1f),
                        hardness = parts[2].toFloatOrNull()?.takeIf { it.isFinite() }?.coerceIn(0f, 1f),
                        speedSensitivity = parts[3].toFloatOrNull()?.takeIf { it.isFinite() }?.coerceIn(0.05f, 3f),
                        edgeStyle = BrushEdgeStyle.fromWire(parts[4].takeIf { it.isNotBlank() }),
                        scatter = parts.getOrNull(5)?.toFloatOrNull()?.takeIf { it.isFinite() }?.coerceIn(0f, 4f),
                        tiltResponse = parts.getOrNull(6)?.toFloatOrNull()?.takeIf { it.isFinite() }?.coerceIn(0f, 1f),
                        fixedAspect = parts.getOrNull(7)?.toFloatOrNull()?.takeIf { it.isFinite() }?.coerceIn(0.05f, 1f),
                        tipShape = BrushTipShape.fromWire(parts.getOrNull(9))
                            ?: BrushTipShape.DRY.takeIf { parts.getOrNull(8) == "1" },
                        wetPickup = parts.getOrNull(10)?.toFloatOrNull()?.takeIf { it.isFinite() }?.coerceIn(0f, 1f),
                    )
                    if (adj.isDefault) null else id to adj
                }
                .toMap()
        }
    }
}

private val Context.esquisseDataStore: DataStore<Preferences> by preferencesDataStore(
    name = "esquisse_preferences",
)

class UserPreferencesStore(context: Context) {
    private val appContext = context.applicationContext
    private val dataStore = appContext.esquisseDataStore

    val preferencesFlow: Flow<UserPrefsData> = dataStore.data.map { prefs ->
        val hand = when (prefs[KEY_HANDEDNESS]) {
            Handedness.LEFT_HANDED.name -> Handedness.LEFT_HANDED
            else -> Handedness.RIGHT_HANDED
        }
        val profile = when (prefs[KEY_INPUT_PROFILE]) {
            InputProfile.PRESSURE_STYLUS.name -> InputProfile.PRESSURE_STYLUS
            else -> InputProfile.FINGER_OR_SIMPLE_STYLUS
        }
        val stabilization = (prefs[KEY_STABILIZATION_PCT] ?: UserPrefsData.DEFAULT_STABILIZATION_PCT).coerceIn(0f, 100f)
        val curve = readLegacyCurve(prefs)
        UserPrefsData(
            onboardingCompleted = prefs[KEY_ONBOARDING_COMPLETED] ?: false,
            handedness = hand,
            inputProfile = profile,
            stylusOnlyMode = prefs[KEY_STYLUS_ONLY] ?: false,
            stylusAutoDetected = prefs[KEY_STYLUS_AUTO_DETECTED] ?: false,
            palmThresholdMm = (prefs[KEY_PALM_THRESHOLD_MM] ?: GestureArbiter.DEFAULT_PALM_THRESHOLD_MM)
                .coerceIn(GestureArbiter.MIN_PALM_THRESHOLD_MM, GestureArbiter.MAX_PALM_THRESHOLD_MM),
            recentColors = UserPrefsData.decodeColors(prefs[KEY_RECENT_COLORS]),
            lastCarnetId = prefs[KEY_LAST_CARNET_ID] ?: "",
            lastFeuilletId = prefs[KEY_LAST_FEUILLET_ID] ?: "",
            activeBrush = prefs[KEY_ACTIVE_BRUSH] ?: EsquisseConstants.BRUSH_PENCIL,
            eraserSelected = prefs[KEY_ERASER_SELECTED] ?: false,
            stringPullDp = (prefs[KEY_STRING_PULL_DP] ?: 0f).coerceIn(0f, 30f),
            quickShape = prefs[KEY_QUICKSHAPE] ?: true,
            stabilizationPct = stabilization,
            quickPinchReset = prefs[KEY_QUICK_PINCH_RESET] ?: false,
            shadingMode = prefs[KEY_SHADING_MODE] ?: false,
            shadingAngleDeg = (prefs[KEY_SHADING_ANGLE_DEG] ?: UserPrefsData.DEFAULT_SHADING_ANGLE_DEG)
                .coerceIn(UserPrefsData.MIN_SHADING_ANGLE_DEG, UserPrefsData.MAX_SHADING_ANGLE_DEG),
            pressureCurve = curve,
            brushSizes = UserPrefsData.decodeBrushFloats(prefs[KEY_BRUSH_SIZES]),
            brushOpacities = UserPrefsData.decodeBrushFloats(prefs[KEY_BRUSH_OPACITIES]),
            brushAdjustments = UserPrefsData.decodeBrushAdjustments(prefs[KEY_BRUSH_ADJUSTMENTS]),
            activeCustomBrushId = prefs[KEY_ACTIVE_CUSTOM_BRUSH_ID]?.takeIf { it.isNotBlank() },
            eraserVariantId = prefs[KEY_ERASER_VARIANT_ID] ?: EsquisseConstants.BRUSH_ERASER,
            favoriteBrushes = fr.pilmil.esquisse.brush.BrushFilterModel
                .decodeKeys(prefs[KEY_FAVORITE_BRUSHES], fr.pilmil.esquisse.brush.BrushFilterModel.MAX_FAVORITES)
                .toSet(),
            recentBrushes = fr.pilmil.esquisse.brush.BrushFilterModel
                .decodeKeys(prefs[KEY_RECENT_BRUSHES], fr.pilmil.esquisse.brush.BrushFilterModel.MAX_RECENTS),
            quickMenuSlots = QuickMenuAction.decodeSlots(prefs[KEY_QUICK_MENU_SLOTS]),
            sliderDock = prefs[KEY_SLIDER_DOCK],
            seenTips = prefs[KEY_SEEN_TIPS]?.split(',')?.filter { it.isNotBlank() }?.toSet().orEmpty(),
            quickGestures = QuickGesture.decode(prefs[KEY_QUICK_GESTURES]),
            quickMenuTipEnabled = prefs[KEY_QUICK_MENU_TIP_ENABLED] ?: true,
            gestureProfiles = GestureProfiles.decode(prefs[KEY_GESTURE_PROFILES], stabilization, curve, defaultProfileName()),
            colorDropTolerance = (prefs[KEY_COLOR_DROP_TOLERANCE] ?: 0.15f).coerceIn(0.02f, 0.95f),
            showHoverCursor = prefs[KEY_SHOW_HOVER_CURSOR] ?: true,
            sizePresetsPx = SizePresets.decode(prefs[KEY_SIZE_PRESETS]),
        )
    }

    private fun defaultProfileName(): String =
        AppLocaleManager.wrapContext(appContext).getString(R.string.ux_f_profile_default_name)

    private fun readLegacyCurve(prefs: Preferences): PressureCurve = PressureCurve.of(
        x = prefs[KEY_PRESSURE_CURVE_X] ?: PressureCurve.LINEAR.x,
        y = prefs[KEY_PRESSURE_CURVE_Y] ?: PressureCurve.LINEAR.y,
        minP = prefs[KEY_PRESSURE_CURVE_MIN] ?: 0f,
        maxP = prefs[KEY_PRESSURE_CURVE_MAX] ?: 1f,
    )

    private fun writeLegacyCurve(prefs: MutablePreferences, curve: PressureCurve) {
        prefs[KEY_PRESSURE_CURVE_X] = curve.x
        prefs[KEY_PRESSURE_CURVE_Y] = curve.y
        prefs[KEY_PRESSURE_CURVE_MIN] = curve.minP
        prefs[KEY_PRESSURE_CURVE_MAX] = curve.maxP
    }

    private fun currentProfiles(prefs: Preferences): GestureProfiles = GestureProfiles.decode(
        prefs[KEY_GESTURE_PROFILES],
        (prefs[KEY_STABILIZATION_PCT] ?: UserPrefsData.DEFAULT_STABILIZATION_PCT).coerceIn(0f, 100f),
        readLegacyCurve(prefs),
        defaultProfileName(),
    )

    /**
     * Écrit les profils (adoption d'un brouillon, création, suppression, affectation). Les anciennes clés suivent le
     * profil par défaut pour qu'une version précédente relise les mêmes valeurs.
     */
    suspend fun setGestureProfiles(profiles: GestureProfiles) {
        dataStore.edit { prefs ->
            prefs[KEY_GESTURE_PROFILES] = profiles.encode()
            val mirror = profiles.mirrorProfile
            prefs[KEY_STABILIZATION_PCT] = mirror.stabilizationPct
            writeLegacyCurve(prefs, mirror.pressureCurve)
        }
    }

    suspend fun setOnboardingResult(
        completed: Boolean,
        handedness: Handedness,
        inputProfile: InputProfile,
    ) {
        dataStore.edit { prefs ->
            prefs[KEY_ONBOARDING_COMPLETED] = completed
            prefs[KEY_HANDEDNESS] = handedness.name
            prefs[KEY_INPUT_PROFILE] = inputProfile.name
            if (inputProfile == InputProfile.PRESSURE_STYLUS &&
                prefs[KEY_STYLUS_AUTO_DETECTED] != true
            ) {
                prefs[KEY_STYLUS_ONLY] = true
            }
        }
    }

    /** Barre aimantée : on retient sa place ; à gauche ou à droite, elle dit aussi de quelle main on dessine. */
    suspend fun setSliderDock(encoded: String, handedness: Handedness?) {
        dataStore.edit { prefs ->
            prefs[KEY_SLIDER_DOCK] = encoded
            if (handedness != null) prefs[KEY_HANDEDNESS] = handedness.name
        }
    }

    suspend fun setHandedness(handedness: Handedness) {
        dataStore.edit { prefs ->
            prefs[KEY_HANDEDNESS] = handedness.name
            // Choix explicite de la main dans les réglages : la barre revient du côté correspondant.
            prefs.remove(KEY_SLIDER_DOCK)
        }
    }

    suspend fun setStylusOnlyMode(enabled: Boolean) {
        dataStore.edit { prefs ->
            prefs[KEY_STYLUS_ONLY] = enabled
        }
    }

    suspend fun setQuickMenuSlots(slots: List<QuickMenuAction>) {
        dataStore.edit { prefs ->
            prefs[KEY_QUICK_MENU_SLOTS] = QuickMenuAction.encodeSlots(slots)
        }
    }

    suspend fun setQuickMenuTipEnabled(enabled: Boolean) {
        dataStore.edit { it[KEY_QUICK_MENU_TIP_ENABLED] = enabled }
    }

    suspend fun markTipSeen(tip: String) {
        dataStore.edit { prefs ->
            val current = prefs[KEY_SEEN_TIPS]?.split(',')?.filter { it.isNotBlank() }?.toSet().orEmpty()
            if (tip !in current) prefs[KEY_SEEN_TIPS] = (current + tip).joinToString(",")
        }
    }

    suspend fun resetTips() {
        dataStore.edit { it.remove(KEY_SEEN_TIPS) }
    }

    suspend fun setQuickGesture(gesture: QuickGesture, action: QuickMenuAction?) {
        dataStore.edit { prefs ->
            val map = QuickGesture.decode(prefs[KEY_QUICK_GESTURES]).toMutableMap()
            map[gesture] = action
            prefs[KEY_QUICK_GESTURES] = QuickGesture.encode(map)
        }
    }

    suspend fun markStylusAutoDetected() {
        dataStore.edit { prefs ->
            if (prefs[KEY_STYLUS_AUTO_DETECTED] != true) {
                prefs[KEY_STYLUS_AUTO_DETECTED] = true
                prefs[KEY_STYLUS_ONLY] = true
            }
        }
    }

    suspend fun setPalmThresholdMm(mm: Float) {
        dataStore.edit { prefs ->
            prefs[KEY_PALM_THRESHOLD_MM] = mm.coerceIn(
                GestureArbiter.MIN_PALM_THRESHOLD_MM,
                GestureArbiter.MAX_PALM_THRESHOLD_MM,
            )
        }
    }

    suspend fun setStringPullDp(dp: Float) {
        dataStore.edit { prefs -> prefs[KEY_STRING_PULL_DP] = dp.coerceIn(0f, 30f) }
    }

    suspend fun setStabilizationPct(pct: Float) {
        dataStore.edit { prefs ->
            prefs[KEY_STABILIZATION_PCT] = pct.coerceIn(0f, 100f)
            syncMirrorProfile(prefs)
        }
    }

    suspend fun setQuickShape(enabled: Boolean) {
        dataStore.edit { prefs -> prefs[KEY_QUICKSHAPE] = enabled }
    }

    suspend fun setShadingMode(enabled: Boolean) {
        dataStore.edit { prefs -> prefs[KEY_SHADING_MODE] = enabled }
    }

    suspend fun setShadingAngleDeg(deg: Float) {
        dataStore.edit { prefs ->
            prefs[KEY_SHADING_ANGLE_DEG] =
                deg.coerceIn(UserPrefsData.MIN_SHADING_ANGLE_DEG, UserPrefsData.MAX_SHADING_ANGLE_DEG)
        }
    }

    suspend fun setQuickPinchReset(enabled: Boolean) {
        dataStore.edit { prefs -> prefs[KEY_QUICK_PINCH_RESET] = enabled }
    }

    suspend fun setPressureCurve(curve: PressureCurve) {
        dataStore.edit { prefs ->
            writeLegacyCurve(prefs, curve)
            syncMirrorProfile(prefs)
        }
    }

    /** Un réglage écrit par l'ancienne voie (curseur de l'Atelier) met aussi à jour le profil miroir, s'il existe. */
    private fun syncMirrorProfile(prefs: MutablePreferences) {
        if (prefs[KEY_GESTURE_PROFILES] == null) return
        val profiles = currentProfiles(prefs)
        val updated = profiles.withSettings(
            profiles.mirrorProfile.id,
            DrawingSettings(
                (prefs[KEY_STABILIZATION_PCT] ?: UserPrefsData.DEFAULT_STABILIZATION_PCT).coerceIn(0f, 100f),
                readLegacyCurve(prefs),
            ),
        )
        prefs[KEY_GESTURE_PROFILES] = updated.encode()
    }

    suspend fun pushRecentColor(argb: Int) {
        dataStore.edit { prefs ->
            val current = UserPrefsData.decodeColors(prefs[KEY_RECENT_COLORS])
            val updated = UserPrefsData.pushRecentColor(current, argb)
            prefs[KEY_RECENT_COLORS] = UserPrefsData.encodeColors(updated)
        }
    }

    suspend fun toggleFavoriteBrush(key: String) {
        dataStore.edit { prefs ->
            val current = fr.pilmil.esquisse.brush.BrushFilterModel
                .decodeKeys(prefs[KEY_FAVORITE_BRUSHES], fr.pilmil.esquisse.brush.BrushFilterModel.MAX_FAVORITES)
                .toSet()
            val updated = fr.pilmil.esquisse.brush.BrushFilterModel.toggleFavorite(current, key)
            prefs[KEY_FAVORITE_BRUSHES] = fr.pilmil.esquisse.brush.BrushFilterModel.encodeKeys(updated)
        }
    }

    suspend fun recordRecentBrush(key: String) {
        dataStore.edit { prefs ->
            val current = fr.pilmil.esquisse.brush.BrushFilterModel
                .decodeKeys(prefs[KEY_RECENT_BRUSHES], fr.pilmil.esquisse.brush.BrushFilterModel.MAX_RECENTS)
            val updated = fr.pilmil.esquisse.brush.BrushFilterModel.recordRecent(current, key)
            prefs[KEY_RECENT_BRUSHES] = fr.pilmil.esquisse.brush.BrushFilterModel.encodeKeys(updated)
        }
    }

    suspend fun setBrushSize(brushId: Int, sizePx: Float) {
        dataStore.edit { prefs ->
            val current = UserPrefsData.decodeBrushFloats(prefs[KEY_BRUSH_SIZES]).toMutableMap()
            current[brushId] = sizePx
            prefs[KEY_BRUSH_SIZES] = UserPrefsData.encodeBrushFloats(current)
        }
    }

    suspend fun setBrushOpacity(brushId: Int, opacity: Float) {
        dataStore.edit { prefs ->
            val current = UserPrefsData.decodeBrushFloats(prefs[KEY_BRUSH_OPACITIES]).toMutableMap()
            current[brushId] = opacity
            prefs[KEY_BRUSH_OPACITIES] = UserPrefsData.encodeBrushFloats(current)
        }
    }

    suspend fun setBrushSettings(brushId: Int, sizePx: Float, opacity: Float) {
        dataStore.edit { prefs ->
            val sizes = UserPrefsData.decodeBrushFloats(prefs[KEY_BRUSH_SIZES]).toMutableMap()
            sizes[brushId] = sizePx
            prefs[KEY_BRUSH_SIZES] = UserPrefsData.encodeBrushFloats(sizes)

            val opacities = UserPrefsData.decodeBrushFloats(prefs[KEY_BRUSH_OPACITIES]).toMutableMap()
            opacities[brushId] = opacity
            prefs[KEY_BRUSH_OPACITIES] = UserPrefsData.encodeBrushFloats(opacities)
        }
    }

    suspend fun setLastOpenedFeuillet(carnetId: String, feuilletId: String) {
        dataStore.edit { prefs ->
            prefs[KEY_LAST_CARNET_ID] = carnetId
            prefs[KEY_LAST_FEUILLET_ID] = feuilletId
        }
    }

    suspend fun setActiveTool(brushId: Int, eraserSelected: Boolean, customBrushId: String? = null) {
        dataStore.edit { prefs ->
            prefs[KEY_ACTIVE_BRUSH] = brushId
            prefs[KEY_ERASER_SELECTED] = eraserSelected
            if (customBrushId != null) {
                prefs[KEY_ACTIVE_CUSTOM_BRUSH_ID] = customBrushId
            } else {
                prefs.remove(KEY_ACTIVE_CUSTOM_BRUSH_ID)
            }
        }
    }

    suspend fun setEraserVariant(eraserBrushId: Int) {
        dataStore.edit { prefs ->
            prefs[KEY_ERASER_VARIANT_ID] = eraserBrushId
        }
    }

    suspend fun setBrushAdjustment(brushId: Int, adjustment: BrushAdjustment) {
        dataStore.edit { prefs ->
            val current = UserPrefsData.decodeBrushAdjustments(prefs[KEY_BRUSH_ADJUSTMENTS]).toMutableMap()
            if (adjustment.isDefault) {
                current.remove(brushId)
            } else {
                current[brushId] = adjustment
            }
            prefs[KEY_BRUSH_ADJUSTMENTS] = UserPrefsData.encodeBrushAdjustments(current)
        }
    }

    /** Dernier classement de l'appareil (évolution 17), ou null s'il n'a jamais été gardé. */
    suspend fun deviceClassRecord(): DeviceClassRecord? {
        val prefs = dataStore.data.first()
        val cls = prefs[KEY_DEVICE_CLASS] ?: return null
        return DeviceClassRecord(
            deviceClass = cls,
            version = prefs[KEY_DEVICE_CLASS_VERSION] ?: return null,
            sdkInt = prefs[KEY_DEVICE_CLASS_SDK] ?: return null,
            appVersion = prefs[KEY_DEVICE_CLASS_APP] ?: return null,
        )
    }

    suspend fun setDeviceClassRecord(record: DeviceClassRecord) {
        dataStore.edit { prefs ->
            prefs[KEY_DEVICE_CLASS] = record.deviceClass
            prefs[KEY_DEVICE_CLASS_VERSION] = record.version
            prefs[KEY_DEVICE_CLASS_SDK] = record.sdkInt
            prefs[KEY_DEVICE_CLASS_APP] = record.appVersion
        }
    }

    suspend fun setColorDropTolerance(tolerance: Float) {
        dataStore.edit { prefs ->
            prefs[KEY_COLOR_DROP_TOLERANCE] = tolerance.coerceIn(0.02f, 0.95f)
        }
    }

    suspend fun setShowHoverCursor(enabled: Boolean) {
        dataStore.edit { prefs ->
            prefs[KEY_SHOW_HOVER_CURSOR] = enabled
        }
    }

    suspend fun setSizePresets(presets: List<Float>) {
        dataStore.edit { prefs ->
            prefs[KEY_SIZE_PRESETS] = SizePresets.encode(presets)
        }
    }

    private companion object {
        val KEY_DEVICE_CLASS = stringPreferencesKey("device_class")
        val KEY_DEVICE_CLASS_VERSION = intPreferencesKey("device_class_version")
        val KEY_DEVICE_CLASS_SDK = intPreferencesKey("device_class_sdk")
        val KEY_DEVICE_CLASS_APP = stringPreferencesKey("device_class_app")
        val KEY_ONBOARDING_COMPLETED = booleanPreferencesKey("onboarding_completed")
        val KEY_HANDEDNESS = stringPreferencesKey("handedness")
        val KEY_INPUT_PROFILE = stringPreferencesKey("input_profile")
        val KEY_STYLUS_ONLY = booleanPreferencesKey("stylus_only_mode")
        val KEY_STYLUS_AUTO_DETECTED = booleanPreferencesKey("stylus_auto_detected")
        val KEY_PALM_THRESHOLD_MM = floatPreferencesKey("palm_threshold_mm")
        val KEY_STRING_PULL_DP = floatPreferencesKey("string_pull_dp")
        val KEY_QUICKSHAPE = booleanPreferencesKey("quickshape")
        val KEY_STABILIZATION_PCT = floatPreferencesKey("stabilization_pct")
        val KEY_QUICK_PINCH_RESET = booleanPreferencesKey("quick_pinch_reset")
        val KEY_SHADING_MODE = booleanPreferencesKey("shading_mode")
        val KEY_SHADING_ANGLE_DEG = floatPreferencesKey("shading_angle_deg")
        val KEY_PRESSURE_CURVE_X = floatPreferencesKey("pressure_curve_x")
        val KEY_PRESSURE_CURVE_Y = floatPreferencesKey("pressure_curve_y")
        val KEY_PRESSURE_CURVE_MIN = floatPreferencesKey("pressure_curve_min")
        val KEY_PRESSURE_CURVE_MAX = floatPreferencesKey("pressure_curve_max")
        val KEY_RECENT_COLORS = stringPreferencesKey("recent_colors")
        val KEY_LAST_CARNET_ID = stringPreferencesKey("last_carnet_id")
        val KEY_LAST_FEUILLET_ID = stringPreferencesKey("last_feuillet_id")
        val KEY_ACTIVE_BRUSH = intPreferencesKey("active_brush")
        val KEY_ERASER_SELECTED = booleanPreferencesKey("eraser_selected")
        val KEY_BRUSH_SIZES = stringPreferencesKey("brush_sizes")
        val KEY_BRUSH_OPACITIES = stringPreferencesKey("brush_opacities")
        val KEY_BRUSH_ADJUSTMENTS = stringPreferencesKey("brush_adjustments")
        val KEY_ACTIVE_CUSTOM_BRUSH_ID = stringPreferencesKey("active_custom_brush_id")
        val KEY_ERASER_VARIANT_ID = intPreferencesKey("eraser_variant_id")
        val KEY_FAVORITE_BRUSHES = stringPreferencesKey("favorite_brushes")
        val KEY_RECENT_BRUSHES = stringPreferencesKey("recent_brushes")
        val KEY_QUICK_MENU_SLOTS = stringPreferencesKey("quick_menu_slots")
        val KEY_QUICK_MENU_TIP_ENABLED = booleanPreferencesKey("quick_menu_tip_enabled")
        val KEY_SEEN_TIPS = stringPreferencesKey("seen_tips")
        val KEY_SLIDER_DOCK = stringPreferencesKey("slider_dock")
        val KEY_QUICK_GESTURES = stringPreferencesKey("quick_gestures")
        val KEY_GESTURE_PROFILES = stringPreferencesKey("gesture_profiles")
        val KEY_COLOR_DROP_TOLERANCE = floatPreferencesKey("color_drop_tolerance")
        val KEY_SHOW_HOVER_CURSOR = booleanPreferencesKey("show_hover_cursor")
        val KEY_SIZE_PRESETS = stringPreferencesKey("size_presets_px")
    }
}
