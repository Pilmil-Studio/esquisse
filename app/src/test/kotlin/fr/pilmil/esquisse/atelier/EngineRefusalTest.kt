package fr.pilmil.esquisse.atelier

import fr.pilmil.esquisse.R
import org.junit.Assert.assertEquals
import org.junit.Test

class EngineRefusalTest {

    @Test
    fun aVectorLayerExplainsTheRefusal() {
        assertEquals(R.string.ux_vector_err_pixels, unsupportedMessage(vectorActive = true, maskTarget = false))
    }

    @Test
    fun otherRefusalsKeepTheGenericMessage() {
        assertEquals(R.string.msg_not_available, unsupportedMessage(vectorActive = false, maskTarget = false))
        assertEquals(R.string.msg_not_available, unsupportedMessage(vectorActive = true, maskTarget = true))
    }
}
