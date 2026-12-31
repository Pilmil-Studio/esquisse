package fr.pilmil.esquisse.export

import fr.pilmil.esquisse.atelier.ExportFormat
import fr.pilmil.esquisse.engine.EngineNode
import fr.pilmil.esquisse.engine.EsquisseConstants
import fr.pilmil.esquisse.engine.PaperFormat
import fr.pilmil.esquisse.library.FeuilletMeta
import fr.pilmil.esquisse.library.PaperTint
import fr.pilmil.esquisse.library.groupHiddenLayerIds
import kotlin.math.max
import kotlin.math.min
import kotlin.math.roundToInt

/** Formats couverts par le précontrôle avant export. */
enum class ExportPreflightFormat(
    val ext: String,
    val mime: String,
    val supportsPaperToggle: Boolean,
    val preservesLayerTree: Boolean,
) {
    PNG(ext = "png", mime = "image/png", supportsPaperToggle = true, preservesLayerTree = false),
    JPG(ext = "jpg", mime = "image/jpeg", supportsPaperToggle = false, preservesLayerTree = false),
    PDF(ext = "pdf", mime = "application/pdf", supportsPaperToggle = false, preservesLayerTree = false),
    PSD(ext = "psd", mime = "image/vnd.adobe.photoshop", supportsPaperToggle = false, preservesLayerTree = true),
    ORA(ext = "ora", mime = "image/openraster", supportsPaperToggle = false, preservesLayerTree = true),
    SVG(ext = "svg", mime = "image/svg+xml", supportsPaperToggle = true, preservesLayerTree = true),
    ;

    fun toAtelierFormat(): ExportFormat? = when (this) {
        PNG -> ExportFormat.PNG
        JPG -> ExportFormat.JPG
        PDF -> null
        PSD -> ExportFormat.PSD
        ORA -> ExportFormat.ORA
        SVG -> ExportFormat.SVG
    }

    companion object {
        fun fromAtelierFormat(format: ExportFormat): ExportPreflightFormat = when (format) {
            ExportFormat.PNG -> PNG
            ExportFormat.JPG -> JPG
            ExportFormat.PSD -> PSD
            ExportFormat.ORA -> ORA
            ExportFormat.SVG -> SVG
        }
    }
}

/** État du document et options d'export servant d'entrée au calcul pur de [ExportPreflight]. */
data class ExportPreflightInput(
    val canvasWidthPx: Int,
    val canvasHeightPx: Int,
    val nodes: List<EngineNode> = emptyList(),
    val withPaper: Boolean = true,
    val paperColorArgb: Int = PaperTint.DEFAULT.argb,
    val paperGrain: Float = -1f,
    val physicalPaper: PaperFormat? = null,
    val outputWidthPx: Int = canvasWidthPx,
    val outputHeightPx: Int = canvasHeightPx,
    val pageCount: Int = 1,
    val extraHiddenLayerIds: Set<Int> = emptySet(),
) {
    companion object {
        fun fromFeuillet(
            meta: FeuilletMeta,
            nodes: List<EngineNode> = emptyList(),
            canvasWidthPx: Int = meta.widthPx,
            canvasHeightPx: Int = meta.heightPx,
            withPaper: Boolean = true,
            paperColorArgb: Int = meta.paperColorArgb,
            paperGrain: Float = meta.paperGrain,
            pageCount: Int = 1,
        ): ExportPreflightInput = ExportPreflightInput(
            canvasWidthPx = canvasWidthPx,
            canvasHeightPx = canvasHeightPx,
            nodes = nodes,
            withPaper = withPaper,
            paperColorArgb = paperColorArgb,
            paperGrain = paperGrain,
            physicalPaper = meta.physicalPaper,
            outputWidthPx = canvasWidthPx,
            outputHeightPx = canvasHeightPx,
            pageCount = pageCount,
            extraHiddenLayerIds = meta.layerFolders.groupHiddenLayerIds().toSet(),
        )
    }
}

/** Dimensions finales produites par le format choisi. */
data class ExportDimensions(
    val canvasWidthPx: Int,
    val canvasHeightPx: Int,
    val widthPx: Int,
    val heightPx: Int,
    val pageWidthPt: Int? = null,
    val pageHeightPt: Int? = null,
    val physicalPaper: PaperFormat? = null,
    val hasPageMargins: Boolean = false,
    val pageCount: Int = 1,
) {
    val isRescaled: Boolean
        get() = widthPx != canvasWidthPx || heightPx != canvasHeightPx
}

/** Comportement de la transparence et du fond papier selon le format et l'option [ExportPreflightInput.withPaper]. */
enum class ExportTransparencyMode {
    /** Image finale opaque composée sur la teinte et le grain du papier. */
    OPAQUE_PAPER,

    /** Fond transparent conservé ; ni teinte ni grain de papier. */
    TRANSPARENT_CANVAS,

    /** Calques RGBA transparents ; le papier n'apparaît que dans l'aperçu composite RGB du PSD. */
    LAYER_ALPHA_PAPER_PREVIEW_ONLY,

    /** Calques RGBA transparents ; papier enregistré dans les attributs Esquisse et `mergedimage.png`. */
    LAYER_ALPHA_ESQUISSE_METADATA,

    /** Rectangle SVG opaque à la teinte du papier, sans texture de grain. */
    PAPER_FILL_NO_GRAIN,
}

/** Bilan de transparence et de rendu du fond papier. */
data class ExportPaperReport(
    val mode: ExportTransparencyMode,
    val preservesAlpha: Boolean,
    val includesPaperColor: Boolean,
    val includesPaperGrain: Boolean,
    val paperColorArgb: Int,
    val effectiveGrain: Float,
    val canTogglePaper: Boolean,
)

/** Famille structurelle concernée par un constat de précontrôle. */
enum class ExportPreflightCategory {
    LAYERS,
    MASKS,
    GROUPS,
    HIDDEN_LAYERS,
    BLEND_MODES,
}

/** Niveau d'effet de l'export sur un élément du document. */
enum class ExportImpactKind {
    /** Élément ou réglage limité, omis ou susceptible de changer d'aspect. */
    LIMITED,

    /** Élément aplati ou cuit dans les pixels (rendu figé, non rééditable). */
    FLATTENED,

    /** Élément conservé et rééditable dans le fichier exporté. */
    PRESERVED,
}

/** Code stable de chaque constat de précontrôle, indépendant de la langue d'affichage. */
enum class ExportNoticeCode {
    ALL_LAYERS_FLATTENED,
    VECTOR_LAYERS_RASTERIZED,
    MASKS_PRESERVED,
    MASKS_FLATTENED_IN_IMAGE,
    MASKS_BAKED_INTO_LAYERS,
    MASKS_RASTERIZED_IN_SVG,
    GROUP_MASKS_DROPPED_IN_SVG,
    DISABLED_MASKS_DROPPED,
    CLIPPING_MASKS_BAKED,
    GROUPS_PRESERVED,
    GROUPS_FLATTENED,
    PASS_THROUGH_OPACITY_ORA,
    GROUPS_EXCEED_SVG_DEPTH,
    HIDDEN_NODES_OMITTED,
    HIDDEN_NODES_INCLUDED,
    BLEND_MODES_PRESERVED,
    BLEND_MODES_FLATTENED,
    BLEND_MODES_WITHOUT_PAPER,
    BLEND_ADD_UNSUPPORTED_IN_SVG,
}

/** Constat unitaire sur la structure du document pour le format visé. */
data class ExportPreflightItem(
    val code: ExportNoticeCode,
    val category: ExportPreflightCategory,
    val impact: ExportImpactKind,
    val count: Int = 0,
    val nodeNames: List<String> = emptyList(),
    val maxDepth: Int = 0,
)

/** Compteurs structurels de l'arbre des calques analysé. */
data class ExportStructureSummary(
    val totalLayerCount: Int,
    val visibleLayerCount: Int,
    val hiddenLayerCount: Int,
    val groupCount: Int,
    val nestedGroupCount: Int,
    val hiddenGroupCount: Int,
    val maxGroupDepth: Int,
    val activeMaskCount: Int,
    val disabledMaskCount: Int,
    val clippingMaskCount: Int,
    val nonNormalBlendCount: Int,
    val vectorLayerCount: Int,
)

/** Bilan complet du précontrôle d'export pour un format donné. */
data class ExportPreflightReport(
    val format: ExportPreflightFormat,
    val dimensions: ExportDimensions,
    val paper: ExportPaperReport,
    val structure: ExportStructureSummary,
    val items: List<ExportPreflightItem>,
) {
    val limitedItems: List<ExportPreflightItem>
        get() = items.filter { it.impact == ExportImpactKind.LIMITED }

    val flattenedItems: List<ExportPreflightItem>
        get() = items.filter { it.impact == ExportImpactKind.FLATTENED }

    val preservedItems: List<ExportPreflightItem>
        get() = items.filter { it.impact == ExportImpactKind.PRESERVED }

    val hasLossOrFlattening: Boolean
        get() = items.any { it.impact == ExportImpactKind.LIMITED || it.impact == ExportImpactKind.FLATTENED }
}

/**
 * Calcul pur du précontrôle d'export aligné sur les codecs du moteur (`OraCodec`, `PsdWriter`, `PngCodec`,
 * `JpegWriter`, `SvgCodec`) et sur [PdfNotebookExporter] / [ExportPaper].
 */
object ExportPreflight {
    /** Profondeur maximale de groupes écrite par `SvgCodec` (`kMaxSvgNestingDepth`). */
    const val MAX_SVG_NESTING_DEPTH: Int = 16

    /** Grand côté cible en pixels lors d'un export PDF sur page A4 sans format physique dédié. */
    const val PDF_TARGET_RENDER_LONG_PX: Int = 1684

    private const val OPAQUE_THRESHOLD: Float = 0.999f

    fun evaluate(format: ExportFormat, input: ExportPreflightInput): ExportPreflightReport =
        evaluate(ExportPreflightFormat.fromAtelierFormat(format), input)

    fun evaluateAll(input: ExportPreflightInput): Map<ExportPreflightFormat, ExportPreflightReport> =
        ExportPreflightFormat.entries.associateWith { evaluate(it, input) }

    fun evaluate(format: ExportPreflightFormat, input: ExportPreflightInput): ExportPreflightReport {
        val tree = analyzeTree(input.nodes, input.extraHiddenLayerIds)
        val dimensions = computeDimensions(format, input)
        val paper = computePaper(format, input)
        val rawItems = when (format) {
            ExportPreflightFormat.PNG,
            ExportPreflightFormat.JPG,
            ExportPreflightFormat.PDF,
            -> buildFlatRasterItems(format, input, tree)

            ExportPreflightFormat.PSD -> buildPsdItems(tree)
            ExportPreflightFormat.ORA -> buildOraItems(tree)
            ExportPreflightFormat.SVG -> buildSvgItems(input, tree)
        }
        val sortedItems = rawItems.sortedBy { it.impact.ordinal }
        return ExportPreflightReport(
            format = format,
            dimensions = dimensions,
            paper = paper,
            structure = tree.summary,
            items = sortedItems,
        )
    }

    private fun computeDimensions(format: ExportPreflightFormat, input: ExportPreflightInput): ExportDimensions {
        val cw = input.canvasWidthPx.coerceAtLeast(0)
        val ch = input.canvasHeightPx.coerceAtLeast(0)
        val targetW = input.outputWidthPx.coerceAtLeast(0)
        val targetH = input.outputHeightPx.coerceAtLeast(0)
        val pages = input.pageCount.coerceAtLeast(1)
        val matchedPhysical = if (cw > 0 && ch > 0) {
            input.physicalPaper?.takeIf { it.pixels() == (cw to ch) }
        } else {
            null
        }

        if (format != ExportPreflightFormat.PDF) {
            return ExportDimensions(
                canvasWidthPx = cw,
                canvasHeightPx = ch,
                widthPx = targetW,
                heightPx = targetH,
                physicalPaper = matchedPhysical?.takeIf { targetW == cw && targetH == ch },
                pageCount = 1,
            )
        }

        if (cw == 0 || ch == 0) {
            return ExportDimensions(
                canvasWidthPx = cw,
                canvasHeightPx = ch,
                widthPx = 0,
                heightPx = 0,
                pageWidthPt = PdfNotebookExporter.A4_SHORT_PT,
                pageHeightPt = PdfNotebookExporter.A4_LONG_PT,
                hasPageMargins = true,
                pageCount = pages,
            )
        }

        val landscape = cw > ch
        val points = matchedPhysical?.points()
        val pageWidthPt = points?.first ?: if (landscape) {
            PdfNotebookExporter.A4_LONG_PT
        } else {
            PdfNotebookExporter.A4_SHORT_PT
        }
        val pageHeightPt = points?.second ?: if (landscape) {
            PdfNotebookExporter.A4_SHORT_PT
        } else {
            PdfNotebookExporter.A4_LONG_PT
        }
        val longestSide = max(cw, ch).toFloat()
        val renderScale = if (matchedPhysical != null) {
            1f
        } else {
            min(1f, PDF_TARGET_RENDER_LONG_PX.toFloat() / longestSide)
        }
        val renderedW = (cw * renderScale).roundToInt().coerceAtLeast(1)
        val renderedH = (ch * renderScale).roundToInt().coerceAtLeast(1)

        return ExportDimensions(
            canvasWidthPx = cw,
            canvasHeightPx = ch,
            widthPx = renderedW,
            heightPx = renderedH,
            pageWidthPt = pageWidthPt,
            pageHeightPt = pageHeightPt,
            physicalPaper = matchedPhysical,
            hasPageMargins = matchedPhysical == null,
            pageCount = pages,
        )
    }

    private fun computePaper(format: ExportPreflightFormat, input: ExportPreflightInput): ExportPaperReport {
        val grain = ExportPaper.grain(input.paperGrain)
        val color = input.paperColorArgb
        val hasGrain = grain > 0f
        return when (format) {
            ExportPreflightFormat.PNG -> if (input.withPaper) {
                ExportPaperReport(
                    mode = ExportTransparencyMode.OPAQUE_PAPER,
                    preservesAlpha = false,
                    includesPaperColor = true,
                    includesPaperGrain = hasGrain,
                    paperColorArgb = color,
                    effectiveGrain = grain,
                    canTogglePaper = true,
                )
            } else {
                ExportPaperReport(
                    mode = ExportTransparencyMode.TRANSPARENT_CANVAS,
                    preservesAlpha = true,
                    includesPaperColor = false,
                    includesPaperGrain = false,
                    paperColorArgb = color,
                    effectiveGrain = 0f,
                    canTogglePaper = true,
                )
            }

            ExportPreflightFormat.JPG,
            ExportPreflightFormat.PDF,
            -> ExportPaperReport(
                mode = ExportTransparencyMode.OPAQUE_PAPER,
                preservesAlpha = false,
                includesPaperColor = true,
                includesPaperGrain = hasGrain,
                paperColorArgb = color,
                effectiveGrain = grain,
                canTogglePaper = false,
            )

            ExportPreflightFormat.PSD -> ExportPaperReport(
                mode = ExportTransparencyMode.LAYER_ALPHA_PAPER_PREVIEW_ONLY,
                preservesAlpha = true,
                includesPaperColor = false,
                includesPaperGrain = false,
                paperColorArgb = color,
                effectiveGrain = 0f,
                canTogglePaper = false,
            )

            ExportPreflightFormat.ORA -> ExportPaperReport(
                mode = ExportTransparencyMode.LAYER_ALPHA_ESQUISSE_METADATA,
                preservesAlpha = true,
                includesPaperColor = true,
                includesPaperGrain = hasGrain,
                paperColorArgb = color,
                effectiveGrain = grain,
                canTogglePaper = false,
            )

            ExportPreflightFormat.SVG -> if (input.withPaper) {
                ExportPaperReport(
                    mode = ExportTransparencyMode.PAPER_FILL_NO_GRAIN,
                    preservesAlpha = false,
                    includesPaperColor = true,
                    includesPaperGrain = false,
                    paperColorArgb = color,
                    effectiveGrain = 0f,
                    canTogglePaper = true,
                )
            } else {
                ExportPaperReport(
                    mode = ExportTransparencyMode.TRANSPARENT_CANVAS,
                    preservesAlpha = true,
                    includesPaperColor = false,
                    includesPaperGrain = false,
                    paperColorArgb = color,
                    effectiveGrain = 0f,
                    canTogglePaper = true,
                )
            }
        }
    }

    private fun buildFlatRasterItems(
        format: ExportPreflightFormat,
        input: ExportPreflightInput,
        tree: AnalyzedTree,
    ): List<ExportPreflightItem> = buildList {
        val visibleLayers = tree.layers.filter { tree.isEffectiveVisible(it) }
        val visibleGroups = tree.groups.filter { tree.isEffectiveVisible(it) }
        val visibleNodes = tree.nodes.filter { tree.isEffectiveVisible(it) }

        if (visibleLayers.size > 1) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.ALL_LAYERS_FLATTENED,
                    category = ExportPreflightCategory.LAYERS,
                    impact = ExportImpactKind.FLATTENED,
                    count = visibleLayers.size,
                    nodeNames = topDownNames(visibleLayers),
                ),
            )
        }

        val visibleVectors = visibleLayers.filter { it.isVector }
        if (visibleVectors.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.VECTOR_LAYERS_RASTERIZED,
                    category = ExportPreflightCategory.LAYERS,
                    impact = ExportImpactKind.FLATTENED,
                    count = visibleVectors.size,
                    nodeNames = topDownNames(visibleVectors),
                ),
            )
        }

        if (visibleGroups.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.GROUPS_FLATTENED,
                    category = ExportPreflightCategory.GROUPS,
                    impact = ExportImpactKind.FLATTENED,
                    count = visibleGroups.size,
                    nodeNames = topDownNames(visibleGroups),
                    maxDepth = visibleGroups.maxOf { tree.groupDepth(it) },
                ),
            )
        }

        val activeMasks = visibleNodes.filter { it.hasMask && it.maskEnabled }
        if (activeMasks.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.MASKS_FLATTENED_IN_IMAGE,
                    category = ExportPreflightCategory.MASKS,
                    impact = ExportImpactKind.FLATTENED,
                    count = activeMasks.size,
                    nodeNames = topDownNames(activeMasks),
                ),
            )
        }

        val clippedLayers = visibleLayers.filter { it.clip }
        if (clippedLayers.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.CLIPPING_MASKS_BAKED,
                    category = ExportPreflightCategory.MASKS,
                    impact = ExportImpactKind.FLATTENED,
                    count = clippedLayers.size,
                    nodeNames = topDownNames(clippedLayers),
                ),
            )
        }

        val disabledMasks = tree.nodes.filter { it.hasMask && !it.maskEnabled }
        if (disabledMasks.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.DISABLED_MASKS_DROPPED,
                    category = ExportPreflightCategory.MASKS,
                    impact = ExportImpactKind.LIMITED,
                    count = disabledMasks.size,
                    nodeNames = topDownNames(disabledMasks),
                ),
            )
        }

        addHiddenOmittedIfAny(tree.hiddenLayers, tree.hiddenGroups)

        val visibleBlends = visibleNodes.filter(::isNonDefaultBlend)
        if (visibleBlends.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.BLEND_MODES_FLATTENED,
                    category = ExportPreflightCategory.BLEND_MODES,
                    impact = ExportImpactKind.FLATTENED,
                    count = visibleBlends.size,
                    nodeNames = topDownNames(visibleBlends),
                ),
            )
            if (format == ExportPreflightFormat.PNG && !input.withPaper) {
                add(
                    ExportPreflightItem(
                        code = ExportNoticeCode.BLEND_MODES_WITHOUT_PAPER,
                        category = ExportPreflightCategory.BLEND_MODES,
                        impact = ExportImpactKind.LIMITED,
                        count = visibleBlends.size,
                        nodeNames = topDownNames(visibleBlends),
                    ),
                )
            }
        }
    }

    private fun buildPsdItems(tree: AnalyzedTree): List<ExportPreflightItem> = buildList {
        val vectors = tree.layers.filter { it.isVector }
        if (vectors.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.VECTOR_LAYERS_RASTERIZED,
                    category = ExportPreflightCategory.LAYERS,
                    impact = ExportImpactKind.FLATTENED,
                    count = vectors.size,
                    nodeNames = topDownNames(vectors),
                ),
            )
        }

        if (tree.groups.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.GROUPS_PRESERVED,
                    category = ExportPreflightCategory.GROUPS,
                    impact = ExportImpactKind.PRESERVED,
                    count = tree.groups.size,
                    nodeNames = topDownNames(tree.groups),
                    maxDepth = tree.summary.maxGroupDepth,
                ),
            )
        }

        val allMasks = tree.nodes.filter { it.hasMask || (!it.isGroup && it.clip) }
        if (allMasks.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.MASKS_PRESERVED,
                    category = ExportPreflightCategory.MASKS,
                    impact = ExportImpactKind.PRESERVED,
                    count = allMasks.size,
                    nodeNames = topDownNames(allMasks),
                ),
            )
        }

        addHiddenIncludedIfAny(tree.hiddenLayers, tree.hiddenGroups)

        val blends = tree.nodes.filter(::isNonDefaultBlend)
        if (blends.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.BLEND_MODES_PRESERVED,
                    category = ExportPreflightCategory.BLEND_MODES,
                    impact = ExportImpactKind.PRESERVED,
                    count = blends.size,
                    nodeNames = topDownNames(blends),
                ),
            )
        }
    }

    private fun buildOraItems(tree: AnalyzedTree): List<ExportPreflightItem> = buildList {
        val vectors = tree.layers.filter { it.isVector }
        if (vectors.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.VECTOR_LAYERS_RASTERIZED,
                    category = ExportPreflightCategory.LAYERS,
                    impact = ExportImpactKind.FLATTENED,
                    count = vectors.size,
                    nodeNames = topDownNames(vectors),
                ),
            )
        }

        val passThroughPartial = tree.groups.filter {
            it.blendMode == EsquisseConstants.BLEND_PASS_THROUGH && it.opacity < OPAQUE_THRESHOLD
        }
        if (passThroughPartial.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.PASS_THROUGH_OPACITY_ORA,
                    category = ExportPreflightCategory.GROUPS,
                    impact = ExportImpactKind.LIMITED,
                    count = passThroughPartial.size,
                    nodeNames = topDownNames(passThroughPartial),
                ),
            )
        }

        if (tree.groups.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.GROUPS_PRESERVED,
                    category = ExportPreflightCategory.GROUPS,
                    impact = ExportImpactKind.PRESERVED,
                    count = tree.groups.size,
                    nodeNames = topDownNames(tree.groups),
                    maxDepth = tree.summary.maxGroupDepth,
                ),
            )
        }

        val activeMasks = tree.nodes.filter { it.hasMask && it.maskEnabled }
        if (activeMasks.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.MASKS_BAKED_INTO_LAYERS,
                    category = ExportPreflightCategory.MASKS,
                    impact = ExportImpactKind.FLATTENED,
                    count = activeMasks.size,
                    nodeNames = topDownNames(activeMasks),
                ),
            )
        }

        val clippedLayers = tree.layers.filter { it.clip }
        if (clippedLayers.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.CLIPPING_MASKS_BAKED,
                    category = ExportPreflightCategory.MASKS,
                    impact = ExportImpactKind.FLATTENED,
                    count = clippedLayers.size,
                    nodeNames = topDownNames(clippedLayers),
                ),
            )
        }

        val disabledMasks = tree.nodes.filter { it.hasMask && !it.maskEnabled }
        if (disabledMasks.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.DISABLED_MASKS_DROPPED,
                    category = ExportPreflightCategory.MASKS,
                    impact = ExportImpactKind.LIMITED,
                    count = disabledMasks.size,
                    nodeNames = topDownNames(disabledMasks),
                ),
            )
        }

        addHiddenIncludedIfAny(tree.hiddenLayers, tree.hiddenGroups)

        val blends = tree.nodes.filter(::isNonDefaultBlend)
        if (blends.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.BLEND_MODES_PRESERVED,
                    category = ExportPreflightCategory.BLEND_MODES,
                    impact = ExportImpactKind.PRESERVED,
                    count = blends.size,
                    nodeNames = topDownNames(blends),
                ),
            )
        }
    }

    private fun buildSvgItems(input: ExportPreflightInput, tree: AnalyzedTree): List<ExportPreflightItem> = buildList {
        val svgVisibleNodes = tree.nodes.filter { tree.isExportedInSvg(it) }
        val svgVisibleWithinDepth = svgVisibleNodes.filter { tree.ancestorCount(it) <= MAX_SVG_NESTING_DEPTH }
        val svgVisibleLayers = svgVisibleWithinDepth.filter { !it.isGroup }
        val svgVisibleGroups = svgVisibleWithinDepth.filter { it.isGroup }

        val tooDeepNodes = svgVisibleNodes.filter { tree.ancestorCount(it) > MAX_SVG_NESTING_DEPTH }
        if (tooDeepNodes.isNotEmpty()) {
            val maxDepth = svgVisibleNodes.filter { it.isGroup }.maxOfOrNull { tree.groupDepth(it) }
                ?: tree.summary.maxGroupDepth
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.GROUPS_EXCEED_SVG_DEPTH,
                    category = ExportPreflightCategory.GROUPS,
                    impact = ExportImpactKind.LIMITED,
                    count = tooDeepNodes.size,
                    nodeNames = topDownNames(tooDeepNodes),
                    maxDepth = maxDepth,
                ),
            )
        }

        if (svgVisibleGroups.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.GROUPS_PRESERVED,
                    category = ExportPreflightCategory.GROUPS,
                    impact = ExportImpactKind.PRESERVED,
                    count = svgVisibleGroups.size,
                    nodeNames = topDownNames(svgVisibleGroups),
                    maxDepth = svgVisibleGroups.maxOf { tree.groupDepth(it) },
                ),
            )
        }

        val groupActiveMasks = svgVisibleGroups.filter { it.hasMask && it.maskEnabled }
        if (groupActiveMasks.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.GROUP_MASKS_DROPPED_IN_SVG,
                    category = ExportPreflightCategory.MASKS,
                    impact = ExportImpactKind.LIMITED,
                    count = groupActiveMasks.size,
                    nodeNames = topDownNames(groupActiveMasks),
                ),
            )
        }

        val layerActiveMasks = svgVisibleLayers.filter { it.hasMask && it.maskEnabled }
        if (layerActiveMasks.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.MASKS_RASTERIZED_IN_SVG,
                    category = ExportPreflightCategory.MASKS,
                    impact = ExportImpactKind.FLATTENED,
                    count = layerActiveMasks.size,
                    nodeNames = topDownNames(layerActiveMasks),
                ),
            )
        }

        val clippedLayers = svgVisibleLayers.filter { it.clip }
        if (clippedLayers.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.CLIPPING_MASKS_BAKED,
                    category = ExportPreflightCategory.MASKS,
                    impact = ExportImpactKind.LIMITED,
                    count = clippedLayers.size,
                    nodeNames = topDownNames(clippedLayers),
                ),
            )
        }

        val disabledMasks = tree.nodes.filter { it.hasMask && !it.maskEnabled }
        if (disabledMasks.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.DISABLED_MASKS_DROPPED,
                    category = ExportPreflightCategory.MASKS,
                    impact = ExportImpactKind.LIMITED,
                    count = disabledMasks.size,
                    nodeNames = topDownNames(disabledMasks),
                ),
            )
        }

        val omittedLayers = tree.layers.filterNot { tree.isExportedInSvg(it) }
        val omittedGroups = tree.groups.filterNot { tree.isExportedInSvg(it) }
        addHiddenOmittedIfAny(omittedLayers, omittedGroups)

        val addBlends = svgVisibleWithinDepth.filter { it.blendMode == EsquisseConstants.BLEND_ADD }
        if (addBlends.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.BLEND_ADD_UNSUPPORTED_IN_SVG,
                    category = ExportPreflightCategory.BLEND_MODES,
                    impact = ExportImpactKind.LIMITED,
                    count = addBlends.size,
                    nodeNames = topDownNames(addBlends),
                ),
            )
        }

        val preservedBlends = svgVisibleWithinDepth.filter {
            isNonDefaultBlend(it) && it.blendMode != EsquisseConstants.BLEND_ADD
        }
        if (preservedBlends.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.BLEND_MODES_PRESERVED,
                    category = ExportPreflightCategory.BLEND_MODES,
                    impact = ExportImpactKind.PRESERVED,
                    count = preservedBlends.size,
                    nodeNames = topDownNames(preservedBlends),
                ),
            )
        }

        val allSvgBlends = svgVisibleWithinDepth.filter(::isNonDefaultBlend)
        if (!input.withPaper && allSvgBlends.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.BLEND_MODES_WITHOUT_PAPER,
                    category = ExportPreflightCategory.BLEND_MODES,
                    impact = ExportImpactKind.LIMITED,
                    count = allSvgBlends.size,
                    nodeNames = topDownNames(allSvgBlends),
                ),
            )
        }
    }

    private fun MutableList<ExportPreflightItem>.addHiddenOmittedIfAny(
        hiddenLayers: List<EngineNode>,
        hiddenGroups: List<EngineNode>,
    ) {
        val target = hiddenLayers.ifEmpty { hiddenGroups }
        if (target.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.HIDDEN_NODES_OMITTED,
                    category = ExportPreflightCategory.HIDDEN_LAYERS,
                    impact = ExportImpactKind.FLATTENED,
                    count = target.size,
                    nodeNames = topDownNames(target),
                ),
            )
        }
    }

    private fun MutableList<ExportPreflightItem>.addHiddenIncludedIfAny(
        hiddenLayers: List<EngineNode>,
        hiddenGroups: List<EngineNode>,
    ) {
        val target = hiddenLayers.ifEmpty { hiddenGroups }
        if (target.isNotEmpty()) {
            add(
                ExportPreflightItem(
                    code = ExportNoticeCode.HIDDEN_NODES_INCLUDED,
                    category = ExportPreflightCategory.HIDDEN_LAYERS,
                    impact = ExportImpactKind.PRESERVED,
                    count = target.size,
                    nodeNames = topDownNames(target),
                ),
            )
        }
    }

    private fun isNonDefaultBlend(node: EngineNode): Boolean =
        node.blendMode != EsquisseConstants.BLEND_NORMAL &&
            !(node.isGroup && node.blendMode == EsquisseConstants.BLEND_PASS_THROUGH)

    private fun topDownNames(nodes: List<EngineNode>): List<String> =
        nodes.asReversed().mapNotNull { it.name.trim().takeIf(String::isNotEmpty) }

    private class AnalyzedTree(
        val nodes: List<EngineNode>,
        private val ancestorsById: Map<Int, List<EngineNode>>,
        private val extraHiddenIds: Set<Int>,
    ) {
        val layers: List<EngineNode> = nodes.filter { !it.isGroup }
        val groups: List<EngineNode> = nodes.filter { it.isGroup }

        fun ancestorCount(node: EngineNode): Int = ancestorsById[node.id]?.size ?: 0

        fun groupDepth(group: EngineNode): Int = if (group.isGroup) 1 + ancestorCount(group) else ancestorCount(group)

        fun isEffectiveVisible(node: EngineNode): Boolean =
            node.visible && node.id !in extraHiddenIds &&
                ancestorsById[node.id].orEmpty().all { it.visible && it.id !in extraHiddenIds }

        fun isExportedInSvg(node: EngineNode): Boolean =
            isEffectiveVisible(node) && node.opacity > 0f &&
                ancestorsById[node.id].orEmpty().all { it.opacity > 0f }

        val hiddenLayers: List<EngineNode> = layers.filterNot(::isEffectiveVisible)
        val hiddenGroups: List<EngineNode> = groups.filterNot(::isEffectiveVisible)

        val summary: ExportStructureSummary = ExportStructureSummary(
            totalLayerCount = layers.size,
            visibleLayerCount = layers.count(::isEffectiveVisible),
            hiddenLayerCount = hiddenLayers.size,
            groupCount = groups.size,
            nestedGroupCount = groups.count { ancestorCount(it) > 0 },
            hiddenGroupCount = hiddenGroups.size,
            maxGroupDepth = groups.maxOfOrNull(::groupDepth) ?: 0,
            activeMaskCount = nodes.count { it.hasMask && it.maskEnabled },
            disabledMaskCount = nodes.count { it.hasMask && !it.maskEnabled },
            clippingMaskCount = layers.count { it.clip },
            nonNormalBlendCount = nodes.count(::isNonDefaultBlend),
            vectorLayerCount = layers.count { it.isVector },
        )
    }

    private fun analyzeTree(nodes: List<EngineNode>, extraHiddenIds: Set<Int>): AnalyzedTree {
        val byId = nodes.associateBy { it.id }
        val ancestorsById = HashMap<Int, List<EngineNode>>(nodes.size)
        for (node in nodes) {
            val chain = ArrayList<EngineNode>()
            val visited = HashSet<Int>()
            visited.add(node.id)
            var current = byId[node.parentId]?.takeIf { it.isGroup }
            while (current != null && visited.add(current.id)) {
                chain.add(current)
                current = byId[current.parentId]?.takeIf { it.isGroup }
            }
            ancestorsById[node.id] = chain
        }
        return AnalyzedTree(nodes, ancestorsById, extraHiddenIds)
    }
}
