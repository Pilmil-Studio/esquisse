package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.engine.BrushDynamics
import fr.pilmil.esquisse.engine.ColorShift
import fr.pilmil.esquisse.engine.EsquisseConstants
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class BrushDynamicsStoreTest {

    @get:Rule
    val tmp = TemporaryFolder()

    private val dynamics = BrushDynamics(
        hueJitter = 0.2f,
        contourNoise = 0.4f,
        dualTipShape = 1,
        dualTipScale = 1.5f,
        dualTipStrength = 0.6f,
        pressureGamma = 0.8f,
        bitmapTipId = 2,
    )

    private fun brush(d: BrushDynamics?) = CustomBrush(
        id = "d1",
        name = "Doux",
        basePresetId = EsquisseConstants.BRUSH_SOFT,
        adjustment = BrushAdjustment(dynamics = d),
    )

    @Test
    fun `dynamics are saved with the brush`() {
        val store = CustomBrushStore(File(tmp.root, "brushes.json"))
        assertNotNull(store.addOrUpdate(brush(dynamics)))
        val d = store.loadAll().single().adjustment.dynamics
        assertNotNull(d)
        assertEquals(0.2f, d!!.hueJitter, 1e-4f)
        assertEquals(0.4f, d.contourNoise, 1e-4f)
        assertEquals(1, d.dualTipShape)
        assertEquals(1.5f, d.dualTipScale, 1e-4f)
        assertEquals(0.6f, d.dualTipStrength, 1e-4f)
        assertEquals(0.8f, d.pressureGamma, 1e-4f)
        assertEquals(2, d.bitmapTipId)
    }

    @Test
    fun `neutral dynamics are not stored`() {
        val store = CustomBrushStore(File(tmp.root, "brushes.json"))
        store.addOrUpdate(brush(BrushDynamics.NEUTRAL))
        assertNull(store.loadAll().single().adjustment.dynamics)
    }

    @Test
    fun `shared brush files do not carry the local bitmap tip`() {
        val shared = CustomBrushStore.decodeEsqBrush(CustomBrushStore.encodeEsqBrush(brush(dynamics)))
        val d = shared!!.adjustment.dynamics
        assertNotNull(d)
        assertEquals(0.2f, d!!.hueJitter, 1e-4f)
        assertEquals(-1, d.bitmapTipId)
    }

    @Test
    fun `dynamics alone do not create overrides`() {
        val adjustment = BrushAdjustment(dynamics = dynamics)
        assertNull(adjustment.toOverrides())
        assertNotNull(adjustment.toDynamics())
        assertNull(BrushAdjustment(dynamics = BrushDynamics.NEUTRAL).toDynamics())
    }

    @Test
    fun `out of range dynamics are rejected`() {
        val json = """{"version":1,"nom":"X","base":2,"dynamique":{"gammaPression":9.0}}"""
        assertNull(CustomBrushStore.decodeEsqBrush(json))
    }

    @Test
    fun `colour sources and grain survive a shared brush file`() {
        val full = dynamics.copy(
            strokeColor = ColorShift(0.1f, 0.2f, 0.3f),
            pressureColor = ColorShift(light = -0.5f),
            tiltColor = ColorShift(hue = 0.4f),
            speedColor = ColorShift(sat = -1f),
            dualGrain = 0.7f,
            dualGrainScale = 2f,
        )
        val d = CustomBrushStore.decodeEsqBrush(CustomBrushStore.encodeEsqBrush(brush(full)))!!.adjustment.dynamics
        assertEquals(full.copy(bitmapTipId = -1), d)
    }

    @Test
    fun `a brush without these settings is written as before`() {
        val json = CustomBrushStore.encodeEsqBrush(brush(dynamics))
        assertEquals(false, json.contains("couleur") || json.contains("doubleGrain"))
    }

    @Test
    fun `a colour shift out of range is rejected`() {
        val json = """{"version":1,"nom":"X","base":2,"dynamique":{"couleurTrait":[0,-1,0]}}"""
        assertNull(CustomBrushStore.decodeEsqBrush(json))
    }
}
