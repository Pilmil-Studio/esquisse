package fr.pilmil.esquisse.prefs

import fr.pilmil.esquisse.engine.BrushDynamics
import java.io.ByteArrayOutputStream
import java.io.InputStream
import java.util.UUID
import kotlin.math.max
import kotlin.math.roundToInt

/** Raison pour laquelle un fichier `.abr` ne fournit aucune pointe. */
enum class AbrError { TOO_LARGE, UNSUPPORTED_VERSION, CORRUPT, NO_SAMPLED_BRUSH }

/** Pointe extraite : masque 8 bits (255 = encre) et espacement Photoshop en % du diamètre, s'il est présent. */
data class AbrTip(
    val mask: BrushTipImporter.TipMask,
    val spacingPercent: Int?,
    val sourceWidth: Int,
    val sourceHeight: Int,
)

/**
 * @property skippedCount brosses ignorées (calculées, illisibles ou hors limites).
 * @property limitReached un plafond (nombre de pointes ou pixels cumulés) a écarté des brosses.
 * @property damaged le fichier est tronqué ou incohérent ; les pointes lues avant le défaut sont conservées.
 * @property error renseigné seulement si [tips] est vide.
 */
data class AbrImportResult(
    val tips: List<AbrTip>,
    val skippedCount: Int = 0,
    val limitReached: Boolean = false,
    val damaged: Boolean = false,
    val error: AbrError? = null,
)

/**
 * Brosses ajoutées à la bibliothèque par [AbrBrushImporter.importIntoLibrary].
 *
 * @property brushes bibliothèque complète après l'import.
 * @property libraryFull des pointes lisibles ont été laissées de côté : plus de place pour une brosse ou une pointe.
 * @property saveFailed l'écriture a échoué ; rien n'a été ajouté.
 */
data class AbrLibraryImport(
    val added: List<CustomBrush>,
    val brushes: List<CustomBrush>,
    val source: AbrImportResult,
    val libraryFull: Boolean = false,
    val saveFailed: Boolean = false,
)

/**
 * Lit les pointes échantillonnées des brosses Photoshop `.abr` : versions 1 et 2, puis 6 et suivantes
 * (section `8BIMsamp`), données brutes ou PackBits, 8 ou 16 bits. Les brosses calculées sont ignorées.
 * Les images sont réduites ligne par ligne : aucune pointe pleine résolution n'est allouée.
 */
object AbrBrushImporter {

    const val MAX_INPUT_BYTES: Int = 24 * 1024 * 1024

    /** Celui du moteur : une pointe plus grande est réduite pendant la lecture, jamais allouée en entier. */
    const val MAX_TIP_SIDE: Int = BrushTipStore.MAX_SIDE
    const val MAX_SOURCE_SIDE: Int = 8192
    const val MAX_TIPS: Int = 64

    /** Pixels source cumulés d'un même pack, pour borner le temps de décodage. */
    const val MAX_TOTAL_SOURCE_PIXELS: Long = 256L * 1024L * 1024L

    private const val DEFAULT_PACK_NAME = "Pointe ABR"
    private const val LOCALIZED_NAME_PREFIX = "$$$/"
    private const val COPY_BUFFER_BYTES = 64 * 1024

    private const val VERSION_CLASSIC_PLAIN = 1
    private const val VERSION_CLASSIC_NAMED = 2
    private val MODERN_VERSIONS = setOf(6, 7, 9, 10)
    private val MODERN_SUBVERSIONS = setOf(1, 2)

    private const val CLASSIC_TYPE_SAMPLED = 2
    private const val CLASSIC_RECORD_HEADER_BYTES = 6
    private const val CLASSIC_MISC_BYTES = 4
    private const val CLASSIC_ANTIALIAS_BYTES = 1
    private const val CLASSIC_SHORT_BOUNDS_BYTES = 8

    private const val SECTION_SIGNATURE = "8BIM"
    private const val SECTION_HEADER_BYTES = 12
    private const val SECTION_MAX_PADDING = 3
    private const val SAMPLE_KEY_BYTES = 37
    private const val SAMPLE_SKIP_SUBVERSION_1 = 10
    private const val SAMPLE_SKIP_SUBVERSION_2 = 264
    private const val SAMPLE_ALIGNMENT = 4

    private const val DEPTH_8 = 8
    private const val DEPTH_16 = 16
    private const val COMPRESSION_RAW = 0
    private const val COMPRESSION_PACKBITS = 1
    private const val PACKBITS_NO_OP = -128

    /** Lit au plus [MAX_INPUT_BYTES] octets ; `null` si le flux est plus long. */
    fun readBounded(input: InputStream): ByteArray? {
        val out = ByteArrayOutputStream()
        val buffer = ByteArray(COPY_BUFFER_BYTES)
        while (true) {
            val read = input.read(buffer)
            if (read < 0) return out.toByteArray()
            if (out.size() + read > MAX_INPUT_BYTES) return null
            out.write(buffer, 0, read)
        }
    }

    fun looksLikeAbr(bytes: ByteArray): Boolean {
        if (bytes.size < 4) return false
        val version = unsigned16(bytes, 0)
        return version == VERSION_CLASSIC_PLAIN || version == VERSION_CLASSIC_NAMED ||
            (version in MODERN_VERSIONS && unsigned16(bytes, 2) in MODERN_SUBVERSIONS)
    }

    /** Préréglages prêts pour [CustomBrushStore], avec des identifiants et des noms distincts. */
    fun importBrushes(bytes: ByteArray, fallbackName: String): List<CustomBrush> =
        parse(bytes, fallbackName).tips.mapIndexed { index, tip ->
            val brush = BrushTipImporter.buildCustomBrush(tip.mask)
            brush.copy(id = "${brush.id}_$index")
        }

    /**
     * Ajoute à la bibliothèque une brosse par pointe lisible, chacune liée à sa pointe bitmap. Les brosses existantes ne
     * changent pas ; les pointes écrites sont retirées si la bibliothèque ne peut pas être enregistrée.
     */
    fun importIntoLibrary(
        bytes: ByteArray,
        fallbackName: String,
        tips: BrushTipStore,
        brushes: CustomBrushStore,
    ): AbrLibraryImport {
        val source = parse(bytes, fallbackName)
        val current = brushes.loadAll()
        val room = (CustomBrushStore.MAX_CUSTOM_BRUSHES - current.size).coerceAtLeast(0)
        val added = ArrayList<CustomBrush>()
        for (tip in source.tips.take(room)) {
            val tipId = tips.save(tip.mask.width, tip.mask.height, tip.mask.alpha) ?: break
            added += brushFor(tip, tipId)
        }
        val saved = added.isEmpty() || brushes.saveAll(current + added)
        if (!saved) added.forEach { brush -> brush.adjustment.dynamics?.let { tips.delete(it.bitmapTipId) } }
        return AbrLibraryImport(
            added = if (saved) added else emptyList(),
            brushes = if (saved) current + added else current,
            source = source,
            libraryFull = added.size < source.tips.size,
            saveFailed = !saved,
        )
    }

    private fun brushFor(tip: AbrTip, tipId: Int): CustomBrush {
        val brush = BrushTipImporter.buildCustomBrush(tip.mask)
        // Photoshop compte en % du diamètre, le moteur en part du rayon.
        val spacing = tip.spacingPercent?.takeIf { it > 0 }
            ?.let { (it / 50f).coerceIn(BrushDynamics.SPACING_MIN, BrushDynamics.SPACING_MAX) }
        return brush.copy(
            id = UUID.randomUUID().toString(),
            adjustment = brush.adjustment.copy(
                dynamics = BrushDynamics(
                    spacingRatio = spacing ?: BrushDynamics.NEUTRAL.spacingRatio,
                    bitmapTipId = tipId,
                ),
            ),
        )
    }

    fun parse(bytes: ByteArray, fallbackName: String): AbrImportResult {
        if (bytes.size > MAX_INPUT_BYTES) return AbrImportResult(emptyList(), error = AbrError.TOO_LARGE)
        if (!looksLikeAbr(bytes)) return AbrImportResult(emptyList(), error = AbrError.UNSUPPORTED_VERSION)

        val collector = TipCollector()
        val reader = AbrReader(bytes, 0, bytes.size)
        try {
            val version = reader.u16()
            if (version in MODERN_VERSIONS) {
                parseModern(reader, reader.u16(), collector)
            } else {
                parseClassic(reader, version, collector)
            }
        } catch (_: AbrFormatException) {
            collector.damaged = true
        }
        return collector.toResult(fallbackName)
    }

    private fun parseClassic(reader: AbrReader, version: Int, collector: TipCollector) {
        val count = reader.u16()
        for (index in 0 until count) {
            if (collector.isFull) {
                collector.limitReached = true
                return
            }
            if (reader.remaining < CLASSIC_RECORD_HEADER_BYTES) {
                collector.damaged = true
                return
            }
            val type = reader.u16()
            val body = reader.slice(reader.i32())
            if (type == CLASSIC_TYPE_SAMPLED) {
                collector.tryAdd { readClassicSample(body, version, collector) }
            } else {
                collector.skippedCount++
                collector.computedCount++
            }
        }
    }

    private fun readClassicSample(body: AbrReader, version: Int, collector: TipCollector): RawTip {
        body.skip(CLASSIC_MISC_BYTES)
        val spacing = body.u16()
        val name = if (version == VERSION_CLASSIC_NAMED) body.unicodeString() else null
        body.skip(CLASSIC_ANTIALIAS_BYTES + CLASSIC_SHORT_BOUNDS_BYTES)
        return readBitmap(body, collector).copy(name = name, spacingPercent = spacing)
    }

    private fun parseModern(reader: AbrReader, subversion: Int, collector: TipCollector) {
        var samples: AbrReader? = null
        var descriptor: AbrReader? = null
        while (reader.remaining >= SECTION_HEADER_BYTES) {
            if (!skipToSignature(reader)) {
                collector.damaged = true
                break
            }
            reader.skip(SECTION_SIGNATURE.length)
            val key = reader.ascii(SECTION_SIGNATURE.length)
            val length = reader.i32()
            if (length < 0 || length > reader.remaining) collector.damaged = true
            val section = reader.slice(if (length < 0) 0 else minOf(length, reader.remaining))
            when (key) {
                "samp" -> samples = section
                "desc" -> descriptor = section
            }
        }
        val metadata = descriptor?.let { AbrDescriptorScanner(it).scan() }.orEmpty()
        samples?.let { parseSamples(it, subversion, metadata, collector) }
    }

    private fun skipToSignature(reader: AbrReader): Boolean {
        for (padding in 0..SECTION_MAX_PADDING) {
            if (reader.startsWith(SECTION_SIGNATURE, padding)) {
                reader.skip(padding)
                return true
            }
        }
        return false
    }

    private fun parseSamples(
        samples: AbrReader,
        subversion: Int,
        metadata: Map<String, AbrPresetInfo>,
        collector: TipCollector,
    ) {
        while (samples.remaining >= SAMPLE_ALIGNMENT) {
            if (collector.isFull) {
                collector.limitReached = true
                return
            }
            val size = samples.i32()
            if (size <= 0 || size > samples.remaining) {
                collector.damaged = true
                return
            }
            val body = samples.slice(size)
            val padding = (SAMPLE_ALIGNMENT - size % SAMPLE_ALIGNMENT) % SAMPLE_ALIGNMENT
            samples.skip(minOf(padding, samples.remaining))
            collector.tryAdd { readModernSample(body, subversion, metadata, collector) }
        }
    }

    private fun readModernSample(
        body: AbrReader,
        subversion: Int,
        metadata: Map<String, AbrPresetInfo>,
        collector: TipCollector,
    ): RawTip {
        // Chaîne Pascal : un octet de longueur puis l'UUID que référence la section `desc`.
        val uuid = body.ascii(SAMPLE_KEY_BYTES).drop(1)
        body.skip(if (subversion == 1) SAMPLE_SKIP_SUBVERSION_1 else SAMPLE_SKIP_SUBVERSION_2)
        val info = metadata[uuid]
        return readBitmap(body, collector).copy(name = info?.name, spacingPercent = info?.spacingPercent)
    }

    /** Bornes (haut, gauche, bas, droite), profondeur, compression puis pixels. */
    private fun readBitmap(body: AbrReader, collector: TipCollector): RawTip {
        val top = body.i32().toLong()
        val left = body.i32().toLong()
        val bottom = body.i32().toLong()
        val right = body.i32().toLong()
        val depth = body.u16()
        val compression = body.u8()
        val width = right - left
        val height = bottom - top
        if (width !in 1L..MAX_SOURCE_SIDE || height !in 1L..MAX_SOURCE_SIDE) abrFail("Dimensions hors limites")
        if (depth != DEPTH_8 && depth != DEPTH_16) abrFail("Profondeur non gérée : $depth")
        collector.reservePixels(width * height)

        val downsampler = TipDownsampler(width.toInt(), height.toInt())
        val bytesPerSample = depth / DEPTH_8
        val row = ByteArray(width.toInt() * bytesPerSample)
        when (compression) {
            COMPRESSION_RAW -> readRawRows(body, row, height.toInt(), downsampler, bytesPerSample)
            COMPRESSION_PACKBITS -> readPackedRows(body, row, height.toInt(), downsampler, bytesPerSample)
            else -> abrFail("Compression non gérée : $compression")
        }
        return RawTip(
            name = null,
            spacingPercent = null,
            width = downsampler.width,
            height = downsampler.height,
            alpha = downsampler.pixels,
            sourceWidth = width.toInt(),
            sourceHeight = height.toInt(),
        )
    }

    private fun readRawRows(
        body: AbrReader,
        row: ByteArray,
        height: Int,
        downsampler: TipDownsampler,
        bytesPerSample: Int,
    ) {
        for (y in 0 until height) {
            body.readInto(row, 0, row.size)
            downsampler.addRow(row, bytesPerSample)
        }
    }

    private fun readPackedRows(
        body: AbrReader,
        row: ByteArray,
        height: Int,
        downsampler: TipDownsampler,
        bytesPerSample: Int,
    ) {
        val lengths = IntArray(height)
        for (y in 0 until height) lengths[y] = body.u16()
        for (y in 0 until height) {
            unpackBits(body.slice(lengths[y]), row)
            downsampler.addRow(row, bytesPerSample)
        }
    }

    private fun unpackBits(line: AbrReader, out: ByteArray) {
        var position = 0
        while (position < out.size) {
            val header = line.u8().toByte().toInt()
            if (header == PACKBITS_NO_OP) continue
            val count = if (header >= 0) header + 1 else 1 - header
            if (count > out.size - position) abrFail("Ligne PackBits trop longue")
            if (header >= 0) {
                line.readInto(out, position, count)
            } else {
                out.fill(line.u8().toByte(), position, position + count)
            }
            position += count
        }
    }

    private fun unsigned16(bytes: ByteArray, offset: Int): Int =
        ((bytes[offset].toInt() and 0xFF) shl 8) or (bytes[offset + 1].toInt() and 0xFF)

    private data class RawTip(
        val name: String?,
        val spacingPercent: Int?,
        val width: Int,
        val height: Int,
        val alpha: ByteArray,
        val sourceWidth: Int,
        val sourceHeight: Int,
    )

    private class TipCollector {
        private val tips = ArrayList<RawTip>()
        private var sourcePixels = 0L
        var skippedCount = 0
        var computedCount = 0
        var limitReached = false
        var damaged = false

        val isFull: Boolean get() = tips.size >= MAX_TIPS

        fun reservePixels(pixels: Long) {
            if (sourcePixels + pixels > MAX_TOTAL_SOURCE_PIXELS) {
                limitReached = true
                abrFail("Trop de pixels dans le pack")
            }
            sourcePixels += pixels
        }

        /** Une brosse illisible est écartée sans condamner les suivantes. */
        fun tryAdd(read: () -> RawTip) {
            try {
                tips.add(read())
            } catch (_: AbrFormatException) {
                skippedCount++
            }
        }

        fun toResult(fallbackName: String): AbrImportResult {
            val error = when {
                tips.isNotEmpty() -> null
                damaged || skippedCount > computedCount -> AbrError.CORRUPT
                else -> AbrError.NO_SAMPLED_BRUSH
            }
            return AbrImportResult(named(fallbackName), skippedCount, limitReached, damaged, error)
        }

        private fun named(fallbackName: String): List<AbrTip> {
            val base = fallbackName.substringBeforeLast('.').trim().ifEmpty { DEFAULT_PACK_NAME }
            val used = HashSet<String>()
            return tips.mapIndexed { index, raw ->
                val own = cleanName(raw.name)
                val wanted = own ?: base
                val numbered = own == null && tips.size > 1
                var name = fitName(wanted, if (numbered) " ${index + 1}" else "")
                var attempt = 2
                while (!used.add(name)) name = fitName(wanted, " ${attempt++}")
                AbrTip(
                    mask = BrushTipImporter.TipMask(name, raw.width, raw.height, raw.alpha),
                    spacingPercent = raw.spacingPercent,
                    sourceWidth = raw.sourceWidth,
                    sourceHeight = raw.sourceHeight,
                )
            }
        }

        private fun cleanName(raw: String?): String? {
            val trimmed = raw?.trim().orEmpty()
            val visible = if (trimmed.startsWith(LOCALIZED_NAME_PREFIX)) trimmed.substringAfter('=') else trimmed
            return visible.trim().ifEmpty { null }
        }

        private fun fitName(name: String, suffix: String): String =
            name.take(CustomBrushStore.MAX_NAME_LENGTH - suffix.length).trimEnd() + suffix
    }

    /** Réduction par moyenne de blocs, ligne après ligne ; le côté long ne dépasse pas [MAX_TIP_SIDE]. */
    private class TipDownsampler(private val sourceWidth: Int, private val sourceHeight: Int) {
        private val scale = minOf(1f, MAX_TIP_SIDE.toFloat() / max(sourceWidth, sourceHeight))
        val width: Int = (sourceWidth * scale).roundToInt().coerceIn(1, MAX_TIP_SIDE)
        val height: Int = (sourceHeight * scale).roundToInt().coerceIn(1, MAX_TIP_SIDE)
        val pixels = ByteArray(width * height)

        private val columnOf = IntArray(sourceWidth) { (it.toLong() * width / sourceWidth).toInt() }
        private val columnSizes = IntArray(width).also { sizes -> for (column in columnOf) sizes[column]++ }
        private val sums = IntArray(width)
        private var sourceRow = 0
        private var targetRow = 0
        private var rowsInTarget = 0

        /** En 16 bits gros-boutiste, seul l'octet fort de chaque échantillon est gardé. */
        fun addRow(row: ByteArray, bytesPerSample: Int) {
            val target = (sourceRow.toLong() * height / sourceHeight).toInt()
            if (target != targetRow) {
                flush()
                targetRow = target
            }
            for (x in 0 until sourceWidth) sums[columnOf[x]] += row[x * bytesPerSample].toInt() and 0xFF
            rowsInTarget++
            sourceRow++
            if (sourceRow == sourceHeight) flush()
        }

        private fun flush() {
            for (x in 0 until width) {
                val samples = columnSizes[x] * rowsInTarget
                pixels[targetRow * width + x] = ((sums[x] + samples / 2) / samples).toByte()
            }
            sums.fill(0)
            rowsInTarget = 0
        }
    }
}

private class AbrFormatException(message: String) : Exception(message)

private fun abrFail(message: String): Nothing = throw AbrFormatException(message)

/** Lecture gros-boutiste bornée à la tranche `[start, end)` : tout débordement lève [AbrFormatException]. */
private class AbrReader(private val data: ByteArray, start: Int, private val end: Int) {
    private var position = start

    val remaining: Int get() = end - position

    private fun take(count: Int): Int {
        if (count < 0 || count > remaining) abrFail("Fichier tronqué")
        val at = position
        position += count
        return at
    }

    fun skip(count: Int) {
        take(count)
    }

    fun slice(length: Int): AbrReader {
        val at = take(length)
        return AbrReader(data, at, at + length)
    }

    fun u8(): Int {
        val at = take(1)
        return data[at].toInt() and 0xFF
    }

    fun u16(): Int = (u8() shl 8) or u8()

    fun i32(): Int = (u16() shl 16) or u16()

    fun f64(): Double {
        val high = i32().toLong() shl 32
        val low = i32().toLong() and 0xFFFFFFFFL
        return Double.fromBits(high or low)
    }

    fun readInto(out: ByteArray, offset: Int, count: Int) {
        val at = take(count)
        data.copyInto(out, offset, at, at + count)
    }

    fun ascii(count: Int): String {
        val at = take(count)
        return String(data, at, count, Charsets.US_ASCII)
    }

    /** Longueur en caractères (4 octets) puis UTF-16 gros-boutiste, zéro final éventuel. */
    fun unicodeString(): String {
        val length = i32()
        if (length < 0 || length > remaining / 2) abrFail("Chaîne tronquée")
        val at = take(length * 2)
        return String(data, at, length * 2, Charsets.UTF_16BE).substringBefore('\u0000')
    }

    fun startsWith(text: String, offset: Int): Boolean =
        offset + text.length <= remaining &&
            text.indices.all { data[position + offset + it] == text[it].code.toByte() }
}

private data class AbrPresetInfo(val name: String?, val spacingPercent: Int?)

/**
 * Parcours minimal du descripteur Photoshop de la section `desc`, pour associer à chaque UUID de pointe
 * son nom et son espacement. Un type inconnu arrête le parcours en gardant les préréglages déjà lus.
 */
private class AbrDescriptorScanner(private val reader: AbrReader) {
    private val presets = HashMap<String, AbrPresetInfo>()
    private var itemCount = 0

    fun scan(): Map<String, AbrPresetInfo> {
        try {
            reader.skip(VERSION_BYTES)
            readDescriptor(0)
        } catch (_: AbrFormatException) {
            // Les noms sont facultatifs : les pointes restent importables sans eux.
        }
        return presets
    }

    private fun readDescriptor(depth: Int): Map<String, Any?> {
        reader.unicodeString()
        readId()
        val count = reader.i32()
        val values = HashMap<String, Any?>()
        for (index in 0 until count) {
            val key = readId()
            values[key] = readValue(reader.ascii(TYPE_BYTES), depth + 1)
        }
        record(values)
        return values
    }

    private fun record(values: Map<String, Any?>) {
        val name = values["Nm  "] as? String ?: return
        val tip = values["Brsh"] as? Map<*, *> ?: return
        val uuid = tip["sampledData"] as? String ?: return
        val spacing = (tip["Spcn"] as? Double)?.takeIf { it.isFinite() && it >= 0.0 }?.roundToInt()
        presets.getOrPut(uuid) { AbrPresetInfo(name, spacing) }
    }

    private fun readValue(type: String, depth: Int): Any? {
        if (depth > MAX_DEPTH || ++itemCount > MAX_ITEMS) abrFail("Descripteur trop complexe")
        return when (type) {
            "Objc", "GlbO" -> readDescriptor(depth)
            "VlLs" -> readList(depth)
            "TEXT" -> reader.unicodeString()
            "UntF" -> {
                reader.skip(TYPE_BYTES)
                reader.f64()
            }
            "doub" -> reader.f64()
            else -> skipValue(type)
        }
    }

    private fun readList(depth: Int): List<Any?> {
        val count = reader.i32()
        val values = ArrayList<Any?>()
        for (index in 0 until count) values.add(readValue(reader.ascii(TYPE_BYTES), depth + 1))
        return values
    }

    /** Valeurs sans intérêt pour l'import : consommées puis oubliées. */
    private fun skipValue(type: String): Any? {
        when (type) {
            "bool" -> reader.skip(1)
            "long" -> reader.skip(TYPE_BYTES)
            "comp" -> reader.skip(DOUBLE_BYTES)
            "enum" -> {
                readId()
                readId()
            }
            "type", "GlbC" -> {
                reader.unicodeString()
                readId()
            }
            "alis", "tdta" -> reader.skip(reader.i32())
            "UnFl" -> {
                reader.skip(TYPE_BYTES)
                val count = reader.i32()
                if (count < 0 || count > reader.remaining / DOUBLE_BYTES) abrFail("Tableau tronqué")
                reader.skip(count * DOUBLE_BYTES)
            }
            else -> abrFail("Type de descripteur inconnu : $type")
        }
        return null
    }

    private fun readId(): String {
        val length = reader.i32()
        return reader.ascii(if (length == 0) TYPE_BYTES else length)
    }

    private companion object {
        const val VERSION_BYTES = 4
        const val TYPE_BYTES = 4
        const val DOUBLE_BYTES = 8
        const val MAX_DEPTH = 16
        const val MAX_ITEMS = 50_000
    }
}
