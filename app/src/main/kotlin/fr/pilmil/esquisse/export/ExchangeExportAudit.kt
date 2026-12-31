package fr.pilmil.esquisse.export

import fr.pilmil.esquisse.atelier.ExportFormat
import fr.pilmil.esquisse.engine.EngineNode
import fr.pilmil.esquisse.engine.EsquisseConstants

/** Nature de l'altération signalée avant écriture d'un fichier PSD ou OpenRaster. */
enum class ExchangeIssueKind {
    /** Élément converti en pixels figés ou cuit dans le rendu du calque. */
    FLATTENED,

    /** Élément ou propriété non représenté(e) dans le format cible. */
    LOST,

    /** Élément conservé mais traduit avec une sémantique approchée. */
    ADAPTED,
}

/** Code stable de chaque point d'attention pré-export PSD/ORA. */
enum class ExchangeIssueCode {
    VECTOR_RASTERIZED,
    ADJUSTMENT_LOST,
    TEXT_RASTERIZED,
    LINKED_FLATTENED,
    ORA_LAYER_MASKS_BAKED,
    ORA_GROUP_MASKS_APPLIED,
    PSD_PROJECTED_MASKS_BAKED,
    CLIPPING_BAKED,
    DISABLED_MASKS_LOST,
    ORA_PASSTHROUGH_OPACITY,
    ORA_BLEND_ADD_VARIABLE,
    PSD_BLEND_ADD_MAPPED,
    BLEND_FALLBACK_NORMAL,
}

/** Avertissement unitaire listant le nombre et les noms des calques/groupes concernés. */
data class ExchangeExportIssue(
    val code: ExchangeIssueCode,
    val kind: ExchangeIssueKind,
    val count: Int,
    val names: List<String> = emptyList(),
)

/** Bilan pré-export pour un fichier d'échange PSD ou ORA. */
data class ExchangeExportAuditReport(
    val format: ExportFormat,
    val issues: List<ExchangeExportIssue>,
) {
    val hasWarnings: Boolean get() = issues.isNotEmpty()
    val hasLoss: Boolean get() = issues.any { it.kind == ExchangeIssueKind.LOST }
    val hasFlattening: Boolean get() = issues.any { it.kind == ExchangeIssueKind.FLATTENED }
}

/**
 * Audit pur pré-export PSD/ORA aligné sur les codecs réels du moteur (`EngineV2.cpp`, `PsdWriter.cpp`,
 * `OraCodec.cpp`, `Premul.hpp`).
 */
object ExchangeExportAudit {
    private const val FULL_OPACITY_THRESHOLD = 0.999f

    private val SUPPORTED_BLEND_MODES: Set<Int> = setOf(
        EsquisseConstants.BLEND_NORMAL,
        EsquisseConstants.BLEND_MULTIPLY,
        EsquisseConstants.BLEND_SCREEN,
        EsquisseConstants.BLEND_OVERLAY,
        EsquisseConstants.BLEND_DARKEN,
        EsquisseConstants.BLEND_LIGHTEN,
        EsquisseConstants.BLEND_COLOR_DODGE,
        EsquisseConstants.BLEND_ADD,
        EsquisseConstants.BLEND_SOFT_LIGHT,
        EsquisseConstants.BLEND_HUE,
        EsquisseConstants.BLEND_COLOR,
        EsquisseConstants.BLEND_COLOR_BURN,
        EsquisseConstants.BLEND_HARD_LIGHT,
        EsquisseConstants.BLEND_DIFFERENCE,
        EsquisseConstants.BLEND_EXCLUSION,
        EsquisseConstants.BLEND_SATURATION,
        EsquisseConstants.BLEND_LUMINOSITY,
        EsquisseConstants.BLEND_PASS_THROUGH,
    )

    fun evaluate(
        format: ExportFormat,
        nodes: List<EngineNode>,
        adjustLayerIds: Set<Int> = emptySet(),
        textLayerIds: Set<Int> = emptySet(),
        linkedLayerIds: Set<Int> = emptySet(),
    ): ExchangeExportAuditReport {
        if (format != ExportFormat.PSD && format != ExportFormat.ORA) {
            return ExchangeExportAuditReport(format, emptyList())
        }
        val issues = if (format == ExportFormat.PSD) {
            auditPsd(nodes, adjustLayerIds, textLayerIds, linkedLayerIds)
        } else {
            auditOra(nodes, adjustLayerIds, textLayerIds, linkedLayerIds)
        }
        return ExchangeExportAuditReport(format, issues)
    }

    private fun auditCommonSpecialLayers(
        nodes: List<EngineNode>,
        adjustLayerIds: Set<Int>,
        textLayerIds: Set<Int>,
        linkedLayerIds: Set<Int>,
    ): List<ExchangeExportIssue> = buildList {
        val vectors = nodes.filter { !it.isGroup && it.isVector }
        if (vectors.isNotEmpty()) {
            add(issue(ExchangeIssueCode.VECTOR_RASTERIZED, ExchangeIssueKind.FLATTENED, vectors))
        }
        val adjustments = nodes.filter { !it.isGroup && it.id in adjustLayerIds }
        if (adjustments.isNotEmpty()) {
            add(issue(ExchangeIssueCode.ADJUSTMENT_LOST, ExchangeIssueKind.LOST, adjustments))
        }
        val texts = nodes.filter { !it.isGroup && it.id in textLayerIds }
        if (texts.isNotEmpty()) {
            add(issue(ExchangeIssueCode.TEXT_RASTERIZED, ExchangeIssueKind.FLATTENED, texts))
        }
        val linked = nodes.filter { !it.isGroup && it.id in linkedLayerIds }
        if (linked.isNotEmpty()) {
            add(issue(ExchangeIssueCode.LINKED_FLATTENED, ExchangeIssueKind.FLATTENED, linked))
        }
    }

    private fun auditPsd(
        nodes: List<EngineNode>,
        adjustLayerIds: Set<Int>,
        textLayerIds: Set<Int>,
        linkedLayerIds: Set<Int>,
    ): List<ExchangeExportIssue> = buildList {
        addAll(auditCommonSpecialLayers(nodes, adjustLayerIds, textLayerIds, linkedLayerIds))
        val projectedMasks = nodes.filter { !it.isGroup && it.id in linkedLayerIds && it.hasMask && it.maskEnabled }
        if (projectedMasks.isNotEmpty()) {
            add(issue(ExchangeIssueCode.PSD_PROJECTED_MASKS_BAKED, ExchangeIssueKind.FLATTENED, projectedMasks))
        }
        val addModes = nodes.filter { it.blendMode == EsquisseConstants.BLEND_ADD }
        if (addModes.isNotEmpty()) {
            add(issue(ExchangeIssueCode.PSD_BLEND_ADD_MAPPED, ExchangeIssueKind.ADAPTED, addModes))
        }
        val fallbackModes = nodes.filter { it.blendMode !in SUPPORTED_BLEND_MODES }
        if (fallbackModes.isNotEmpty()) {
            add(issue(ExchangeIssueCode.BLEND_FALLBACK_NORMAL, ExchangeIssueKind.ADAPTED, fallbackModes))
        }
    }

    private fun auditOra(
        nodes: List<EngineNode>,
        adjustLayerIds: Set<Int>,
        textLayerIds: Set<Int>,
        linkedLayerIds: Set<Int>,
    ): List<ExchangeExportIssue> = buildList {
        addAll(auditCommonSpecialLayers(nodes, adjustLayerIds, textLayerIds, linkedLayerIds))
        val activeLayerMasks = nodes.filter { !it.isGroup && it.hasMask && it.maskEnabled }
        if (activeLayerMasks.isNotEmpty()) {
            add(issue(ExchangeIssueCode.ORA_LAYER_MASKS_BAKED, ExchangeIssueKind.FLATTENED, activeLayerMasks))
        }
        val activeGroupMasks = nodes.filter { it.isGroup && it.hasMask && it.maskEnabled }
        if (activeGroupMasks.isNotEmpty()) {
            add(issue(ExchangeIssueCode.ORA_GROUP_MASKS_APPLIED, ExchangeIssueKind.FLATTENED, activeGroupMasks))
        }
        val clippedLayers = nodes.filter { !it.isGroup && it.clip }
        if (clippedLayers.isNotEmpty()) {
            add(issue(ExchangeIssueCode.CLIPPING_BAKED, ExchangeIssueKind.FLATTENED, clippedLayers))
        }
        val disabledMasks = nodes.filter { it.hasMask && !it.maskEnabled }
        if (disabledMasks.isNotEmpty()) {
            add(issue(ExchangeIssueCode.DISABLED_MASKS_LOST, ExchangeIssueKind.LOST, disabledMasks))
        }
        val passThroughPartial = nodes.filter {
            it.isGroup && it.blendMode == EsquisseConstants.BLEND_PASS_THROUGH && it.opacity < FULL_OPACITY_THRESHOLD
        }
        if (passThroughPartial.isNotEmpty()) {
            add(issue(ExchangeIssueCode.ORA_PASSTHROUGH_OPACITY, ExchangeIssueKind.ADAPTED, passThroughPartial))
        }
        val addModes = nodes.filter { it.blendMode == EsquisseConstants.BLEND_ADD }
        if (addModes.isNotEmpty()) {
            add(issue(ExchangeIssueCode.ORA_BLEND_ADD_VARIABLE, ExchangeIssueKind.ADAPTED, addModes))
        }
        val fallbackModes = nodes.filter { it.blendMode !in SUPPORTED_BLEND_MODES }
        if (fallbackModes.isNotEmpty()) {
            add(issue(ExchangeIssueCode.BLEND_FALLBACK_NORMAL, ExchangeIssueKind.ADAPTED, fallbackModes))
        }
    }

    private fun issue(
        code: ExchangeIssueCode,
        kind: ExchangeIssueKind,
        nodes: List<EngineNode>,
    ): ExchangeExportIssue = ExchangeExportIssue(
        code = code,
        kind = kind,
        count = nodes.size,
        names = nodes.asReversed().mapNotNull { it.name.trim().takeIf(String::isNotEmpty) },
    )
}
