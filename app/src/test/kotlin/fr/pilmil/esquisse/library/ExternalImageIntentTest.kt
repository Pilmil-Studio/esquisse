package fr.pilmil.esquisse.library

import android.content.Intent
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class ExternalImageIntentTest {

    @Test
    fun selectsUriForActionViewAndActionSendImages() {
        val sample = "content://media/external/images/media/42"

        assertEquals(
            sample,
            ExternalImageIntent.selectImageUriString(Intent.ACTION_VIEW, "image/png", sample, null),
        )
        assertEquals(
            sample,
            ExternalImageIntent.selectImageUriString(Intent.ACTION_SEND, "image/jpeg", null, sample),
        )
        assertNull(
            ExternalImageIntent.selectImageUriString(Intent.ACTION_SEND, "text/plain", null, sample),
        )
        assertNull(
            ExternalImageIntent.selectImageUriString(Intent.ACTION_MAIN, "image/png", sample, sample),
        )
        assertNull(ExternalImageIntent.extractImageUri(null))
    }
}
