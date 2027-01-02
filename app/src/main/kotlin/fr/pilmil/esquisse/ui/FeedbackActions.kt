package fr.pilmil.esquisse.ui

import android.content.Context
import android.content.Intent
import android.content.SharedPreferences
import android.net.Uri
import android.widget.Toast
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import fr.pilmil.esquisse.R
import fr.pilmil.esquisse.feedback.ReviewPrompt

private const val STORE = "https://play.google.com/store/apps/details?id=fr.esquisse.app"
private const val CONTACT = "contact@pilmil.org"

private fun Context.openFeedback(intent: Intent, fallback: String) {
    try {
        startActivity(intent)
    } catch (_: android.content.ActivityNotFoundException) {
        Toast.makeText(this, fallback, Toast.LENGTH_LONG).show()
    } catch (_: SecurityException) {
        Toast.makeText(this, fallback, Toast.LENGTH_LONG).show()
    }
}

@Composable
internal fun FeedbackActions(invitation: Boolean = false, modifier: Modifier = Modifier) {
    val context = LocalContext.current
    Row(modifier = modifier) {
        TextButton(
            modifier = Modifier.weight(1f, fill = false),
            colors = ButtonDefaults.textButtonColors(contentColor = Color(0xFF141413)),
            shape = RoundedCornerShape(4.dp),
            onClick = {
                ReviewPrompt.finish(context)
                context.openFeedback(Intent(Intent.ACTION_VIEW, Uri.parse(STORE)), STORE)
            },
        ) { Text(stringResource(R.string.review_play)) }
        TextButton(
            modifier = Modifier.weight(1f, fill = false),
            colors = ButtonDefaults.textButtonColors(contentColor = Color(0xFF141413)),
            shape = RoundedCornerShape(4.dp),
            onClick = {
                if (invitation) {
                    ReviewPrompt.finish(context)
                } else {
                    val subject = Uri.encode("Esquisse — " + context.getString(R.string.review_suggest))
                    context.openFeedback(Intent(Intent.ACTION_SENDTO, Uri.parse("mailto:$CONTACT?subject=$subject")), CONTACT)
                }
            },
        ) { Text(stringResource(if (invitation) R.string.review_dismiss else R.string.review_suggest)) }
    }
}

@Composable
internal fun ReviewInvitation(available: Boolean) {
    val context = LocalContext.current
    var pending by remember { mutableStateOf(ReviewPrompt.pending(context)) }
    DisposableEffect(context) {
        val data = ReviewPrompt.prefs(context)
        val listener = SharedPreferences.OnSharedPreferenceChangeListener { _, _ ->
            pending = ReviewPrompt.pending(context)
        }
        data.registerOnSharedPreferenceChangeListener(listener)
        onDispose { data.unregisterOnSharedPreferenceChangeListener(listener) }
    }
    if (pending) {
        var displayed by remember { mutableStateOf(false) }
        DisposableEffect(context) {
            onDispose { if (displayed) ReviewPrompt.finish(context) }
        }
        if (available) {
            FeedbackActions(
                invitation = true,
                modifier = Modifier.onGloballyPositioned { displayed = true },
            )
        }
    }
}
