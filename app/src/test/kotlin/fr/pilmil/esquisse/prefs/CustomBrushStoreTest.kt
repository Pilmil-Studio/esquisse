package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.engine.EsquisseConstants
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File

class CustomBrushStoreTest {

    @get:Rule
    val tmp = TemporaryFolder()

    @Test
    fun `save and load custom brushes atomically`() {
        val file = File(tmp.root, "brushes.json")
        val store = CustomBrushStore(file)

        val brush = CustomBrush(
            id = "b1",
            name = "Mon fusain",
            basePresetId = EsquisseConstants.BRUSH_CHARCOAL,
            adjustment = BrushAdjustment(
                grain = 0.75f,
                hardness = 0.30f,
                speedSensitivity = 0.90f,
                edgeStyle = BrushEdgeStyle.SOFT,
                scatter = 0.25f,
                tiltResponse = 0.85f,
                fixedAspect = 0.80f,
                tipShape = BrushTipShape.DRY,
            ),
            sizePx = 18f,
            opacity = 0.80f,
        )

        val saved = store.addOrUpdate(brush)
        assertNotNull(saved)
        assertEquals(1, saved!!.size)

        val reloaded = store.loadAll()
        assertEquals(1, reloaded.size)
        assertEquals("Mon fusain", reloaded[0].name)
        assertEquals(EsquisseConstants.BRUSH_CHARCOAL, reloaded[0].basePresetId)
        assertEquals(BrushEdgeStyle.SOFT, reloaded[0].adjustment.edgeStyle)
        assertEquals(0.75f, reloaded[0].adjustment.grain!!, 1e-4f)
        assertEquals(0.80f, reloaded[0].adjustment.fixedAspect!!, 1e-4f)
        assertEquals(BrushTipShape.DRY, reloaded[0].adjustment.tipShape)
    }

    @Test
    fun `enforces max 24 custom brushes`() {
        val file = File(tmp.root, "brushes.json")
        val store = CustomBrushStore(file)

        for (i in 1..CustomBrushStore.MAX_CUSTOM_BRUSHES) {
            val res = store.addOrUpdate(
                CustomBrush(
                    id = "id-$i",
                    name = "Brosse $i",
                    basePresetId = EsquisseConstants.BRUSH_PENCIL,
                    adjustment = BrushAdjustment(grain = 0.5f),
                ),
            )
            assertNotNull(res)
        }

        val overflow = store.addOrUpdate(
            CustomBrush(
                id = "id-25",
                name = "Trop",
                basePresetId = EsquisseConstants.BRUSH_PENCIL,
                adjustment = BrushAdjustment(),
            ),
        )
        assertNull(overflow)
        assertEquals(CustomBrushStore.MAX_CUSTOM_BRUSHES, store.loadAll().size)
    }

    @Test
    fun `esqbrush roundtrip and invalid rejection`() {
        val brush = CustomBrush(
            id = "export-1",
            name = "Gouache sèche",
            basePresetId = EsquisseConstants.BRUSH_GOUACHE,
            adjustment = BrushAdjustment(grain = 0.4f, hardness = 0.7f, edgeStyle = BrushEdgeStyle.TAPERED, tipShape = BrushTipShape.SQUARE),
        )
        val json = CustomBrushStore.encodeEsqBrush(brush)
        val decoded = CustomBrushStore.decodeEsqBrush(json)
        assertNotNull(decoded)
        assertEquals("Gouache sèche", decoded!!.name)
        assertEquals(EsquisseConstants.BRUSH_GOUACHE, decoded.basePresetId)
        assertEquals(BrushEdgeStyle.TAPERED, decoded.adjustment.edgeStyle)
        assertEquals(BrushTipShape.SQUARE, decoded.adjustment.tipShape)

        val legacy = CustomBrushStore.decodeEsqBrush("""{"version":1,"nom":"Sec","base":1,"pointeSeche":true}""")
        assertEquals(BrushTipShape.DRY, legacy?.adjustment?.tipShape)

        val circleBrush = CustomBrush(
            id = "export-circle",
            name = "Pointe ronde",
            basePresetId = EsquisseConstants.BRUSH_PENCIL,
            adjustment = BrushAdjustment(tipShape = BrushTipShape.CIRCLE),
        )
        val decodedCircle = CustomBrushStore.decodeEsqBrush(CustomBrushStore.encodeEsqBrush(circleBrush))
        assertEquals(BrushTipShape.CIRCLE, decodedCircle?.adjustment?.tipShape)
        assertEquals(0, decodedCircle?.adjustment?.toOverrides()?.tipShape)

        assertNull(CustomBrushStore.decodeEsqBrush("not json"))
        assertNull(CustomBrushStore.decodeEsqBrush("""{"version":99,"nom":"X","base":0}"""))
        assertNull(CustomBrushStore.decodeEsqBrush("""{"version":1,"nom":"X","base":0,"grain":2.5}"""))
        assertNull(CustomBrushStore.decodeEsqBrush("""{"version":1,"nom":"","base":0}"""))
        assertNull(CustomBrushStore.decodeEsqBrush("""{"version":1,"nom":"X","base":999}"""))
    }

    @Test
    fun `brush adjustments encode and decode in UserPrefsData`() {
        val map = mapOf(
            EsquisseConstants.BRUSH_PENCIL to BrushAdjustment(
                grain = 0.55f,
                hardness = 0.40f,
                edgeStyle = BrushEdgeStyle.TAPERED,
                fixedAspect = 0.60f,
            ),
        )
        val encoded = UserPrefsData.encodeBrushAdjustments(map)
        val decoded = UserPrefsData.decodeBrushAdjustments(encoded)
        assertTrue(decoded.containsKey(EsquisseConstants.BRUSH_PENCIL))
        val adj = decoded[EsquisseConstants.BRUSH_PENCIL]!!
        assertEquals(0.55f, adj.grain!!, 1e-4f)
        assertEquals(0.40f, adj.hardness!!, 1e-4f)
        assertEquals(BrushEdgeStyle.TAPERED, adj.edgeStyle)
        assertEquals(0.60f, adj.fixedAspect!!, 1e-4f)
    }
}
