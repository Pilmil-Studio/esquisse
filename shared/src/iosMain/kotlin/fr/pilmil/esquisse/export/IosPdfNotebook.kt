@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class, kotlinx.cinterop.BetaInteropApi::class)

package fr.pilmil.esquisse.export

import kotlinx.cinterop.CValue
import kotlinx.cinterop.ObjCObjectVar
import kotlinx.cinterop.addressOf
import kotlinx.cinterop.alloc
import kotlinx.cinterop.autoreleasepool
import kotlinx.cinterop.memScoped
import kotlinx.cinterop.ptr
import kotlinx.cinterop.useContents
import kotlinx.cinterop.usePinned
import kotlinx.cinterop.value
import platform.CoreGraphics.CGBitmapContextCreate
import platform.CoreGraphics.CGColorSpaceCreateDeviceRGB
import platform.CoreGraphics.CGColorSpaceRelease
import platform.CoreGraphics.CGContextClearRect
import platform.CoreGraphics.CGContextDrawPDFPage
import platform.CoreGraphics.CGContextFillRect
import platform.CoreGraphics.CGContextRelease
import platform.CoreGraphics.CGContextRestoreGState
import platform.CoreGraphics.CGContextSaveGState
import platform.CoreGraphics.CGContextScaleCTM
import platform.CoreGraphics.CGContextSetRGBFillColor
import platform.CoreGraphics.CGContextTranslateCTM
import platform.CoreGraphics.CGRect
import platform.CoreGraphics.CGRectMake
import platform.CoreGraphics.CGImageAlphaInfo
import platform.Foundation.NSError
import platform.Foundation.NSFileManager
import platform.Foundation.NSURL
import platform.PDFKit.PDFDocument
import platform.PDFKit.kPDFDisplayBoxMediaBox
import platform.UIKit.UIGraphicsPDFRenderer
import platform.UIKit.UIGraphicsPDFRendererFormat
import platform.UIKit.UIImage

/**
 * Importation et exportation PDF hors ligne sur iOS / iPadOS via `PDFKit` et `UIGraphicsPDFRenderer`.
 * Libère explicitement les ressources CoreGraphics (`CGContextRelease`, `CGColorSpaceRelease`) et
 * isole chaque page dans un `autoreleasepool` afin de contenir la mémoire sur les carnets multi-pages.
 */
object IosPdfNotebook {
    private class PdfBox(
        val originX: Double,
        val originY: Double,
        val width: Double,
        val height: Double,
    )

    fun pageCount(pdfPath: String): Int {
        if (pdfPath.isBlank()) return 0
        return autoreleasepool {
            val doc = PDFDocument(uRL = NSURL.fileURLWithPath(pdfPath)) ?: return@autoreleasepool 0
            doc.pageCount.toInt()
        }
    }

    /**
     * Rend la page [pageIndex] (0-based) en tampon RGBA8 prémultiplié ajusté à [targetW] x [targetH].
     * Renvoie `null` si le document est illisible, l'index hors bornes ou la taille invalide.
     */
    fun renderPageRgba(pdfPath: String, pageIndex: Int, targetW: Int, targetH: Int): ByteArray? {
        if (pdfPath.isBlank() || pageIndex < 0 || targetW <= 0 || targetH <= 0) return null
        val pixelCount = targetW.toLong() * targetH.toLong()
        if (pixelCount <= 0L || pixelCount > (Int.MAX_VALUE / 4).toLong()) return null

        return autoreleasepool {
            val doc = PDFDocument(uRL = NSURL.fileURLWithPath(pdfPath)) ?: return@autoreleasepool null
            val totalPages = doc.pageCount.toInt()
            if (pageIndex >= totalPages) return@autoreleasepool null
            val page = doc.pageAtIndex(pageIndex.toULong()) ?: return@autoreleasepool null
            val pageRef = page.pageRef ?: return@autoreleasepool null
            val bounds: CValue<CGRect> = page.boundsForBox(kPDFDisplayBoxMediaBox)
            val box = bounds.useContents {
                PdfBox(origin.x, origin.y, size.width, size.height)
            }
            if (box.width <= 0.0 || box.height <= 0.0) return@autoreleasepool null

            val out = ByteArray((pixelCount * 4L).toInt())
            val colorSpace = CGColorSpaceCreateDeviceRGB() ?: return@autoreleasepool null
            try {
                out.usePinned { pinned ->
                    val ctx = CGBitmapContextCreate(
                        data = pinned.addressOf(0),
                        width = targetW.toULong(),
                        height = targetH.toULong(),
                        bitsPerComponent = 8u,
                        bytesPerRow = (targetW * 4).toULong(),
                        space = colorSpace,
                        bitmapInfo = CGImageAlphaInfo.kCGImageAlphaPremultipliedLast.value,
                    ) ?: return@autoreleasepool null
                    try {
                        val rect = CGRectMake(0.0, 0.0, targetW.toDouble(), targetH.toDouble())
                        CGContextClearRect(ctx, rect)
                        CGContextSetRGBFillColor(ctx, 1.0, 1.0, 1.0, 1.0)
                        CGContextFillRect(ctx, rect)
                        CGContextSaveGState(ctx)
                        CGContextScaleCTM(ctx, targetW.toDouble() / box.width, targetH.toDouble() / box.height)
                        CGContextTranslateCTM(ctx, -box.originX, -box.originY)
                        CGContextDrawPDFPage(ctx, pageRef)
                        CGContextRestoreGState(ctx)
                    } finally {
                        CGContextRelease(ctx)
                    }
                }
            } finally {
                CGColorSpaceRelease(colorSpace)
            }
            out
        }
    }

    /**
     * Exporte une liste d'images [pages] dans un fichier PDF unique à [outputPath].
     */
    fun exportImagesToPdf(
        outputPath: String,
        pageWidthPt: Double,
        pageHeightPt: Double,
        pages: List<UIImage>,
    ): Boolean {
        if (outputPath.isBlank() || pages.isEmpty() || pageWidthPt <= 0.0 || pageHeightPt <= 0.0) {
            return false
        }
        ensureParentDirectory(outputPath)
        val bounds = CGRectMake(0.0, 0.0, pageWidthPt, pageHeightPt)
        val format = UIGraphicsPDFRendererFormat()
        val renderer = UIGraphicsPDFRenderer(bounds = bounds, format = format)
        val url = NSURL.fileURLWithPath(outputPath)
        return memScoped {
            val errVar = alloc<ObjCObjectVar<NSError?>>()
            val ok = renderer.writePDFToURL(url, withActions = { ctx ->
                for (img in pages) {
                    autoreleasepool {
                        ctx?.beginPage()
                        img.drawInRect(bounds)
                    }
                }
            }, error = errVar.ptr)
            ok && errVar.value == null
        }
    }

    /**
     * Exporte une liste de fichiers PNG/JPG [imagePaths] page par page sans charger tout le carnet en RAM.
     */
    fun exportImageFilesToPdf(
        outputPath: String,
        pageWidthPt: Double,
        pageHeightPt: Double,
        imagePaths: List<String>,
    ): Boolean {
        if (outputPath.isBlank() || imagePaths.isEmpty() || pageWidthPt <= 0.0 || pageHeightPt <= 0.0) {
            return false
        }
        ensureParentDirectory(outputPath)
        val bounds = CGRectMake(0.0, 0.0, pageWidthPt, pageHeightPt)
        val format = UIGraphicsPDFRendererFormat()
        val renderer = UIGraphicsPDFRenderer(bounds = bounds, format = format)
        val url = NSURL.fileURLWithPath(outputPath)
        return memScoped {
            val errVar = alloc<ObjCObjectVar<NSError?>>()
            val ok = renderer.writePDFToURL(url, withActions = { ctx ->
                for (path in imagePaths) {
                    autoreleasepool {
                        val img = UIImage.imageWithContentsOfFile(path) ?: return@autoreleasepool
                        ctx?.beginPage()
                        img.drawInRect(bounds)
                    }
                }
            }, error = errVar.ptr)
            ok && errVar.value == null
        }
    }

    private fun ensureParentDirectory(outputPath: String) {
        val url = NSURL.fileURLWithPath(outputPath)
        val parent = url.URLByDeletingLastPathComponent?.path ?: return
        NSFileManager.defaultManager.createDirectoryAtPath(
            parent,
            withIntermediateDirectories = true,
            attributes = null,
            error = null,
        )
    }
}
