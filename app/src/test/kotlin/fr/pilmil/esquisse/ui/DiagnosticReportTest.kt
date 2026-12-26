package fr.pilmil.esquisse.ui

import org.junit.Assert.assertTrue
import org.junit.Test

class DiagnosticReportTest {

    @Test
    fun buildsStructuredOfflineTechnicalSummary() {
        val report = DiagnosticReport.build(
            appVersion = "1.2.0",
            versionCode = 12,
            deviceModel = "Samsung SM-T510",
            androidRelease = "11",
            sdkInt = 30,
            totalRamMib = 2048L,
            deviceClassLabel = "Modeste",
            canvasWidth = 1200,
            canvasHeight = 1920,
            budgetMib = 180,
            advisedLayers = 4,
            maxLayers = 8,
        )

        assertTrue(report.contains("Esquisse 1.2.0 (12)"))
        assertTrue(report.contains("Samsung SM-T510"))
        assertTrue(report.contains("Android: 11 (API 30)"))
        assertTrue(report.contains("RAM: 2048 MiB"))
        assertTrue(report.contains("Profile: Modeste"))
        assertTrue(report.contains("Canvas: 1200x1920"))
        assertTrue(report.contains("Budget: 180 MiB (4 advised / 8 max layers)"))
    }
}
