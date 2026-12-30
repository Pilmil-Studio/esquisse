package fr.pilmil.esquisse.export

import fr.pilmil.esquisse.atelier.ExportFormat
import fr.pilmil.esquisse.engine.EngineNode
import fr.pilmil.esquisse.engine.EsquisseConstants
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class ExchangeExportAuditTest {
    @Test
    fun simpleRasterDocumentHasNoWarningsInPsdOrOra() {
        val nodes = listOf(EngineNode(id = 1, name = "Esquisse"))
        assertFalse(ExchangeExportAudit.evaluate(ExportFormat.PSD, nodes).hasWarnings)
        assertFalse(ExchangeExportAudit.evaluate(ExportFormat.ORA, nodes).hasWarnings)
        assertFalse(ExchangeExportAudit.evaluate(ExportFormat.PNG, nodes).hasWarnings)
    }

    @Test
    fun oraReportsMasksGroupsClippingAddAndSpecialLayers() {
        val nodes = listOf(
            EngineNode(id = 1, name = "Groupe", isGroup = true, opacity = 0.6f, blendMode = EsquisseConstants.BLEND_PASS_THROUGH, hasMask = true, maskEnabled = true),
            EngineNode(id = 2, name = "Fond", parentId = 1, hasMask = true, maskEnabled = true, blendMode = EsquisseConstants.BLEND_ADD),
            EngineNode(id = 3, name = "Ombre", parentId = 1, clip = true, hasMask = true, maskEnabled = false),
            EngineNode(id = 4, name = "Trait", isVector = true),
            EngineNode(id = 5, name = "Couleurs"),
            EngineNode(id = 6, name = "Titre"),
            EngineNode(id = 7, name = "Lien"),
        )
        val report = ExchangeExportAudit.evaluate(
            format = ExportFormat.ORA,
            nodes = nodes,
            adjustLayerIds = setOf(5),
            textLayerIds = setOf(6),
            linkedLayerIds = setOf(7),
        )
        assertTrue(report.hasWarnings)
        assertTrue(report.hasLoss)
        assertTrue(report.hasFlattening)
        val codes = report.issues.map { it.code }.toSet()
        assertTrue(ExchangeIssueCode.VECTOR_RASTERIZED in codes)
        assertTrue(ExchangeIssueCode.ADJUSTMENT_LOST in codes)
        assertTrue(ExchangeIssueCode.TEXT_RASTERIZED in codes)
        assertTrue(ExchangeIssueCode.LINKED_FLATTENED in codes)
        assertTrue(ExchangeIssueCode.ORA_LAYER_MASKS_BAKED in codes)
        assertTrue(ExchangeIssueCode.ORA_GROUP_MASKS_APPLIED in codes)
        assertTrue(ExchangeIssueCode.CLIPPING_BAKED in codes)
        assertTrue(ExchangeIssueCode.DISABLED_MASKS_LOST in codes)
        assertTrue(ExchangeIssueCode.ORA_PASSTHROUGH_OPACITY in codes)
        assertTrue(ExchangeIssueCode.ORA_BLEND_ADD_VARIABLE in codes)
    }

    @Test
    fun psdPreservesStandardMasksAndGroupsButWarnsOnProjectedAndNonNative() {
        val nodes = listOf(
            EngineNode(id = 1, name = "Groupe", isGroup = true, hasMask = true, maskEnabled = true),
            EngineNode(id = 2, name = "Masqué", parentId = 1, hasMask = true, maskEnabled = true),
            EngineNode(id = 3, name = "Lié", hasMask = true, maskEnabled = true, blendMode = EsquisseConstants.BLEND_ADD),
            EngineNode(id = 4, name = "Inconnu", blendMode = 99),
        )
        val report = ExchangeExportAudit.evaluate(
            format = ExportFormat.PSD,
            nodes = nodes,
            linkedLayerIds = setOf(3),
        )
        val codes = report.issues.map { it.code }.toSet()
        assertEquals(
            setOf(
                ExchangeIssueCode.LINKED_FLATTENED,
                ExchangeIssueCode.PSD_PROJECTED_MASKS_BAKED,
                ExchangeIssueCode.PSD_BLEND_ADD_MAPPED,
                ExchangeIssueCode.BLEND_FALLBACK_NORMAL,
            ),
            codes,
        )
    }
}
