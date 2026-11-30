package fr.pilmil.esquisse.memoire

import android.graphics.Bitmap
import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.EGLContext
import android.opengl.EGLDisplay
import android.opengl.EGLSurface
import android.os.Debug
import android.util.Log
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.EsquisseEngine
import fr.pilmil.esquisse.engine.MemoryBudget
import fr.pilmil.esquisse.engine.RawSampleBuffer
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File
import java.nio.ByteBuffer
import java.util.Random
import kotlin.math.cos
import kotlin.math.sin

/**
 * Scénario mémoire scripté et rejouable (docs/conception.md §8) : feuille, 6 calques, 400 traits déterministes,
 * import de photo, annuler/rétablir ×50, exports PNG et ORA, avec un relevé de mémoire à chaque étape.
 *
 * Le document est temporaire (sous cacheDir, supprimé à la fin) : aucun carnet de l'utilisateur n'est touché.
 * Le moteur tourne sur un fil propre avec un contexte EGL hors écran (pbuffer), comme le fil GL de l'appli.
 * Sortie : `scenario-memoire.csv` dans getExternalFilesDir(null) (et une copie dans filesDir) et logcat, tag `EsqMem`.
 */
@RunWith(AndroidJUnit4::class)
class ScenarioMemoireInstrumentedTest {

    private class Releve(val etape: String, val pssKo: Int, val natifKo: Int, val graphiqueKo: Int, val codeKo: Int, val dureeMs: Long)

    private val releves = ArrayList<Releve>()
    private var debutEtapeNs = 0L

    @Test
    fun scenarioMemoireRespecteLeBudget() {
        val context = InstrumentationRegistry.getInstrumentation().targetContext
        val dossier = File(context.cacheDir, "scenario-memoire-${System.nanoTime()}").apply { mkdirs() }
        val docDir = File(dossier, "doc").apply { mkdirs() }
        var erreur: Throwable? = null

        // Tous les appels moteur partent d'un seul fil, qui porte le contexte EGL (comme le fil GL de l'appli).
        val fil = Thread({
            try {
                executer(context, docDir, dossier)
            } catch (t: Throwable) {
                erreur = t
            }
        }, "esq-scenario-gl")
        try {
            fil.start()
            fil.join()
            erreur?.let { throw it }
        } finally {
            ecrireCsv(context)
            dossier.deleteRecursively()
        }

        // Version de débogage : le code n'y est ni compressé ni optimisé (environ 67 Mo de plus que la version
        // publiable, mesuré sur SM-T510). On le retire alors du PSS comparé au budget ; la version publiable compte tout.
        val debogage = (context.applicationInfo.flags and android.content.pm.ApplicationInfo.FLAG_DEBUGGABLE) != 0
        fun pssBudget(r: Releve) = if (debogage && r.codeKo > 0) r.pssKo - r.codeKo else r.pssKo
        val maxi = releves.maxByOrNull { pssBudget(it) }!!
        assertTrue(
            "PSS maximal ${pssBudget(maxi)} ko${if (debogage) " (hors code, version de débogage)" else ""} à l'étape " +
                "« ${maxi.etape} » : budget de $BUDGET_PSS_KO ko dépassé",
            pssBudget(maxi) < BUDGET_PSS_KO,
        )
    }

    private fun executer(context: android.content.Context, docDir: File, dossier: File) {
        val egl = EglHorsEcran()
        var engine: EsquisseEngine? = null
        try {
            egl.ouvrir()
            debutEtapeNs = System.nanoTime()
            releve("depart")

            // Taille de feuille et budget calculés comme dans l'appli (2048×2048 si l'appareil le permet).
            val budget = MemoryBudget.measureAndCalculate(context)
            val w = budget.canvasWidth
            val h = budget.canvasHeight
            Log.i(TAG, "feuille ${w}x$h, budget moteur ${budget.engineBudgetBytes} octets, plafond ${budget.totalCeilingBytes}")

            engine = EsquisseEngine(budget.engineBudgetBytes, w, h, dpPerPx = 1f)
            assertTrue("moteur non créé", engine.isCreated)
            engine.bindGlThread()
            assertEquals(EsquisseConstants.ES_OK, engine.docOpen(docDir.absolutePath))
            assertEquals(EsquisseConstants.ES_OK, engine.glInit())
            releve("ouverture_feuille")

            // 6 calques : ceux qui existent déjà, complétés par le haut.
            while (engine.layerCount() < NB_CALQUES) {
                assertTrue("ajout de calque", engine.layerAdd(engine.layerCount()) >= 0)
            }
            val calques = engine.layers()
            // Quelques réglages courants : fusion Produit et opacité réduite.
            engine.layerSetProps(calques[2].id, 1f, EsquisseConstants.BLEND_MULTIPLY, true, false, false)
            engine.layerSetProps(calques[4].id, 0.7f, EsquisseConstants.BLEND_NORMAL, true, false, false)
            releve("calques_6")

            // 400 traits déterministes, répartis sur les calques, relevé tous les 100.
            val rng = Random(GRAINE)
            val echantillons = RawSampleBuffer(128)
            val matrice = floatArrayOf(1f, 0f, 0f, 0f, 1f, 0f, 0f, 0f, 1f) // écran = toile
            for (i in 0 until NB_TRAITS) {
                val calque = calques[i % calques.size]
                engine.layerSetActive(calque.id)
                tracer(engine, rng, echantillons, matrice, w, h, BROSSES[i % BROSSES.size])
                engine.idle(2000)
                if ((i + 1) % 100 == 0) releve("traits_${i + 1}")
            }
            // Travail de fond restant (écriture des tuiles froides, compactage).
            var tranches = 0
            while (engine.idle(5000) == 1 && tranches < 200) tranches++
            releve("traits_idle")

            // Photo synthétique par le chemin d'import de l'appli (tampon direct RGBA, mode normal puis « Extraire le trait »).
            val photo = photoSynthetique(PHOTO_W, PHOTO_H)
            val rgba = ByteBuffer.allocateDirect(PHOTO_W * PHOTO_H * 4)
            photo.copyPixelsToBuffer(rgba)
            photo.recycle()
            rgba.rewind()
            assertTrue("import photo", engine.importImage(rgba, PHOTO_W, PHOTO_H, EsquisseConstants.IMPORT_NORMAL) >= 0)
            releve("import_photo")
            rgba.rewind()
            assertTrue("import extraire le trait", engine.importImage(rgba, PHOTO_W, PHOTO_H, EsquisseConstants.IMPORT_EXTRACT_LINE) >= 0)
            releve("import_extraire_trait")

            // Annuler puis rétablir 50 fois.
            var annules = 0
            repeat(NB_ANNULATIONS) { if (engine.undo() == 1) annules++ }
            releve("annuler_50")
            var retablis = 0
            repeat(NB_ANNULATIONS) { if (engine.redo() == 1) retablis++ }
            releve("retablir_50")
            Log.i(TAG, "annulations effectives $annules/$NB_ANNULATIONS, rétablissements $retablis/$NB_ANNULATIONS")
            assertEquals("rétablissements = annulations", annules, retablis)

            // Exports dans cacheDir (dossier temporaire du test).
            val png = File(dossier, "export.png")
            assertEquals(EsquisseConstants.ES_OK, engine.exportPng(png.absolutePath, true))
            assertTrue("PNG vide", png.length() > 0L)
            releve("export_png")
            val ora = File(dossier, "export.ora")
            assertEquals(EsquisseConstants.ES_OK, engine.exportOra(ora.absolutePath))
            assertTrue("ORA vide", ora.length() > 0L)
            releve("export_ora")
            Log.i(TAG, "export.png ${png.length()} octets, export.ora ${ora.length()} octets")

            engine.docClose()
            engine.glRelease()
            engine.destroy()
            engine = null
            releve("fermeture")
        } finally {
            try {
                engine?.let { it.glRelease(); it.destroy() }
            } catch (_: Throwable) {
            }
            egl.fermer()
        }
    }

    /** Un trait de 40 à 120 points : marche aléatoire à direction lissée, pression sinusoïdale, une mesure toutes les 8 ms. */
    private fun tracer(
        engine: EsquisseEngine,
        rng: Random,
        buf: RawSampleBuffer,
        matrice: FloatArray,
        w: Int,
        h: Int,
        brosse: Int,
    ) {
        val n = 40 + rng.nextInt(81)
        var x = 100f + rng.nextFloat() * (w - 200)
        var y = 100f + rng.nextFloat() * (h - 200)
        var angle = rng.nextFloat() * 6.2831855f
        val pas = 6f + rng.nextFloat() * 8f
        val rayon = 3f + rng.nextFloat() * 21f
        val couleur = 0xFF000000.toInt() or rng.nextInt(0x1000000)
        val opacite = if (brosse == EsquisseConstants.BRUSH_WATERCOLOR) 0.6f else 0.6f + rng.nextFloat() * 0.4f
        val graine = rng.nextLong()
        val phase = rng.nextFloat() * 6.2831855f
        val t0 = 1000.0 + rng.nextInt(100000)

        buf.clear()
        for (k in 0 until n) {
            val pression = 0.25f + 0.7f * (0.5f + 0.5f * sin(phase + k * 0.12f))
            buf.add(x, y, t0 + k * 8.0, pression, -1f, 0f, 0f)
            angle += (rng.nextFloat() - 0.5f) * 0.5f
            x = (x + cos(angle) * pas).coerceIn(10f, w - 10f)
            y = (y + sin(angle) * pas).coerceIn(10f, h - 10f)
        }
        val rc = engine.strokeBegin(
            brush = brosse,
            baseRadius = rayon,
            colorArgb = couleur,
            opacity = opacite,
            seed = graine,
            viewScreenToCanvas = matrice,
            sx = buf.floats[0],
            sy = buf.floats[1],
            tMs = buf.timestamps[0],
            pressure = buf.floats[2],
            touchMajor = buf.floats[3],
            tilt = buf.floats[4],
            orientation = buf.floats[5],
        )
        assertEquals("strokeBegin", EsquisseConstants.ES_OK, rc)
        // Le premier échantillon part dans strokeBegin ; les suivants dans strokeAdd (par paquets de 4, comme des événements).
        val suite = RawSampleBuffer(8)
        var k = 1
        while (k < n) {
            suite.clear()
            var j = 0
            while (j < 4 && k + j < n) {
                val b = (k + j) * EsquisseConstants.SAMPLE_FLOAT_STRIDE
                suite.add(buf.floats[b], buf.floats[b + 1], buf.timestamps[k + j], buf.floats[b + 2], buf.floats[b + 3], buf.floats[b + 4], buf.floats[b + 5])
                j++
            }
            engine.strokeAdd(suite)
            k += j
        }
        assertEquals("strokeEnd", EsquisseConstants.ES_OK, engine.strokeEnd())
    }

    /** Photo synthétique non uniforme (dégradés, cercles, bruit fixe) : de quoi donner du travail à l'import et à l'extraction du trait. */
    private fun photoSynthetique(w: Int, h: Int): Bitmap {
        val rng = Random(GRAINE + 1)
        val px = IntArray(w * h)
        for (y in 0 until h) {
            for (x in 0 until w) {
                val cx = (x % 256) - 128
                val cy = (y % 256) - 128
                val disque = if (cx * cx + cy * cy < 90 * 90) 60 else 0
                val r = (x * 255 / w + disque + rng.nextInt(24)).coerceIn(0, 255)
                val g = (y * 255 / h + rng.nextInt(24)).coerceIn(0, 255)
                val b = (((x + y) * 255) / (w + h) + rng.nextInt(24)).coerceIn(0, 255)
                px[y * w + x] = (0xFF shl 24) or (r shl 16) or (g shl 8) or b
            }
        }
        return Bitmap.createBitmap(px, w, h, Bitmap.Config.ARGB_8888)
    }

    private fun releve(etape: String) {
        val info = Debug.MemoryInfo()
        Debug.getMemoryInfo(info)
        fun stat(cle: String, repli: Int) = info.getMemoryStat(cle)?.toIntOrNull() ?: repli
        val duree = (System.nanoTime() - debutEtapeNs) / 1_000_000L
        val r = Releve(
            etape = etape,
            pssKo = info.totalPss,
            natifKo = stat("summary.native-heap", info.nativePss),
            graphiqueKo = stat("summary.graphics", -1),
            codeKo = stat("summary.code", -1),
            dureeMs = duree,
        )
        releves.add(r)
        Log.i(TAG, ligne(r))
        debutEtapeNs = System.nanoTime()
    }

    private fun ligne(r: Releve) = "${r.etape},${r.pssKo},${r.natifKo},${r.graphiqueKo},${r.codeKo},${r.dureeMs}"

    private fun ecrireCsv(context: android.content.Context) {
        val texte = buildString {
            append(CSV_ENTETE).append('\n')
            releves.forEach { append(ligne(it)).append('\n') }
        }
        // Copie dans filesDir : repli lisible par `run-as` si le dossier externe n'est pas accessible depuis le poste.
        File(context.filesDir, CSV_NOM).writeText(texte)
        context.getExternalFilesDir(null)?.let { File(it, CSV_NOM).writeText(texte) }
    }

    /** Contexte OpenGL ES 3 sur une surface pbuffer, courant sur le fil appelant. */
    private class EglHorsEcran {
        private var affichage: EGLDisplay = EGL14.EGL_NO_DISPLAY
        private var contexte: EGLContext = EGL14.EGL_NO_CONTEXT
        private var surface: EGLSurface = EGL14.EGL_NO_SURFACE

        fun ouvrir() {
            affichage = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
            val version = IntArray(2)
            check(EGL14.eglInitialize(affichage, version, 0, version, 1)) { "eglInitialize" }
            val attributs = intArrayOf(
                EGL14.EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
                EGL14.EGL_SURFACE_TYPE, EGL14.EGL_PBUFFER_BIT,
                EGL14.EGL_RED_SIZE, 8, EGL14.EGL_GREEN_SIZE, 8, EGL14.EGL_BLUE_SIZE, 8, EGL14.EGL_ALPHA_SIZE, 8,
                EGL14.EGL_NONE,
            )
            val configs = arrayOfNulls<EGLConfig>(1)
            val nb = IntArray(1)
            check(EGL14.eglChooseConfig(affichage, attributs, 0, configs, 0, 1, nb, 0) && nb[0] > 0) { "eglChooseConfig" }
            contexte = EGL14.eglCreateContext(
                affichage, configs[0], EGL14.EGL_NO_CONTEXT,
                intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 3, EGL14.EGL_NONE), 0,
            )
            check(contexte != EGL14.EGL_NO_CONTEXT) { "eglCreateContext" }
            surface = EGL14.eglCreatePbufferSurface(
                affichage, configs[0], intArrayOf(EGL14.EGL_WIDTH, 64, EGL14.EGL_HEIGHT, 64, EGL14.EGL_NONE), 0,
            )
            check(surface != EGL14.EGL_NO_SURFACE) { "eglCreatePbufferSurface" }
            check(EGL14.eglMakeCurrent(affichage, surface, surface, contexte)) { "eglMakeCurrent" }
        }

        fun fermer() {
            if (affichage == EGL14.EGL_NO_DISPLAY) return
            EGL14.eglMakeCurrent(affichage, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT)
            if (surface != EGL14.EGL_NO_SURFACE) EGL14.eglDestroySurface(affichage, surface)
            if (contexte != EGL14.EGL_NO_CONTEXT) EGL14.eglDestroyContext(affichage, contexte)
            EGL14.eglTerminate(affichage)
            affichage = EGL14.EGL_NO_DISPLAY
        }
    }

    companion object {
        const val TAG = "EsqMem"
        const val CSV_NOM = "scenario-memoire.csv"
        const val CSV_ENTETE = "etape,pss_ko,natif_ko,graphique_ko,code_ko,duree_ms"

        /** Cible de docs/conception.md §8 : 200 Mo de PSS. */
        const val BUDGET_PSS_KO = 200 * 1024

        private const val EGL_OPENGL_ES3_BIT = 0x0040
        private const val GRAINE = 20261130L
        private const val NB_CALQUES = 6
        private const val NB_TRAITS = 400
        private const val NB_ANNULATIONS = 50
        private const val PHOTO_W = 2048
        private const val PHOTO_H = 1536

        // Crayon, stylo, pinceau, feutre, doux, aquarelle (deux fois : la plus coûteuse), estompe.
        private val BROSSES = intArrayOf(
            EsquisseConstants.BRUSH_PENCIL,
            EsquisseConstants.BRUSH_PEN,
            EsquisseConstants.BRUSH_BRUSH,
            EsquisseConstants.BRUSH_MARKER,
            EsquisseConstants.BRUSH_SOFT,
            EsquisseConstants.BRUSH_WATERCOLOR,
            EsquisseConstants.BRUSH_WATERCOLOR,
            EsquisseConstants.BRUSH_SMUDGE,
        )
    }
}
