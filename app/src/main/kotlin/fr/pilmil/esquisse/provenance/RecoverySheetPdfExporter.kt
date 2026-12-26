package fr.pilmil.esquisse.provenance

import android.content.Context
import android.graphics.Canvas
import android.graphics.DashPathEffect
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.graphics.Typeface
import android.graphics.pdf.PdfDocument
import android.net.Uri
import android.text.Layout
import android.text.StaticLayout
import android.text.TextPaint
import fr.pilmil.esquisse.R
import java.io.File
import java.io.IOException
import java.io.OutputStream

/**
 * Libellés localisables de la fiche de reprise A4. Les valeurs par défaut en français préservent
 * la compatibilité des tests JVM sans [Context].
 */
data class RecoverySheetLabels(
    val subBrand: String = "Atelier hors ligne • Clé cryptographique P-256",
    val badgePrefix: String = "BIP-39",
    val documentTitle: String = "Fiche de reprise — Clé d'atelier",
    val publicIdentityHeader: String = "IDENTITÉ PUBLIQUE DE L'ARTISTE",
    val shortIdLabel: String = "Identifiant court",
    val fingerprintLabel: String = "Empreinte publique SHA-256",
    val createdUtcFormat: String = "Créée (UTC) : %s",
    val qrCaption: String = "QR public (sans mots secrets)",
    val wordsSectionTitle: String = "Phrase secrète de reprise (12 mots BIP-39 dans l'ordre)",
    val warningTitle: String = "AVERTISSEMENT HORS LIGNE — SECRET D'ATELIER",
    val warningBullet1: String = "• Conservez cette fiche imprimée en lieu sûr. Aucun serveur ni service Pilmil ne stocke cette phrase.",
    val warningBullet2: String = "• Ne photographiez pas ces 12 mots et ne les partagez jamais : ils permettent d'autoriser de nouveaux appareils.",
    val warningBullet3: String = "• Seuls le QR Code public, l'identifiant court (ESQ-…) et l'empreinte SHA-256 peuvent être diffusés.",
    val warningBullet4: String = "• En cas de perte d'une tablette, utilisez cette phrase pour révoquer l'appareil perdu (revoked_devices).",
    val notesTitle: String = "Notes d'atelier",
) {
    companion object {
        fun fromContext(context: Context): RecoverySheetLabels = RecoverySheetLabels(
            subBrand = context.getString(R.string.prov_pdf_sub_brand),
            badgePrefix = context.getString(R.string.prov_pdf_badge_prefix),
            documentTitle = context.getString(R.string.prov_pdf_document_title),
            publicIdentityHeader = context.getString(R.string.prov_pdf_identity_header),
            shortIdLabel = context.getString(R.string.prov_pdf_short_id_label),
            fingerprintLabel = context.getString(R.string.prov_pdf_fingerprint_label),
            createdUtcFormat = context.getString(R.string.prov_pdf_created_utc_fmt, "%s"),
            qrCaption = context.getString(R.string.prov_pdf_qr_caption),
            wordsSectionTitle = context.getString(R.string.prov_pdf_words_title),
            warningTitle = context.getString(R.string.prov_pdf_warning_title),
            warningBullet1 = context.getString(R.string.prov_pdf_warning_bullet_1),
            warningBullet2 = context.getString(R.string.prov_pdf_warning_bullet_2),
            warningBullet3 = context.getString(R.string.prov_pdf_warning_bullet_3),
            warningBullet4 = context.getString(R.string.prov_pdf_warning_bullet_4),
            notesTitle = context.getString(R.string.prov_pdf_notes_title),
        )
    }
}

/**
 * Contenu pur JVM d'une fiche de reprise A4 de Clé d'atelier.
 * Séparé du rendu Android [PdfDocument] pour garantir par test unitaire que le QR public
 * ne contient jamais les 12 mots secrets.
 */
data class RecoverySheetContent(
    val artistName: String,
    val masterFingerprintSha256: String,
    val masterShortId: String,
    val language: Bip39Language,
    val words: List<String>,
    val createdUtc: String = "",
    val labels: RecoverySheetLabels = RecoverySheetLabels(),
) {
    init {
        require(words.size == Bip39Mnemonic.WORD_COUNT_12) {
            "Exactement 12 mots BIP-39 attendus (${words.size})"
        }
        val fpBytes = EcDsaEncoding.hexDecodeOrNull(masterFingerprintSha256.trim())
        require(fpBytes != null && fpBytes.size == 32) {
            "Empreinte SHA-256 maître invalide"
        }
        require(masterShortId.isNotBlank()) { "Identifiant court requis" }
    }

    /**
     * Construit le contenu public du QR Code (`ESQKEY1|id=...|fp=...|name=...`).
     * N'inclut JAMAIS les 12 mots secrets ni aucune clé privée.
     */
    fun buildPublicQrContent(): String =
        QrKeyPayloadCodec.encode(masterFingerprintSha256, artistName)
            ?: error("Impossible d'encoder la charge utile QR publique")

    fun buildPublicQrMatrix(): QrMatrix =
        OfflineQrCode.encodeOrNull(buildPublicQrContent())
            ?: error("Impossible de générer la matrice QR hors ligne")

    fun formattedFingerprintGroups(): String =
        ShortKeyId.formatFingerprintGroups(masterFingerprintSha256)

    companion object {
        fun fromIdentity(
            identity: AtelierIdentity,
            words: List<String>,
            labels: RecoverySheetLabels = RecoverySheetLabels(),
        ): RecoverySheetContent = RecoverySheetContent(
            artistName = identity.artistName,
            masterFingerprintSha256 = identity.masterFingerprintSha256,
            masterShortId = identity.masterShortId,
            language = identity.wordlistLang,
            words = words.toList(),
            createdUtc = identity.createdUtc,
            labels = labels,
        )
    }
}

/**
 * Exporteur PDF A4 (595 × 842 pt) imprimable pour la fiche de reprise d'une Clé d'atelier.
 * 100 % hors ligne, palette Stationery (`#F7F4EE`, `#181A1F`, `#1E6B7B`, `#B85D38`, `#D8D1C4`).
 */
class RecoverySheetPdfExporter {

    fun exportToUri(
        context: Context,
        uri: Uri,
        content: RecoverySheetContent,
    ) {
        val out = context.contentResolver.openOutputStream(uri)
            ?: throw IOException("Flux de sortie PDF indisponible pour $uri")
        out.use { exportToStream(it, content) }
    }

    fun exportToFile(
        outFile: File,
        content: RecoverySheetContent,
    ) {
        outFile.parentFile?.mkdirs()
        outFile.outputStream().buffered().use { exportToStream(it, content) }
    }

    fun exportToStream(
        outputStream: OutputStream,
        content: RecoverySheetContent,
    ) {
        val qrMatrix = content.buildPublicQrMatrix()
        val document = PdfDocument()
        try {
            val pageInfo = PdfDocument.PageInfo.Builder(PAGE_WIDTH_PT, PAGE_HEIGHT_PT, 1).create()
            val page = document.startPage(pageInfo)
            drawPage(page.canvas, content, qrMatrix)
            document.finishPage(page)
            document.writeTo(outputStream)
        } finally {
            document.close()
        }
    }

    private fun drawPage(
        canvas: Canvas,
        content: RecoverySheetContent,
        qrMatrix: QrMatrix,
    ) {
        val bgPaint = Paint().apply {
            color = COLOR_PAPER
            style = Paint.Style.FILL
        }
        canvas.drawRect(0f, 0f, PAGE_WIDTH_PT.toFloat(), PAGE_HEIGHT_PT.toFloat(), bgPaint)

        var y = MARGIN_PT
        y = drawHeader(canvas, content, y)
        y += 14f
        y = drawPublicIdentityCard(canvas, content, qrMatrix, y)
        y += 16f
        y = drawWordsGrid(canvas, content, y)
        y += 14f
        y = drawWarningBox(canvas, content.labels, y)
        y += 14f
        drawNotesBox(canvas, content.labels, y)
    }

    private fun drawHeader(canvas: Canvas, content: RecoverySheetContent, top: Float): Float {
        val labels = content.labels
        val monoSize = 30f
        drawMonogram(canvas, MARGIN_PT, top, monoSize)

        val brandPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_INK
            textSize = 15f
            typeface = Typeface.create(Typeface.SERIF, Typeface.BOLD)
        }
        canvas.drawText("Esquisse", MARGIN_PT + monoSize + 10f, top + 14f, brandPaint)

        val subBrandPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_INK_MUTED
            textSize = 8.5f
            typeface = Typeface.SANS_SERIF
        }
        canvas.drawText(
            labels.subBrand,
            MARGIN_PT + monoSize + 10f,
            top + 27f,
            subBrandPaint,
        )

        val badgeText = "${labels.badgePrefix} • ${content.language.displayName}"
        val badgeTextPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_TEAL
            textSize = 9f
            typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
        }
        val badgeW = badgeTextPaint.measureText(badgeText) + 18f
        val badgeRect = RectF(
            PAGE_WIDTH_PT - MARGIN_PT - badgeW,
            top + 3f,
            PAGE_WIDTH_PT - MARGIN_PT,
            top + 23f,
        )
        val badgeBg = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_CARD_BG
            style = Paint.Style.FILL
        }
        val badgeStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_TEAL
            style = Paint.Style.STROKE
            strokeWidth = 1f
        }
        canvas.drawRoundRect(badgeRect, 10f, 10f, badgeBg)
        canvas.drawRoundRect(badgeRect, 10f, 10f, badgeStroke)
        canvas.drawText(badgeText, badgeRect.left + 9f, badgeRect.top + 13.5f, badgeTextPaint)

        val titlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_INK
            textSize = 19f
            typeface = Typeface.create(Typeface.SERIF, Typeface.BOLD)
        }
        val titleY = top + monoSize + 24f
        canvas.drawText(labels.documentTitle, MARGIN_PT, titleY, titlePaint)

        val linePaint = Paint().apply {
            color = COLOR_BORDER
            strokeWidth = 1f
        }
        val bottomY = titleY + 10f
        canvas.drawLine(MARGIN_PT, bottomY, PAGE_WIDTH_PT - MARGIN_PT, bottomY, linePaint)
        return bottomY
    }

    private fun drawMonogram(canvas: Canvas, x: Float, y: Float, size: Float) {
        val framePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_TEAL
            style = Paint.Style.FILL
        }
        val rect = RectF(x, y, x + size, y + size)
        canvas.drawRoundRect(rect, 7f, 7f, framePaint)

        val nibPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_PAPER
            style = Paint.Style.STROKE
            strokeWidth = 2.2f
            strokeCap = Paint.Cap.ROUND
            strokeJoin = Paint.Join.ROUND
        }
        val path = Path().apply {
            moveTo(x + size * 0.28f, y + size * 0.72f)
            lineTo(x + size * 0.50f, y + size * 0.25f)
            lineTo(x + size * 0.72f, y + size * 0.72f)
            moveTo(x + size * 0.35f, y + size * 0.58f)
            lineTo(x + size * 0.65f, y + size * 0.58f)
        }
        canvas.drawPath(path, nibPaint)

        val dotPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_TERRACOTTA
            style = Paint.Style.FILL
        }
        canvas.drawCircle(x + size * 0.74f, y + size * 0.27f, 2.5f, dotPaint)
    }

    private fun drawPublicIdentityCard(
        canvas: Canvas,
        content: RecoverySheetContent,
        qrMatrix: QrMatrix,
        top: Float,
    ): Float {
        val cardHeight = 148f
        val cardRect = RectF(MARGIN_PT, top, PAGE_WIDTH_PT - MARGIN_PT, top + cardHeight)
        val cardFill = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_CARD_BG
            style = Paint.Style.FILL
        }
        val cardStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_BORDER
            style = Paint.Style.STROKE
            strokeWidth = 1f
        }
        canvas.drawRoundRect(cardRect, 8f, 8f, cardFill)
        canvas.drawRoundRect(cardRect, 8f, 8f, cardStroke)

        val qrBoxSize = 114f
        val qrLeft = cardRect.right - 14f - qrBoxSize
        val qrTop = cardRect.top + 12f
        drawQrMatrix(canvas, qrMatrix, qrLeft, qrTop, qrBoxSize)

        val qrCaptionPaint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_INK_MUTED
            textSize = 7.5f
            typeface = Typeface.SANS_SERIF
        }
        val qrCaptionLayout = StaticLayout.Builder
            .obtain(content.labels.qrCaption, 0, content.labels.qrCaption.length, qrCaptionPaint, qrBoxSize.toInt())
            .setAlignment(Layout.Alignment.ALIGN_CENTER)
            .setIncludePad(false)
            .build()
        canvas.save()
        canvas.translate(qrLeft, qrTop + qrBoxSize + 3f)
        qrCaptionLayout.draw(canvas)
        canvas.restore()

        val textLeft = cardRect.left + 16f
        val labelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_TEAL
            textSize = 8.5f
            typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
        }
        val valuePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_INK
            textSize = 13f
            typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
        }
        val monoPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_INK
            textSize = 13.5f
            typeface = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD)
        }
        val fpPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_INK_MUTED
            textSize = 8.5f
            typeface = Typeface.MONOSPACE
        }

        var ty = cardRect.top + 20f
        canvas.drawText(content.labels.publicIdentityHeader, textLeft, ty, labelPaint)
        ty += 16f
        if (content.artistName.isNotBlank()) {
            val maxArtistWidth = (qrLeft - 14f - textLeft).coerceAtLeast(60f)
            val drawnArtistName = if (valuePaint.measureText(content.artistName) <= maxArtistWidth) {
                content.artistName
            } else {
                val ellipsis = "…"
                val avail = (maxArtistWidth - valuePaint.measureText(ellipsis)).coerceAtLeast(0f)
                val count = valuePaint.breakText(content.artistName, true, avail, null)
                content.artistName.take(count).trimEnd() + ellipsis
            }
            canvas.drawText(drawnArtistName, textLeft, ty, valuePaint)
            ty += 18f
        }
        canvas.drawText(content.labels.shortIdLabel, textLeft, ty, fpPaint)
        ty += 14f
        canvas.drawText(content.masterShortId, textLeft, ty, monoPaint)
        ty += 18f

        canvas.drawText(content.labels.fingerprintLabel, textLeft, ty, fpPaint)
        ty += 12f
        val groups = content.formattedFingerprintGroups().split(' ')
        val line1 = groups.take(8).joinToString(" ")
        val line2 = groups.drop(8).joinToString(" ")
        canvas.drawText(line1, textLeft, ty, fpPaint)
        ty += 11f
        canvas.drawText(line2, textLeft, ty, fpPaint)

        if (content.createdUtc.isNotBlank()) {
            ty += 13f
            val createdLine = if (content.labels.createdUtcFormat.contains("%s")) {
                content.labels.createdUtcFormat.replace("%s", content.createdUtc)
            } else {
                "${content.labels.createdUtcFormat} ${content.createdUtc}"
            }
            canvas.drawText(createdLine, textLeft, ty, fpPaint)
        }
        return cardRect.bottom
    }

    private fun drawQrMatrix(
        canvas: Canvas,
        matrix: QrMatrix,
        left: Float,
        top: Float,
        boxSize: Float,
    ) {
        val totalModules = matrix.size + OfflineQrCode.QUIET_ZONE_MODULES * 2
        val moduleSize = boxSize / totalModules.toFloat()

        val quietFill = Paint().apply {
            color = COLOR_CARD_BG
            style = Paint.Style.FILL
        }
        val borderPaint = Paint().apply {
            color = COLOR_BORDER
            style = Paint.Style.STROKE
            strokeWidth = 0.75f
        }
        canvas.drawRect(left, top, left + boxSize, top + boxSize, quietFill)
        canvas.drawRect(left, top, left + boxSize, top + boxSize, borderPaint)

        val darkPaint = Paint().apply {
            color = COLOR_INK
            style = Paint.Style.FILL
        }
        val originX = left + OfflineQrCode.QUIET_ZONE_MODULES * moduleSize
        val originY = top + OfflineQrCode.QUIET_ZONE_MODULES * moduleSize
        for (my in 0 until matrix.size) {
            for (mx in 0 until matrix.size) {
                if (matrix.isDark(mx, my)) {
                    val rx = originX + mx * moduleSize
                    val ry = originY + my * moduleSize
                    canvas.drawRect(rx, ry, rx + moduleSize, ry + moduleSize, darkPaint)
                }
            }
        }
    }

    private fun drawWordsGrid(
        canvas: Canvas,
        content: RecoverySheetContent,
        top: Float,
    ): Float {
        val sectionPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_INK
            textSize = 11.5f
            typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
        }
        canvas.drawText(content.labels.wordsSectionTitle, MARGIN_PT, top + 12f, sectionPaint)

        val gridTop = top + 22f
        val cols = 2
        val rows = 6
        val colGap = 14f
        val rowGap = 10f
        val contentW = PAGE_WIDTH_PT - 2f * MARGIN_PT
        val cardW = (contentW - colGap) / cols.toFloat()
        val cardH = 38f

        val cardBg = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_CARD_BG
            style = Paint.Style.FILL
        }
        val cardStroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_BORDER
            style = Paint.Style.STROKE
            strokeWidth = 1f
        }
        val idxPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_TEAL
            textSize = 10.5f
            typeface = Typeface.create(Typeface.MONOSPACE, Typeface.BOLD)
        }
        val wordPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_INK
            textSize = 13.5f
            typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
        }

        for (i in 0 until Bip39Mnemonic.WORD_COUNT_12) {
            val row = i % rows
            val col = i / rows
            val x = MARGIN_PT + col * (cardW + colGap)
            val y = gridTop + row * (cardH + rowGap)
            val r = RectF(x, y, x + cardW, y + cardH)
            canvas.drawRoundRect(r, 6f, 6f, cardBg)
            canvas.drawRoundRect(r, 6f, 6f, cardStroke)

            val num = (i + 1).toString().padStart(2, '0')
            canvas.drawText(num, x + 12f, y + 23.5f, idxPaint)
            canvas.drawText(content.words[i], x + 38f, y + 23.5f, wordPaint)
        }
        return gridTop + rows * cardH + (rows - 1) * rowGap
    }

    private fun drawWarningBox(canvas: Canvas, labels: RecoverySheetLabels, top: Float): Float {
        val textWidth = (PAGE_WIDTH_PT - 2f * MARGIN_PT - 28f).toInt().coerceAtLeast(100)
        val bodyPaint = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_INK
            textSize = 8.8f
            typeface = Typeface.SANS_SERIF
        }
        val bulletsText = listOf(
            labels.warningBullet1,
            labels.warningBullet2,
            labels.warningBullet3,
            labels.warningBullet4,
        ).joinToString("\n")
        val layout = StaticLayout.Builder
            .obtain(bulletsText, 0, bulletsText.length, bodyPaint, textWidth)
            .setAlignment(Layout.Alignment.ALIGN_NORMAL)
            .setLineSpacing(2.5f, 1f)
            .setIncludePad(false)
            .build()
        val boxH = maxOf(88f, 34f + layout.height.toFloat())
        val rect = RectF(MARGIN_PT, top, PAGE_WIDTH_PT - MARGIN_PT, top + boxH)
        val fill = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_WARNING_BG
            style = Paint.Style.FILL
        }
        val stroke = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_TERRACOTTA
            style = Paint.Style.STROKE
            strokeWidth = 1.25f
        }
        canvas.drawRoundRect(rect, 7f, 7f, fill)
        canvas.drawRoundRect(rect, 7f, 7f, stroke)

        val titlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_TERRACOTTA
            textSize = 10f
            typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
        }
        val tx = rect.left + 14f
        canvas.drawText(labels.warningTitle, tx, rect.top + 19f, titlePaint)
        canvas.save()
        canvas.translate(tx, rect.top + 27f)
        layout.draw(canvas)
        canvas.restore()
        return rect.bottom
    }

    private fun drawNotesBox(canvas: Canvas, labels: RecoverySheetLabels, top: Float) {
        val bottom = PAGE_HEIGHT_PT - MARGIN_PT
        if (bottom - top < 48f) return
        val rect = RectF(MARGIN_PT, top, PAGE_WIDTH_PT - MARGIN_PT, bottom)
        val dottedPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_BORDER
            style = Paint.Style.STROKE
            strokeWidth = 1f
            pathEffect = DashPathEffect(floatArrayOf(3.5f, 4f), 0f)
        }
        canvas.drawRoundRect(rect, 7f, 7f, dottedPaint)

        val labelPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = COLOR_INK_MUTED
            textSize = 9f
            typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
        }
        canvas.drawText(labels.notesTitle, rect.left + 14f, rect.top + 18f, labelPaint)

        val rulePaint = Paint().apply {
            color = COLOR_BORDER
            strokeWidth = 0.7f
            pathEffect = DashPathEffect(floatArrayOf(2f, 3f), 0f)
        }
        var lineY = rect.top + 38f
        while (lineY < rect.bottom - 12f) {
            canvas.drawLine(rect.left + 14f, lineY, rect.right - 14f, lineY, rulePaint)
            lineY += 22f
        }
    }

    companion object {
        const val PAGE_WIDTH_PT = 595
        const val PAGE_HEIGHT_PT = 842
        private const val MARGIN_PT = 36f

        private const val COLOR_PAPER = 0xFFF7F4EE.toInt()
        private const val COLOR_INK = 0xFF181A1F.toInt()
        private const val COLOR_INK_MUTED = 0xFF52565E.toInt()
        private const val COLOR_TEAL = 0xFF1E6B7B.toInt()
        private const val COLOR_TERRACOTTA = 0xFF9A4624.toInt()
        private const val COLOR_BORDER = 0xFFD8D1C4.toInt()
        private const val COLOR_CARD_BG = 0xFFFFFFFF.toInt()
        private const val COLOR_WARNING_BG = 0xFFFAF1EC.toInt()
    }
}
