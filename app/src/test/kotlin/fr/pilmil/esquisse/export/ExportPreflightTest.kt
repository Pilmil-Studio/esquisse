package fr.pilmil.esquisse.export

import fr.pilmil.esquisse.atelier.ExportFormat
import fr.pilmil.esquisse.engine.EngineNode
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.PaperFormat
import fr.pilmil.esquisse.library.FeuilletMeta
import fr.pilmil.esquisse.library.LayerFolder
import fr.pilmil.esquisse.library.PaperTexture
import fr.pilmil.esquisse.library.PaperTint
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class ExportPreflightTest {

    private fun simpleLayer(
        id: Int = 1,
        name: String = "Calque $id",
        parentId: Int = 0,
        visible: Boolean = true,
        opacity: Float = 1f,
        blendMode: Int = EsquisseConstants.BLEND_NORMAL,
        clip: Boolean = false,
        hasMask: Boolean = false,
        maskEnabled: Boolean = false,
        isVector: Boolean = false,
    ) = EngineNode(
        id = id,
        name = name,
        isGroup = false,
        parentId = parentId,
        opacity = opacity,
        blendMode = blendMode,
        visible = visible,
        clip = clip,
        hasMask = hasMask,
        maskEnabled = maskEnabled,
        isVector = isVector,
    )

    private fun groupNode(
        id: Int,
        name: String = "Groupe $id",
        parentId: Int = 0,
        visible: Boolean = true,
        opacity: Float = 1f,
        blendMode: Int = EsquisseConstants.BLEND_PASS_THROUGH,
        hasMask: Boolean = false,
        maskEnabled: Boolean = false,
    ) = EngineNode(
        id = id,
        name = name,
        isGroup = true,
        parentId = parentId,
        opacity = opacity,
        blendMode = blendMode,
        visible = visible,
        hasMask = hasMask,
        maskEnabled = maskEnabled,
    )

    @Test
    fun pixelDimensionsArePreservedForRasterLayeredAndSvgFormats() {
        val input = ExportPreflightInput(
            canvasWidthPx = 1200,
            canvasHeightPx = 1920,
            nodes = listOf(simpleLayer()),
        )
        listOf(
            ExportPreflightFormat.PNG,
            ExportPreflightFormat.JPG,
            ExportPreflightFormat.PSD,
            ExportPreflightFormat.ORA,
            ExportPreflightFormat.SVG,
        ).forEach { format ->
            val report = ExportPreflight.evaluate(format, input)
            assertEquals(1200, report.dimensions.widthPx)
            assertEquals(1920, report.dimensions.heightPx)
            assertFalse(report.dimensions.isRescaled)
            assertNull(report.dimensions.pageWidthPt)
            assertNull(report.dimensions.pageHeightPt)
        }
    }

    @Test
    fun scaledPngRegionReportsRescaledOutputDimensions() {
        val input = ExportPreflightInput(
            canvasWidthPx = 2048,
            canvasHeightPx = 2048,
            outputWidthPx = 1024,
            outputHeightPx = 512,
            nodes = listOf(simpleLayer()),
        )
        val report = ExportPreflight.evaluate(ExportPreflightFormat.PNG, input)
        assertEquals(1024, report.dimensions.widthPx)
        assertEquals(512, report.dimensions.heightPx)
        assertTrue(report.dimensions.isRescaled)
    }

    @Test
    fun pdfWithoutPhysicalFormatDownscalesToA4TargetAndAddsMargins() {
        val portrait = ExportPreflightInput(
            canvasWidthPx = 2400,
            canvasHeightPx = 3200,
            pageCount = 4,
            nodes = listOf(simpleLayer()),
        )
        val portraitPdf = ExportPreflight.evaluate(ExportPreflightFormat.PDF, portrait)
        assertEquals(1263, portraitPdf.dimensions.widthPx)
        assertEquals(1684, portraitPdf.dimensions.heightPx)
        assertEquals(PdfNotebookExporter.A4_SHORT_PT, portraitPdf.dimensions.pageWidthPt)
        assertEquals(PdfNotebookExporter.A4_LONG_PT, portraitPdf.dimensions.pageHeightPt)
        assertTrue(portraitPdf.dimensions.isRescaled)
        assertTrue(portraitPdf.dimensions.hasPageMargins)
        assertEquals(4, portraitPdf.dimensions.pageCount)

        val landscapeSmall = ExportPreflightInput(
            canvasWidthPx = 1280,
            canvasHeightPx = 800,
            nodes = listOf(simpleLayer()),
        )
        val landscapePdf = ExportPreflight.evaluate(ExportPreflightFormat.PDF, landscapeSmall)
        assertEquals(1280, landscapePdf.dimensions.widthPx)
        assertEquals(800, landscapePdf.dimensions.heightPx)
        assertEquals(PdfNotebookExporter.A4_LONG_PT, landscapePdf.dimensions.pageWidthPt)
        assertEquals(PdfNotebookExporter.A4_SHORT_PT, landscapePdf.dimensions.pageHeightPt)
        assertFalse(landscapePdf.dimensions.isRescaled)
        assertTrue(landscapePdf.dimensions.hasPageMargins)
    }

    @Test
    fun pdfWithMatchingPhysicalPaperKeepsFullPrintResolutionWithoutMargins() {
        val a4Print = PaperFormat(widthMm = 210.0, heightMm = 297.0, dpi = 300)
        val (pxW, pxH) = a4Print.pixels()!!
        val (ptW, ptH) = a4Print.points()
        val input = ExportPreflightInput(
            canvasWidthPx = pxW,
            canvasHeightPx = pxH,
            physicalPaper = a4Print,
            nodes = listOf(simpleLayer()),
        )
        val report = ExportPreflight.evaluate(ExportPreflightFormat.PDF, input)
        assertEquals(pxW, report.dimensions.widthPx)
        assertEquals(pxH, report.dimensions.heightPx)
        assertEquals(ptW, report.dimensions.pageWidthPt)
        assertEquals(ptH, report.dimensions.pageHeightPt)
        assertEquals(a4Print, report.dimensions.physicalPaper)
        assertFalse(report.dimensions.isRescaled)
        assertFalse(report.dimensions.hasPageMargins)
    }

    @Test
    fun paperAndTransparencyRulesMatchEachFormat() {
        val base = ExportPreflightInput(
            canvasWidthPx = 1200,
            canvasHeightPx = 1600,
            withPaper = false,
            paperColorArgb = PaperTint.GOLDEN_CREAM.argb,
            paperGrain = PaperTexture.FINE_GRAIN.grain,
            nodes = listOf(simpleLayer()),
        )

        // PNG sans papier : canal alpha conservé, grain coupé
        val pngTransparent = ExportPreflight.evaluate(ExportPreflightFormat.PNG, base)
        assertEquals(ExportTransparencyMode.TRANSPARENT_CANVAS, pngTransparent.paper.mode)
        assertTrue(pngTransparent.paper.preservesAlpha)
        assertFalse(pngTransparent.paper.includesPaperColor)
        assertFalse(pngTransparent.paper.includesPaperGrain)
        assertEquals(0f, pngTransparent.paper.effectiveGrain, 0f)
        assertTrue(pngTransparent.paper.canTogglePaper)

        // PNG avec papier : opaque, teinte et grain inclus
        val pngOpaque = ExportPreflight.evaluate(ExportPreflightFormat.PNG, base.copy(withPaper = true))
        assertEquals(ExportTransparencyMode.OPAQUE_PAPER, pngOpaque.paper.mode)
        assertFalse(pngOpaque.paper.preservesAlpha)
        assertTrue(pngOpaque.paper.includesPaperColor)
        assertTrue(pngOpaque.paper.includesPaperGrain)
        assertEquals(PaperTexture.FINE_GRAIN.grain, pngOpaque.paper.effectiveGrain, 0f)

        // JPG et PDF : toujours opaques sur papier, même si withPaper = false
        listOf(ExportPreflightFormat.JPG, ExportPreflightFormat.PDF).forEach { format ->
            val r = ExportPreflight.evaluate(format, base)
            assertEquals(ExportTransparencyMode.OPAQUE_PAPER, r.paper.mode)
            assertFalse(r.paper.preservesAlpha)
            assertTrue(r.paper.includesPaperColor)
            assertTrue(r.paper.includesPaperGrain)
            assertFalse(r.paper.canTogglePaper)
        }

        // PSD : calques RGBA transparents, papier limité à l'aperçu composite
        val psd = ExportPreflight.evaluate(ExportPreflightFormat.PSD, base.copy(withPaper = true))
        assertEquals(ExportTransparencyMode.LAYER_ALPHA_PAPER_PREVIEW_ONLY, psd.paper.mode)
        assertTrue(psd.paper.preservesAlpha)
        assertFalse(psd.paper.includesPaperColor)
        assertFalse(psd.paper.includesPaperGrain)

        // ORA : calques RGBA transparents + métadonnées papier Esquisse
        val ora = ExportPreflight.evaluate(ExportPreflightFormat.ORA, base.copy(withPaper = true))
        assertEquals(ExportTransparencyMode.LAYER_ALPHA_ESQUISSE_METADATA, ora.paper.mode)
        assertTrue(ora.paper.preservesAlpha)
        assertTrue(ora.paper.includesPaperColor)
        assertTrue(ora.paper.includesPaperGrain)

        // SVG avec papier : fond uni coloré mais sans grain
        val svgOpaque = ExportPreflight.evaluate(ExportPreflightFormat.SVG, base.copy(withPaper = true))
        assertEquals(ExportTransparencyMode.PAPER_FILL_NO_GRAIN, svgOpaque.paper.mode)
        assertFalse(svgOpaque.paper.preservesAlpha)
        assertTrue(svgOpaque.paper.includesPaperColor)
        assertFalse(svgOpaque.paper.includesPaperGrain)
        assertTrue(svgOpaque.paper.canTogglePaper)

        // SVG sans papier : toile transparente
        val svgTransparent = ExportPreflight.evaluate(ExportPreflightFormat.SVG, base)
        assertEquals(ExportTransparencyMode.TRANSPARENT_CANVAS, svgTransparent.paper.mode)
        assertTrue(svgTransparent.paper.preservesAlpha)
        assertFalse(svgTransparent.paper.includesPaperColor)
    }

    @Test
    fun complexStudioDocumentProducesFormatAccurateStructuralReports() {
        // Arbre de référence : groupes imbriqués (profondeur 2), groupe Transmettre à opacité réduite,
        // masques actifs (calque + groupe), masque désactivé, écrêtage, calque caché, enfant d'un groupe caché,
        // modes Produit et Ajouter, calque vectoriel.
        val nodes = listOf(
            simpleLayer(id = 1, name = "Esquisse cachée", visible = false),
            groupNode(id = 10, name = "Dossier fermé", visible = false),
            simpleLayer(id = 11, name = "Sous-calque masqué par parent", parentId = 10, visible = true),
            groupNode(
                id = 20,
                name = "Personnage",
                opacity = 0.75f,
                blendMode = EsquisseConstants.BLEND_PASS_THROUGH,
                hasMask = true,
                maskEnabled = true,
            ),
            groupNode(id = 21, name = "Visage", parentId = 20),
            simpleLayer(
                id = 22,
                name = "Aplat peau",
                parentId = 21,
                hasMask = true,
                maskEnabled = true,
            ),
            simpleLayer(
                id = 23,
                name = "Ombres",
                parentId = 21,
                blendMode = EsquisseConstants.BLEND_MULTIPLY,
                clip = true,
            ),
            simpleLayer(
                id = 24,
                name = "Lueur",
                parentId = 20,
                blendMode = EsquisseConstants.BLEND_ADD,
                hasMask = true,
                maskEnabled = false,
            ),
            simpleLayer(id = 30, name = "Encrage vectoriel", isVector = true),
        )
        val input = ExportPreflightInput(
            canvasWidthPx = 1600,
            canvasHeightPx = 2000,
            withPaper = false,
            nodes = nodes,
        )
        val reports = ExportPreflight.evaluateAll(input)

        val struct = reports.getValue(ExportPreflightFormat.PNG).structure
        assertEquals(6, struct.totalLayerCount)
        assertEquals(4, struct.visibleLayerCount)
        assertEquals(2, struct.hiddenLayerCount)
        assertEquals(3, struct.groupCount)
        assertEquals(1, struct.nestedGroupCount)
        assertEquals(1, struct.hiddenGroupCount)
        assertEquals(2, struct.maxGroupDepth)
        assertEquals(2, struct.activeMaskCount)
        assertEquals(1, struct.disabledMaskCount)
        assertEquals(1, struct.clippingMaskCount)
        assertEquals(2, struct.nonNormalBlendCount)
        assertEquals(1, struct.vectorLayerCount)

        // 1. PNG transparent : tout est aplati + avertissement modes de fusion sans fond papier
        val pngCodes = reports.getValue(ExportPreflightFormat.PNG).items.associateBy { it.code }
        assertEquals(4, pngCodes.getValue(ExportNoticeCode.ALL_LAYERS_FLATTENED).count)
        assertEquals(1, pngCodes.getValue(ExportNoticeCode.VECTOR_LAYERS_RASTERIZED).count)
        assertEquals(2, pngCodes.getValue(ExportNoticeCode.GROUPS_FLATTENED).count)
        assertEquals(2, pngCodes.getValue(ExportNoticeCode.GROUPS_FLATTENED).maxDepth)
        assertEquals(2, pngCodes.getValue(ExportNoticeCode.MASKS_FLATTENED_IN_IMAGE).count)
        assertEquals(1, pngCodes.getValue(ExportNoticeCode.CLIPPING_MASKS_BAKED).count)
        assertEquals(2, pngCodes.getValue(ExportNoticeCode.HIDDEN_NODES_OMITTED).count)
        assertEquals(2, pngCodes.getValue(ExportNoticeCode.BLEND_MODES_FLATTENED).count)
        assertTrue(ExportNoticeCode.BLEND_MODES_WITHOUT_PAPER in pngCodes)

        // 2. JPG et PDF : aplatis sur papier (pas d'alerte BLEND_MODES_WITHOUT_PAPER)
        listOf(ExportPreflightFormat.JPG, ExportPreflightFormat.PDF).forEach { flatFormat ->
            val codes = reports.getValue(flatFormat).items.associateBy { it.code }
            assertTrue(ExportNoticeCode.ALL_LAYERS_FLATTENED in codes)
            assertTrue(ExportNoticeCode.GROUPS_FLATTENED in codes)
            assertTrue(ExportNoticeCode.MASKS_FLATTENED_IN_IMAGE in codes)
            assertTrue(ExportNoticeCode.HIDDEN_NODES_OMITTED in codes)
            assertTrue(ExportNoticeCode.BLEND_MODES_FLATTENED in codes)
            assertFalse(ExportNoticeCode.BLEND_MODES_WITHOUT_PAPER in codes)
        }

        // 3. PSD : groupes, masques (actifs/désactivés/écrêtage), calques cachés et fusions conservés ;
        // seul le calque vectoriel est rastérisé.
        val psdReport = reports.getValue(ExportPreflightFormat.PSD)
        val psdCodes = psdReport.items.associateBy { it.code }
        assertTrue(psdReport.limitedItems.isEmpty())
        assertEquals(listOf(ExportNoticeCode.VECTOR_LAYERS_RASTERIZED), psdReport.flattenedItems.map { it.code })
        assertEquals(3, psdCodes.getValue(ExportNoticeCode.GROUPS_PRESERVED).count)
        assertEquals(4, psdCodes.getValue(ExportNoticeCode.MASKS_PRESERVED).count)
        assertEquals(2, psdCodes.getValue(ExportNoticeCode.HIDDEN_NODES_INCLUDED).count)
        assertEquals(2, psdCodes.getValue(ExportNoticeCode.BLEND_MODES_PRESERVED).count)

        // 4. ORA : masques actifs et écrêtage cuits dans les PNG, masque désactivé perdu,
        // groupe Transmettre à opacité partielle signalé, groupes et fusions conservés.
        val oraCodes = reports.getValue(ExportPreflightFormat.ORA).items.associateBy { it.code }
        assertEquals(1, oraCodes.getValue(ExportNoticeCode.PASS_THROUGH_OPACITY_ORA).count)
        assertEquals(2, oraCodes.getValue(ExportNoticeCode.MASKS_BAKED_INTO_LAYERS).count)
        assertEquals(1, oraCodes.getValue(ExportNoticeCode.CLIPPING_MASKS_BAKED).count)
        assertEquals(1, oraCodes.getValue(ExportNoticeCode.DISABLED_MASKS_DROPPED).count)
        assertEquals(1, oraCodes.getValue(ExportNoticeCode.VECTOR_LAYERS_RASTERIZED).count)
        assertEquals(3, oraCodes.getValue(ExportNoticeCode.GROUPS_PRESERVED).count)
        assertEquals(2, oraCodes.getValue(ExportNoticeCode.HIDDEN_NODES_INCLUDED).count)
        assertEquals(2, oraCodes.getValue(ExportNoticeCode.BLEND_MODES_PRESERVED).count)

        // 5. SVG : masque de groupe ignoré, masque de calque rastérisé en PNG, mode Ajouter non pris en charge,
        // calque vectoriel NON rastérisé, calques cachés omis.
        val svgCodes = reports.getValue(ExportPreflightFormat.SVG).items.associateBy { it.code }
        assertFalse(ExportNoticeCode.VECTOR_LAYERS_RASTERIZED in svgCodes)
        assertEquals(1, svgCodes.getValue(ExportNoticeCode.GROUP_MASKS_DROPPED_IN_SVG).count)
        assertEquals(1, svgCodes.getValue(ExportNoticeCode.MASKS_RASTERIZED_IN_SVG).count)
        assertEquals(1, svgCodes.getValue(ExportNoticeCode.CLIPPING_MASKS_BAKED).count)
        assertEquals(1, svgCodes.getValue(ExportNoticeCode.DISABLED_MASKS_DROPPED).count)
        assertEquals(2, svgCodes.getValue(ExportNoticeCode.HIDDEN_NODES_OMITTED).count)
        assertEquals(1, svgCodes.getValue(ExportNoticeCode.BLEND_ADD_UNSUPPORTED_IN_SVG).count)
        assertEquals(1, svgCodes.getValue(ExportNoticeCode.BLEND_MODES_PRESERVED).count)
        assertTrue(ExportNoticeCode.BLEND_MODES_WITHOUT_PAPER in svgCodes)
    }

    @Test
    fun svgReportsOmissionBeyondSixteenNestedGroupsAndZeroOpacityLayers() {
        val deepNodes = ArrayList<EngineNode>()
        var parent = 0
        for (level in 1..17) {
            val id = 100 + level
            deepNodes.add(groupNode(id = id, name = "G$level", parentId = parent))
            parent = id
        }
        deepNodes.add(simpleLayer(id = 200, name = "Trop profond", parentId = parent))
        deepNodes.add(simpleLayer(id = 201, name = "Opacité nulle", parentId = 0, opacity = 0f))

        val svgReport = ExportPreflight.evaluate(
            ExportPreflightFormat.SVG,
            ExportPreflightInput(canvasWidthPx = 800, canvasHeightPx = 800, nodes = deepNodes),
        )
        val codes = svgReport.items.associateBy { it.code }
        assertEquals(1, codes.getValue(ExportNoticeCode.GROUPS_EXCEED_SVG_DEPTH).count)
        assertEquals(listOf("Trop profond"), codes.getValue(ExportNoticeCode.GROUPS_EXCEED_SVG_DEPTH).nodeNames)
        assertEquals(1, codes.getValue(ExportNoticeCode.HIDDEN_NODES_OMITTED).count)
        assertEquals(listOf("Opacité nulle"), codes.getValue(ExportNoticeCode.HIDDEN_NODES_OMITTED).nodeNames)
    }

    @Test
    fun singleVisibleNormalLayerHasNoLossInPsdOrOra() {
        val input = ExportPreflightInput(
            canvasWidthPx = 1024,
            canvasHeightPx = 1024,
            nodes = listOf(simpleLayer(id = 1, name = "Croquis")),
        )
        val psd = ExportPreflight.evaluate(ExportFormat.PSD, input)
        val ora = ExportPreflight.evaluate(ExportFormat.ORA, input)
        assertFalse(psd.hasLossOrFlattening)
        assertTrue(psd.items.isEmpty())
        assertFalse(ora.hasLossOrFlattening)
        assertTrue(ora.items.isEmpty())
    }

    @Test
    fun fromFeuilletHonorsLegacyFolderHiddenLayersAndAtelierFormatMapping() {
        val meta = FeuilletMeta(
            id = "f1",
            title = "Planche 1",
            widthPx = 1200,
            heightPx = 1600,
            createdAtMs = 1L,
            updatedAtMs = 2L,
            layerFolders = listOf(
                LayerFolder(id = "d1", name = "Brouillons", layerIds = listOf(2), hidden = true),
            ),
        )
        val input = ExportPreflightInput.fromFeuillet(
            meta = meta,
            nodes = listOf(
                simpleLayer(id = 1, name = "Encrage"),
                simpleLayer(id = 2, name = "Construction"),
            ),
        )
        val png = ExportPreflight.evaluate(ExportFormat.PNG, input)
        assertEquals(1, png.structure.visibleLayerCount)
        assertEquals(1, png.structure.hiddenLayerCount)
        val hiddenNotice = png.items.first { it.code == ExportNoticeCode.HIDDEN_NODES_OMITTED }
        assertEquals(listOf("Construction"), hiddenNotice.nodeNames)

        ExportFormat.entries.forEach { atelierFmt ->
            val mapped = ExportPreflightFormat.fromAtelierFormat(atelierFmt)
            assertEquals(atelierFmt, mapped.toAtelierFormat())
        }
        assertNull(ExportPreflightFormat.PDF.toAtelierFormat())
    }

    @Test
    fun limitedNoticesAreOrderedBeforeFlattenedAndPreservedNotices() {
        val input = ExportPreflightInput(
            canvasWidthPx = 1000,
            canvasHeightPx = 1000,
            nodes = listOf(
                groupNode(id = 1, opacity = 0.5f, blendMode = EsquisseConstants.BLEND_PASS_THROUGH),
                simpleLayer(id = 2, parentId = 1, hasMask = true, maskEnabled = true),
            ),
        )
        val ora = ExportPreflight.evaluate(ExportPreflightFormat.ORA, input)
        val impacts = ora.items.map { it.impact }
        assertEquals(impacts.sortedBy { it.ordinal }, impacts)
        assertEquals(ExportImpactKind.LIMITED, impacts.first())
        assertEquals(ExportImpactKind.PRESERVED, impacts.last())
    }
}
