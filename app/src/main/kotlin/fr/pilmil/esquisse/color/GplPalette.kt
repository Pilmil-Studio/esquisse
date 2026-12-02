package fr.pilmil.esquisse.color

import java.io.File

data class GplPalette(
    val name: String,
    val columns: Int,
    val entries: List<GplEntry>,
) {
    data class GplEntry(
        val r: Int,
        val g: Int,
        val b: Int,
        val name: String,
    ) {
        val argb: Int
            get() = (0xFF shl 24) or ((r.coerceIn(0, 255)) shl 16) or ((g.coerceIn(0, 255)) shl 8) or (b.coerceIn(0, 255))
    }

    companion object {
        fun read(file: File): GplPalette? {
            if (!file.isFile) return null
            val lines = runCatching { file.readLines(Charsets.UTF_8) }.getOrNull() ?: return null
            return parse(lines)
        }

        fun parse(lines: List<String>): GplPalette? {
            if (lines.isEmpty()) return null

            // Check header
            val header = lines[0].trim()
            if (!header.startsWith("GIMP Palette", ignoreCase = true)) {
                return null
            }

            var paletteName = "Untitled"
            var columns = 0
            val entries = mutableListOf<GplEntry>()
            var readingColors = false

            for (i in 1 until lines.size) {
                val rawLine = lines[i]
                val trimmed = rawLine.trim()
                if (trimmed.isEmpty() || trimmed.startsWith("#")) {
                    continue
                }

                if (!readingColors) {
                    if (trimmed.startsWith("Name:", ignoreCase = true)) {
                        paletteName = trimmed.substring(5).trim()
                        continue
                    }
                    if (trimmed.startsWith("Columns:", ignoreCase = true)) {
                        columns = trimmed.substring(8).trim().toIntOrNull() ?: 0
                        readingColors = true
                        continue
                    }
                    // If no explicit columns header line, but color line starts, transition
                    if (isColorLine(trimmed)) {
                        readingColors = true
                        // process this line as color
                    } else {
                        continue
                    }
                }

                if (readingColors) {
                    val entry = parseColorLine(trimmed)
                    if (entry != null) {
                        entries.add(entry)
                    }
                }
            }

            if (entries.isEmpty() && !lines.any { isColorLine(it.trim()) }) {
                // If header valid but no colors found
                return null
            }

            return GplPalette(
                name = paletteName,
                columns = columns,
                entries = entries,
            )
        }

        fun write(palette: GplPalette, file: File) {
            UserPalettesStore.atomicWriteText(file, format(palette))
        }

        fun format(palette: GplPalette): String {
            val sb = StringBuilder()
            sb.append("GIMP Palette\n")
            sb.append("Name: ").append(palette.name).append("\n")
            if (palette.columns > 0) {
                sb.append("Columns: ").append(palette.columns).append("\n")
            }
            sb.append("# Palette exportée depuis Esquisse\n")
            for (entry in palette.entries) {
                val rStr = entry.r.coerceIn(0, 255).toString().padStart(3, ' ')
                val gStr = entry.g.coerceIn(0, 255).toString().padStart(3, ' ')
                val bStr = entry.b.coerceIn(0, 255).toString().padStart(3, ' ')
                sb.append("$rStr $gStr $bStr\t${entry.name}\n")
            }
            return sb.toString()
        }

        private fun isColorLine(trimmed: String): Boolean {
            val parts = trimmed.split(Regex("\\s+"), limit = 4)
            if (parts.size < 3) return false
            return parts[0].toIntOrNull() != null &&
                    parts[1].toIntOrNull() != null &&
                    parts[2].toIntOrNull() != null
        }

        private fun parseColorLine(trimmed: String): GplEntry? {
            val parts = trimmed.split(Regex("\\s+"), limit = 4)
            if (parts.size < 3) return null
            val r = parts[0].toIntOrNull() ?: return null
            val g = parts[1].toIntOrNull() ?: return null
            val b = parts[2].toIntOrNull() ?: return null
            val name = if (parts.size >= 4) parts[3].trim() else "RGB($r,$g,$b)"
            return GplEntry(r = r, g = g, b = b, name = name)
        }
    }
}
