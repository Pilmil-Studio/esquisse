package fr.pilmil.esquisse.brush

import fr.pilmil.esquisse.engine.DeviceClass
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.prefs.CustomBrushStore
import fr.pilmil.esquisse.ui.ALL_BRUSHES
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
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
    fun `every family has essential and extended brushes`() {
        for (family in BrushFamily.entries) {
            val essentialInFamily = ALL_BRUSHES.filter { BrushCatalog.familyOfPreset(it.id) == family }
            val extendedInFamily = BrushCatalog.ATELIER_EXTENDED_BRUSHES.filter { it.family == family }
            assertTrue("Famille essentielle vide : $family", essentialInFamily.isNotEmpty())
            assertTrue("Famille étendue vide : $family", extendedInFamily.isNotEmpty())
        }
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
}
