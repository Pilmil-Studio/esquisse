package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.engine.BrushDynamics
import fr.pilmil.esquisse.engine.EsquisseConstants
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Before
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.ByteArrayOutputStream
import java.io.File
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class BrushPackTest {
    @get:Rule
    val folder = TemporaryFolder()

    private lateinit var store: CustomBrushStore
    private lateinit var tips: BrushTipStore

    @Before
    fun setUp() {
        store = CustomBrushStore(File(folder.root, "brushes.json"))
        tips = BrushTipStore(File(folder.root, "tips"))
    }

    private val mask = ByteArray(6) { (it * 40).toByte() }

    private fun brush(name: String, tipId: Int? = null) = CustomBrush(
        id = name,
        name = name,
        basePresetId = EsquisseConstants.BRUSH_PENCIL,
        adjustment = BrushAdjustment(grain = 0.3f, dynamics = tipId?.let { BrushDynamics(spacingRatio = 0.5f, bitmapTipId = it) }),
        sizePx = 24f,
    )

    @Test
    fun aPackCarriesBrushesAndTheirTipsToAnotherLibrary() {
        val source = BrushTipStore(File(folder.root, "source"))
        source.save(1, 1, byteArrayOf(9)) // décale les identifiants : ils ne voyagent pas
        val tipId = checkNotNull(source.save(3, 2, mask))

        val pack = BrushPack.encode(listOf(brush("Encre", tipId), brush("Grain")), source)
        assertTrue(BrushPack.looksLikePack(pack))
        val result = BrushInstaller.install(checkNotNull(BrushPack.decode(pack)), tips, store)

        assertEquals(listOf("Encre", "Grain"), result.brushes.map { it.name })
        assertEquals(result.brushes, store.loadAll())
        val dynamics = checkNotNull(result.brushes[0].adjustment.dynamics)
        assertEquals(0.5f, dynamics.spacingRatio, 0f)
        val tip = checkNotNull(tips.load(dynamics.bitmapTipId))
        assertEquals(3 to 2, tip.width to tip.height)
        assertArrayEquals(mask, tip.alpha)
        assertNull(result.brushes[1].adjustment.dynamics)
        assertEquals(24f, result.brushes[1].sizePx)
    }

    @Test
    fun damagedOrHostilePacksAreRefusedWhole() {
        val tip = BrushTipStore.encode(fr.pilmil.esquisse.engine.BrushTipBitmap(0, 3, 2, mask))
        val json = """{"format":"esquisse-brush-pack","version":1,"brosses":[{"version":1,"nom":"A","base":0,"fichierPointe":"tips/0.tip"}]}"""
        assertEquals(1, BrushPack.decode(zip("pack.json" to json.toByteArray(), "tips/0.tip" to tip))?.size)

        val refused = listOf(
            "pas un zip" to "brosse".toByteArray(),
            "manifeste absent" to zip("tips/0.tip" to tip),
            "pointe absente" to zip("pack.json" to json.toByteArray()),
            "nom d'entrée libre" to zip("pack.json" to json.toByteArray(), "tips/0.tip" to tip, "../x" to tip),
            "pointe illisible" to zip("pack.json" to json.toByteArray(), "tips/0.tip" to byteArrayOf(1, 2, 3)),
            "pointe trop grosse" to zip("pack.json" to json.toByteArray(), "tips/0.tip" to ByteArray(70_000)),
            "version inconnue" to zip("pack.json" to json.replace("\"version\":1,\"brosses", "\"version\":2,\"brosses").toByteArray(), "tips/0.tip" to tip),
            "trop de brosses" to BrushPack.encode(List(CustomBrushStore.MAX_CUSTOM_BRUSHES + 1) { brush("b$it") }, tips),
        )
        for ((case, bytes) in refused) assertNull(case, BrushPack.decode(bytes))
    }

    @Test
    fun entriesSharingAnIdBecomeDistinctBrushes() {
        val entry = """{"version":1,"id":"meme","nom":"A","base":0}"""
        val json = """{"format":"esquisse-brush-pack","version":1,"brosses":[$entry,$entry]}"""
        val result = BrushInstaller.install(checkNotNull(BrushPack.decode(zip("pack.json" to json.toByteArray()))), tips, store)

        assertEquals(2, result.added.map { it.id }.toSet().size)
        assertEquals(1, store.delete(result.added[0].id).size)
    }

    @Test
    fun aDeeplyNestedManifestIsRefusedWithoutCrashing() {
        val json = """{"a":""" + "[".repeat(60_000)
        assertNull(BrushPack.decode(zip("pack.json" to json.toByteArray())))
    }

    @Test(expected = IllegalStateException::class)
    fun aBrushWhoseTipIsGoneIsNotExportedWithoutIt() {
        BrushPack.encode(listOf(brush("Encre", tipId = 7)), tips)
    }

    @Test
    fun aFullLibraryKeepsNoOrphanTip() {
        store.saveAll(List(CustomBrushStore.MAX_CUSTOM_BRUSHES - 1) { brush("vieille$it") })
        val source = BrushTipStore(File(folder.root, "source"))
        val tipId = checkNotNull(source.save(3, 2, mask))
        val candidates = checkNotNull(BrushPack.decode(BrushPack.encode(List(3) { brush("n$it", tipId) }, source)))

        val result = BrushInstaller.install(candidates, tips, store)

        assertEquals(1, result.added.size)
        assertTrue(result.libraryFull)
        assertEquals(1, File(folder.root, "tips").listFiles()?.size)
    }

    private fun zip(vararg entries: Pair<String, ByteArray>): ByteArray {
        val out = ByteArrayOutputStream()
        ZipOutputStream(out).use { zip ->
            for ((name, bytes) in entries) {
                zip.putNextEntry(ZipEntry(name))
                zip.write(bytes)
                zip.closeEntry()
            }
        }
        return out.toByteArray()
    }
}
