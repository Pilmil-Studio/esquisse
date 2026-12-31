package fr.pilmil.esquisse.brush

import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.prefs.BrushAdjustment
import fr.pilmil.esquisse.prefs.CustomBrush
import fr.pilmil.esquisse.prefs.CustomBrushStore
import fr.pilmil.esquisse.ui.ALL_BRUSHES
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNotEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertTrue
import org.junit.Test

class BrushCatalogTest {

    @Test
    fun `extended brush ids are unique and non blank`() {
        val ids = BrushCatalog.ATELIER_EXTENDED_BRUSHES.map { it.id }
        assertTrue(ids.all { it.isNotBlank() })
        assertEquals(ids.size, ids.toSet().size)
    }

    @Test
    fun `every family has essential and four extended brushes`() {
        for (family in BrushFamily.entries) {
            val essentialInFamily = ALL_BRUSHES.filter { BrushCatalog.familyOfPreset(it.id) == family }
            val extendedInFamily = BrushCatalog.ATELIER_EXTENDED_BRUSHES.filter { it.family == family }
            assertTrue("Famille essentielle vide : $family", essentialInFamily.isNotEmpty())
            assertEquals("4 brosses étendues attendues pour $family", 4, extendedInFamily.size)
        }
        assertEquals(16, BrushCatalog.ATELIER_EXTENDED_BRUSHES.size)
    }

    @Test
    fun `carnet core brush set stays light and preserves legacy esqbrush decoding`() {
        assertEquals(7, BrushCatalog.CARNET_CORE_BRUSH_IDS.size)
        assertTrue(BrushCatalog.CARNET_CORE_BRUSH_IDS.all { BrushCatalog.isProtectedPreset(it) })
        // Ancien format .esqbrush v1 minimal (sans champ dynamique).
        val legacyJson = """{"version":1,"nom":"Mon crayon","base":0,"grain":0.7,"durete":0.6,"pointeSeche":true}"""
        val decoded = checkNotNull(CustomBrushStore.decodeEsqBrush(legacyJson))
        assertEquals("Mon crayon", decoded.name)
        assertEquals(EsquisseConstants.BRUSH_PENCIL, decoded.basePresetId)
        assertEquals(0.7f, decoded.adjustment.grain ?: -1f, 0.001f)
        assertEquals(fr.pilmil.esquisse.prefs.BrushTipShape.DRY, decoded.adjustment.tipShape)
    }

    @Test
    fun `essential carnet brush set and ids remain unchanged`() {
        val essential = BrushCatalog.essentialBrushes()
        assertEquals(ALL_BRUSHES, essential)
        val expectedIds = setOf(
            EsquisseConstants.BRUSH_PENCIL,
            EsquisseConstants.BRUSH_PEN,
            EsquisseConstants.BRUSH_BRUSH,
            EsquisseConstants.BRUSH_MARKER,
            EsquisseConstants.BRUSH_SOFT,
            EsquisseConstants.BRUSH_WATERCOLOR,
            EsquisseConstants.BRUSH_SMUDGE,
            EsquisseConstants.BRUSH_CHARCOAL,
            EsquisseConstants.BRUSH_BRUSH_PEN,
            EsquisseConstants.BRUSH_GOUACHE,
            EsquisseConstants.BRUSH_AIRBRUSH,
            EsquisseConstants.BRUSH_G_PEN,
            EsquisseConstants.BRUSH_MECHANICAL_PENCIL,
            EsquisseConstants.BRUSH_CALLIGRAPHY,
            EsquisseConstants.BRUSH_SPLATTER,
        )
        assertEquals(expectedIds, essential.map { it.id }.toSet())
    }

    @Test
    fun `extended brushes are disabled in carnet mode and on modest devices`() {
        assertFalse(BrushCatalog.isExtendedCatalogEnabled(isAtelierMode = false, deviceClass = DeviceClass.MODEST))
        assertFalse(BrushCatalog.isExtendedCatalogEnabled(isAtelierMode = false, deviceClass = DeviceClass.STANDARD))
        assertFalse(BrushCatalog.isExtendedCatalogEnabled(isAtelierMode = false, deviceClass = DeviceClass.POWERFUL))
        assertFalse(BrushCatalog.isExtendedCatalogEnabled(isAtelierMode = true, deviceClass = DeviceClass.MODEST))

        val carnetGrouped = BrushCatalog.catalogByFamily(isAtelierMode = false, deviceClass = DeviceClass.POWERFUL)
        val modestAtelierGrouped = BrushCatalog.catalogByFamily(isAtelierMode = true, deviceClass = DeviceClass.MODEST)
        for (grouped in listOf(carnetGrouped, modestAtelierGrouped)) {
            val allItems = grouped.values.flatten()
            assertEquals(ALL_BRUSHES.size, allItems.size)
            assertTrue(allItems.none { it is BrushCatalogItem.Extended })
        }
    }

    @Test
    fun `extended brushes appear grouped by family in atelier on standard and powerful devices`() {
        for (deviceClass in listOf(DeviceClass.STANDARD, DeviceClass.POWERFUL)) {
            assertTrue(BrushCatalog.isExtendedCatalogEnabled(isAtelierMode = true, deviceClass = deviceClass))
            val grouped = BrushCatalog.catalogByFamily(isAtelierMode = true, deviceClass = deviceClass)
            assertEquals(BrushFamily.entries.toSet(), grouped.keys)
            val totalItems = grouped.values.flatten()
            assertEquals(ALL_BRUSHES.size + BrushCatalog.ATELIER_EXTENDED_BRUSHES.size, totalItems.size)
            assertTrue(totalItems.any { it is BrushCatalogItem.Extended })
        }
    }

    @Test
    fun `family filter returns only matching family`() {
        val filtered = BrushCatalog.catalogByFamily(
            isAtelierMode = true,
            deviceClass = DeviceClass.STANDARD,
            familyFilter = BrushFamily.INKING,
        )
        assertEquals(setOf(BrushFamily.INKING), filtered.keys)
        assertTrue(filtered.getValue(BrushFamily.INKING).all { it.family == BrushFamily.INKING })
    }

    @Test
    fun `all extended brushes have valid base presets ranges and overrides`() {
        for (preset in BrushCatalog.ATELIER_EXTENDED_BRUSHES) {
            assertTrue("Base invalide pour ${preset.id}", CustomBrushStore.isValidBasePreset(preset.basePresetId))
            assertTrue(preset.minSizePx > 0f)
            assertTrue(preset.minSizePx <= preset.defaultSizePx)
            assertTrue(preset.defaultSizePx <= preset.maxSizePx)
            assertTrue(preset.defaultOpacity in 0.05f..1.0f)
            assertNotNull("Overrides attendus pour ${preset.id}", preset.adjustment.toOverrides())

            val descriptor = preset.toBrushDescriptor()
            assertEquals(preset.basePresetId, descriptor.id)
            assertEquals(preset.nameRes, descriptor.nameRes)

            val custom = preset.toCustomBrush("Test ${preset.id}")
            assertEquals(preset.basePresetId, custom.basePresetId)
            assertEquals(preset.adjustment, custom.adjustment)
            assertNotNull(BrushCatalog.findExtendedBrush(preset.id))
        }
    }

    @Test
    fun `editing an atelier brush never targets the carnet preset it is based on`() {
        val edited = BrushAdjustment(hardness = 0.1f)
        for (preset in BrushCatalog.ATELIER_EXTENDED_BRUSHES) {
            assertTrue(BrushCatalog.isProtectedPreset(preset.basePresetId))
            val result = BrushCatalog.resolveEdit(BrushEditSource.Extended(preset), edited, "Ma version")
            val brush = (result as BrushEditResult.SaveCustom).brush
            assertFalse(BrushCatalog.isReservedId(brush.id))
            assertEquals("Ma version", brush.name)
            assertEquals(edited, brush.adjustment)
        }
    }

    @Test
    fun `custom and essential edits keep their own target`() {
        val mine = CustomBrush("perso", "Avant", EsquisseConstants.BRUSH_PEN, BrushAdjustment())
        val edited = BrushAdjustment(grain = 0.4f)

        assertEquals(
            BrushEditResult.SaveCustom(mine.copy(name = "Après", adjustment = edited)),
            BrushCatalog.resolveEdit(BrushEditSource.Custom(mine), edited, "Après"),
        )
        assertEquals(
            BrushEditResult.AdjustEssential(EsquisseConstants.BRUSH_PEN, edited),
            BrushCatalog.resolveEdit(BrushEditSource.Essential(EsquisseConstants.BRUSH_PEN), edited, ""),
        )
        val usurper = mine.copy(id = "atelier_pastel")
        val renamed = BrushCatalog.resolveEdit(BrushEditSource.Custom(usurper), edited, "Après") as BrushEditResult.SaveCustom
        assertNotEquals("atelier_pastel", renamed.brush.id)
    }

    @Test
    fun `family sections list every brush once`() {
        val sections = BrushCatalog.familySections(isAtelierMode = true, deviceClass = DeviceClass.STANDARD)

        assertEquals(BrushFamily.entries, sections.map { it.family })
        assertEquals(ALL_BRUSHES.toSet(), sections.flatMap { it.essentials }.toSet())
        assertEquals(BrushCatalog.ATELIER_EXTENDED_BRUSHES.toSet(), sections.flatMap { it.extended }.toSet())
        assertTrue(BrushCatalog.familySections(false, DeviceClass.POWERFUL).all { it.extended.isEmpty() })
    }

    @Test
    fun `dynamics profile describes the preset or its base`() {
        val charcoal = checkNotNull(BrushCatalog.findExtendedBrush("atelier_dry_charcoal")).dynamicsProfile
        assertEquals(1.6f, checkNotNull(charcoal.dualTip).scale, 0f)
        assertTrue(charcoal.contourNoise > 0f)
        assertFalse(charcoal.hasColorJitter)

        val sanguine = checkNotNull(BrushCatalog.findExtendedBrush("atelier_sanguine"))
        assertTrue(sanguine.dynamicsProfile.hasColorJitter)
        assertEquals(0.90f, sanguine.dynamicsProfile.tiltResponse, 0f)
        assertEquals(sanguine.toBrushDescriptor().defaultSpeedSensitivity, sanguine.dynamicsProfile.velocityResponse, 0f)
    }

    @Test
    fun `dynamics of atelier brushes survive the custom brush format`() {
        for (preset in BrushCatalog.ATELIER_EXTENDED_BRUSHES) {
            val brush = preset.toCustomBrush("Copie")
            val back = checkNotNull(CustomBrushStore.decodeEsqBrush(CustomBrushStore.encodeEsqBrush(brush)))
            assertEquals(preset.id, brush.adjustment, back.adjustment)
        }
    }
}
