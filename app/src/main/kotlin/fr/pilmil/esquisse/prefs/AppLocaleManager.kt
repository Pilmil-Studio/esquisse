package fr.pilmil.esquisse.prefs

import android.annotation.SuppressLint
import android.app.Activity
import android.app.LocaleManager
import android.content.Context
import android.content.ContextWrapper
import android.content.res.Configuration
import android.os.Build
import android.os.LocaleList
import androidx.core.content.edit
import java.util.Locale

/**
 * Langue configurable dans l'application.
 * [tag] vide signifie « suivre la langue du système ».
 */
data class AppLanguageOption(
    val tag: String,
    val nativeLabel: String,
)

/**
 * Gère la langue de l'application de manière unifiée entre Android 13+ ([LocaleManager])
 * et Android 10–12 (préférence locale + surcharge de configuration dans [MainActivity]).
 */
object AppLocaleManager {

    private const val PREFS_NAME = "esquisse_locale"
    private const val KEY_LANGUAGE_TAG = "language_tag"

    /** Langues proposées dans les réglages, triées par proximité/usage avec leur endonyme natif. */
    val supportedLanguages: List<AppLanguageOption> = listOf(
        AppLanguageOption(tag = "en", nativeLabel = "English"),
        AppLanguageOption(tag = "fr", nativeLabel = "Français"),
        AppLanguageOption(tag = "es", nativeLabel = "Español"),
        AppLanguageOption(tag = "pt-BR", nativeLabel = "Português (Brasil)"),
        AppLanguageOption(tag = "de", nativeLabel = "Deutsch"),
        AppLanguageOption(tag = "it", nativeLabel = "Italiano"),
        AppLanguageOption(tag = "nl", nativeLabel = "Nederlands"),
        AppLanguageOption(tag = "pl", nativeLabel = "Polski"),
        AppLanguageOption(tag = "uk", nativeLabel = "Українська"),
        AppLanguageOption(tag = "id", nativeLabel = "Bahasa Indonesia"),
        AppLanguageOption(tag = "ja", nativeLabel = "日本語"),
        AppLanguageOption(tag = "ko", nativeLabel = "한국어"),
        AppLanguageOption(tag = "zh-CN", nativeLabel = "简体中文"),
        AppLanguageOption(tag = "zh-TW", nativeLabel = "繁體中文"),
    )

    fun getCurrentLanguageTag(context: Context): String {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            val locales = context.getSystemService(LocaleManager::class.java)?.applicationLocales
            if (locales == null || locales.isEmpty) return ""
            return normalizeTag(locales[0]?.toLanguageTag().orEmpty())
        }
        return readStoredTag(context)
    }

    fun labelForTag(tag: String, systemLabel: String): String {
        val normalized = normalizeTag(tag)
        if (normalized.isEmpty()) return systemLabel
        return supportedLanguages.firstOrNull { it.tag == normalized }?.nativeLabel ?: systemLabel
    }

    @SuppressLint("AppBundleLocaleChanges")
    fun setLanguage(context: Context, tag: String) {
        val normalized = normalizeTag(tag)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            val lm = context.getSystemService(LocaleManager::class.java)
            lm?.applicationLocales = if (normalized.isEmpty()) {
                LocaleList.getEmptyLocaleList()
            } else {
                LocaleList.forLanguageTags(normalized)
            }
            return
        }
        context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .edit {
                putString(KEY_LANGUAGE_TAG, normalized)
            }
        context.findActivity()?.recreate()
    }

    /** Applique la langue mémorisée au contexte de base (utilisé sur Android < 13). */
    fun wrapContext(base: Context): Context {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) return base
        val tag = readStoredTag(base)
        if (tag.isEmpty()) return base
        val locale = Locale.forLanguageTag(tag)
        Locale.setDefault(locale)
        val config = Configuration(base.resources.configuration)
        config.setLocale(locale)
        config.setLayoutDirection(locale)
        return base.createConfigurationContext(config)
    }

    internal fun normalizeTag(tag: String): String {
        val cleaned = tag.trim().replace('_', '-')
        if (cleaned.isEmpty()) return ""
        val lower = cleaned.lowercase(Locale.ROOT)
        supportedLanguages.firstOrNull { it.tag.equals(lower, ignoreCase = true) }?.let { return it.tag }
        if (lower.startsWith("zh-hans") || lower == "zh-cn") return "zh-CN"
        if (lower.startsWith("zh-hant") || lower == "zh-tw" || lower == "zh-hk") return "zh-TW"
        if (lower == "in" || lower.startsWith("in-")) return "id"
        val primary = lower.substringBefore('-')
        val mapped = if (primary == "in") "id" else primary
        return supportedLanguages.firstOrNull { it.tag == mapped }?.tag.orEmpty()
    }

    private fun readStoredTag(context: Context): String {
        val raw = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)
            .getString(KEY_LANGUAGE_TAG, "")
            .orEmpty()
        return normalizeTag(raw)
    }

    private tailrec fun Context.findActivity(): Activity? = when (this) {
        is Activity -> this
        is ContextWrapper -> baseContext.findActivity()
        else -> null
    }
}
