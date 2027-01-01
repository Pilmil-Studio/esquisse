package fr.pilmil.esquisse.feedback

import android.content.Context
import java.time.LocalDate

internal object ReviewPrompt {
    private const val MIN_DAYS = 5

    fun nextCount(count: Int, last: Long, today: Long): Int =
        if (today > last && count < MIN_DAYS) count + 1 else count

    fun prefs(context: Context) = context.getSharedPreferences("review", Context.MODE_PRIVATE)

    @Suppress("DEPRECATION")
    fun visit(context: Context) {
        if (context.packageManager.getInstallerPackageName(context.packageName) != "com.android.vending") return
        val data = prefs(context)
        val today = LocalDate.now().toEpochDay()
        val count = data.getInt("days", 0)
        val next = nextCount(count, data.getLong("last", Long.MIN_VALUE), today)
        if (next != count) data.edit().putInt("days", next).putLong("last", today).apply()
    }

    fun exported(context: Context) {
        val data = prefs(context)
        if (eligible(data.getInt("days", 0), data.getBoolean("done", false))) {
            data.edit().putBoolean("pending", true).apply()
        }
    }

    fun eligible(days: Int, done: Boolean) = days >= MIN_DAYS && !done

    fun pending(context: Context) = prefs(context).getBoolean("pending", false)

    fun finish(context: Context) {
        prefs(context).edit().putBoolean("done", true).remove("pending").apply()
    }
}
