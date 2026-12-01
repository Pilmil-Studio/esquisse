package fr.pilmil.esquisse.engine

import fr.pilmil.esquisse.prefs.DeviceClassRecord
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class DeviceClassifierTest {

    private val mib = 1024L * 1024L

    @Test
    fun smT510IsModest() {
        // 2 Go annoncés (environ 1,8 Go rapportés), 8 × A53 à 1,6 GHz, banc lent.
        val inputs = DeviceInputs(totalMemBytes = 1_850L * mib, cores = 8, maxFreqMhz = 1600, benchUs = 20_000)
        assertEquals(DeviceClass.MODEST, DeviceClassifier.classify(inputs))
    }

    @Test
    fun recentHighEndTabletIsPowerful() {
        val inputs = DeviceInputs(totalMemBytes = 5_600L * mib, cores = 8, maxFreqMhz = 2800, benchUs = 1_500)
        assertEquals(DeviceClass.POWERFUL, DeviceClassifier.classify(inputs))
    }

    @Test
    fun midRangeTabletIsStandard() {
        val inputs = DeviceInputs(totalMemBytes = 3_600L * mib, cores = 8, maxFreqMhz = 2200, benchUs = 5_000)
        assertEquals(DeviceClass.STANDARD, DeviceClassifier.classify(inputs))
    }

    @Test
    fun slowBenchKeepsAStrongDeviceStandardOrBelow() {
        // Beaucoup de mémoire mais un banc lent (cœurs bridés) : jamais « puissant ».
        val inputs = DeviceInputs(totalMemBytes = 7_000L * mib, cores = 8, maxFreqMhz = 2800, benchUs = 6_000)
        assertEquals(DeviceClass.STANDARD, DeviceClassifier.classify(inputs))
    }

    @Test
    fun anyMissingInputFallsBackToModest() {
        val full = DeviceInputs(totalMemBytes = 5_600L * mib, cores = 8, maxFreqMhz = 2800, benchUs = 1_500)
        assertEquals(DeviceClass.MODEST, DeviceClassifier.classify(full.copy(totalMemBytes = null)))
        assertEquals(DeviceClass.MODEST, DeviceClassifier.classify(full.copy(cores = null)))
        assertEquals(DeviceClass.MODEST, DeviceClassifier.classify(full.copy(maxFreqMhz = null)))
        assertEquals(DeviceClass.MODEST, DeviceClassifier.classify(full.copy(benchUs = null)))
        assertEquals(DeviceClass.MODEST, DeviceClassifier.classify(full.copy(benchUs = 0)))
    }

    @Test
    fun profilesStayWithinEngineBoundsAndGrowWithClass() {
        val profiles = DeviceClass.entries.map { DeviceClassifier.profileFor(it) }
        for (p in profiles) {
            assertTrue(p.pboRing in 4..32)
            assertTrue(p.readbackPerFrame in 1..8)
            assertTrue(p.readbackHighWater in 16..512)
            assertTrue(p.undoRamBytes.toLong() in 4L * mib..128L * mib)
            assertTrue(p.idleSliceUs in 1_000..10_000)
        }
        val (modest, standard, powerful) = profiles
        assertTrue(modest.pboRing <= standard.pboRing && standard.pboRing <= powerful.pboRing)
        assertTrue(modest.undoRamBytes <= standard.undoRamBytes && standard.undoRamBytes <= powerful.undoRamBytes)
        // Classe modeste : valeurs d'origine du moteur, ou plus prudentes.
        assertEquals(8, modest.pboRing)
        assertEquals(8L * mib, modest.undoRamBytes.toLong())
    }

    @Test
    fun maxFrequencyIgnoresUnreadableCores() {
        assertEquals(2002, DeviceClassifier.maxFreqMhzFromKhz(listOf("1586000\n", null, "abc", "2002000", "-5")))
        assertNull(DeviceClassifier.maxFreqMhzFromKhz(listOf(null, "", "x")))
        assertNull(DeviceClassifier.maxFreqMhzFromKhz(emptyList()))
    }

    @Test
    fun storedClassIsRecomputedWhenSomethingChanged() {
        val record = DeviceClassRecord("modeste", version = 1, sdkInt = 30, appVersion = "0.4.0")
        assertTrue(DeviceClassifier.isRecordCurrent(record, version = 1, sdkInt = 30, appVersion = "0.4.0"))
        assertFalse(DeviceClassifier.isRecordCurrent(record, version = 2, sdkInt = 30, appVersion = "0.4.0"))
        assertFalse(DeviceClassifier.isRecordCurrent(record, version = 1, sdkInt = 31, appVersion = "0.4.0"))
        assertFalse(DeviceClassifier.isRecordCurrent(record, version = 1, sdkInt = 30, appVersion = "0.4.1"))
        assertFalse(DeviceClassifier.isRecordCurrent(null, version = 1, sdkInt = 30, appVersion = "0.4.0"))
        assertFalse(
            DeviceClassifier.isRecordCurrent(record.copy(deviceClass = "inconnu"), 1, 30, "0.4.0"),
        )
    }

    @Test
    fun forcedClassIdsAreParsedLeniently() {
        assertEquals(DeviceClass.POWERFUL, DeviceClass.fromId(" Puissant "))
        assertEquals(DeviceClass.MODEST, DeviceClass.fromId("modeste"))
        assertNull(DeviceClass.fromId("rapide"))
        assertNull(DeviceClass.fromId(null))
    }
}
