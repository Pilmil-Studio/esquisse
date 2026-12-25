package fr.pilmil.esquisse.engine

import fr.pilmil.esquisse.atelier.AtelierCapabilities
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.flowOf
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.yield
import org.junit.After
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Test

class DeviceProfileFlowTest {
    private val gib = 1024L * MemoryBudget.MIB

    @Before
    fun unresolved() = DeviceProfile.publish(null)

    @After
    fun reset() = DeviceProfile.publish(null)

    @Test
    fun subscribersLearnTheClassDuringTheSession() = runBlocking {
        assertNull(DeviceProfile.resolvedClassFlow.value)
        assertEquals(DeviceClass.MODEST, DeviceProfile.sessionClass())

        val seen = mutableListOf<Int>()
        val budget = MemoryBudgetResult(512L * MemoryBudget.MIB, 64L * MemoryBudget.MIB, 4096, 4096)
        val job = launch(start = CoroutineStart.UNDISPATCHED) {
            AtelierCapabilities.flow(flowOf(budget)).collect { seen += it.advisedLayerCount }
        }
        yield()
        DeviceProfile.publish(DeviceClass.POWERFUL)
        while (seen.size < 2) yield()
        job.cancel()

        assertEquals(listOf(AtelierCapabilities.ADVISED_LAYERS_MODEST, AtelierCapabilities.ADVISED_LAYERS_POWERFUL), seen)
        assertEquals(DeviceClass.POWERFUL, DeviceProfile.sessionClass())
    }

    @Test
    fun capacityRisesOnceTheClassIsKnown() = runBlocking {
        assertEquals(RamTier.RAM_4G, DeviceProfile.capacityFlow(8L * gib).first().tier)
        DeviceProfile.publish(DeviceClass.POWERFUL)
        assertEquals(RamTier.RAM_6_8G, DeviceProfile.capacityFlow(8L * gib).first().tier)
    }

    @Test
    fun twoGigabyteDevicesStayUnder200MibWhateverTheClass() = runBlocking {
        assertEquals(200L * MemoryBudget.MIB, RamTier.RAM_2G.maxBudgetBytes)
        for (deviceClass in listOf(null) + DeviceClass.entries) {
            DeviceProfile.publish(deviceClass)
            val capacity = DeviceProfile.capacityFlow(1_900L * MemoryBudget.MIB).first()
            assertEquals(RamTier.RAM_2G, capacity.tier)
            val budget = MemoryBudget.calculate(availMemBytes = 16L * gib, largeMemoryClassMb = 2_048, tier = capacity.tier)
            assertTrue(budget.totalCeilingBytes <= MemoryBudget.MAX_BUDGET_BYTES)
        }
    }
}
