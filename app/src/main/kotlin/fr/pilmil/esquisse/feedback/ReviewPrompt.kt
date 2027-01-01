package fr.pilmil.esquisse.feedback

import android.content.Context
import java.time.LocalDate

internal object ReviewPrompt {
    private const val MIN_DAYS = 5

    fun nextCount(count: Int, last: Long, today: Long): Int =
        if (today > last && count < MIN_DAYS) count + 1 else count

    fun prefs(context: Context) = context.getSharedPreferences("review", Context.MODE_PRIVATE)

    @Suppress("DEPRECATION")
    private fun fromPlay(context: Context) =
        context.packageManager.getInstallerPackageName(context.packageName) == "com.android.vending"

    fun visit(context: Context) {
        if (!fromPlay(context)) return
        val data = prefs(context)
        val today = LocalDate.now().toEpochDay()
        val count = data.getInt("days", 0)
        val next = nextCount(count, data.getLong("last", Long.MIN_VALUE), today)
        if (next != count) data.edit().putInt("days", next).putLong("last", today).apply()
    }

    fun exported(context: Context) {
        if (fromPlay(context)) prefs(context).edit().putBoolean("exported", true).apply()
    }

    fun eligible(days: Int, exported: Boolean, done: Boolean, play: Boolean) =
        play && exported && days >= MIN_DAYS && !done

    fun pending(context: Context): Boolean {
        val data = prefs(context)
        return eligible(
            days = data.getInt("days", 0),
            exported = data.getBoolean("exported", false),
            done = data.getBoolean("done", false),
            play = fromPlay(context),
        )
    }

    fun finish(context: Context) {
        prefs(context).edit().putBoolean("done", true).remove("exported").apply()
    }
}
