@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class)

package fr.pilmil.esquisse.export

import kotlinx.cinterop.CValue
import kotlinx.cinterop.addressOf
import kotlinx.cinterop.useContents
import kotlinx.cinterop.usePinned
import platform.CoreGraphics.CGBitmapContextCreate
import platform.CoreGraphics.CGColorSpaceCreateDeviceRGB
import platform.CoreGraphics.CGContextClearRect
import platform.CoreGraphics.CGContextDrawPDFPage
import platform.CoreGraphics.CGContextFillRect
import platform.CoreGraphics.CGContextScaleCTM
import platform.CoreGraphics.CGContextSetRGBFillColor
import platform.CoreGraphics.CGContextTranslateCTM
import platform.CoreGraphics.CGRect
import platform.CoreGraphics.CGRectMake
import platform.CoreGraphics.CGImageAlphaInfo
import platform.Foundation.NSURL
import platform.PDFKit.PDFDocument
import platform.UIKit.UIGraphicsPDFRenderer
import platform.UIKit.UIGraphicsPDFRendererFormat
import platform.UIKit.UIImage

/**
 * Importation et exportation PDF sur iOS / iPadOS via `PDFKit` et `UIGraphicsPDFRenderer`.
 */
object IosPdfNotebook {
    fun pageCount(pdfPath: String): Int {
        val doc = PDFDocument(uRL = NSURL.fileURLWithPath(pdfPath)) ?: return 0
        return doc.pageCount.toInt()
    }

    /**
     * Rend la page [pageIndex] (0-based) en tampon RGBA8 non prémultiplié / prémultiplié ajusté à [targetW] x [targetH].
     */
    fun renderPageRgba(pdfPath: String, pageIndex: Int, targetW: Int, targetH: Int): ByteArray? {
        if (targetW <= 0 || targetH <= 0) return null
        val doc = PDFDocument(uRL = NSURL.fileURLWithPath(pdfPath)) ?: return null
        val page = doc.pageAtIndex(pageIndex.toULong()) ?: return null
        val pageRef = page.pageRef ?: return null
        val bounds: CValue<CGRect> = page.boundsForBox(platform.PDFKit.kPDFDisplayBoxMediaBox)
        val (pageW, pageH) = bounds.useContents { size.width to size.height }
        if (pageW <= 0.0 || pageH <= 0.0) return null

        val out = ByteArray(targetW * targetH * 4)
        val colorSpace = CGColorSpaceCreateDeviceRGB()
        out.usePinned { pinned ->
            val ctx = CGBitmapContextCreate(
                data = pinned.addressOf(0),
                width = targetW.toULong(),
                height = targetH.toULong(),
                bitsPerComponent = 8u,
                bytesPerRow = (targetW * 4).toULong(),
                space = colorSpace,
                bitmapInfo = CGImageAlphaInfo.kCGImageAlphaPremultipliedLast.value,
            ) ?: return null

            val rect = CGRectMake(0.0, 0.0, targetW.toDouble(), targetH.toDouble())
            CGContextClearRect(ctx, rect)
            CGContextSetRGBFillColor(ctx, 1.0, 1.0, 1.0, 1.0)
            CGContextFillRect(ctx, rect)
            CGContextScaleCTM(ctx, targetW.toDouble() / pageW, targetH.toDouble() / pageH)
            CGContextTranslateCTM(ctx, 0.0, 0.0)
            CGContextDrawPDFPage(ctx, pageRef)
        }
        return out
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
        if (pages.isEmpty() || pageWidthPt <= 0.0 || pageHeightPt <= 0.0) return false
        val bounds = CGRectMake(0.0, 0.0, pageWidthPt, pageHeightPt)
        val format = UIGraphicsPDFRendererFormat()
        val renderer = UIGraphicsPDFRenderer(bounds = bounds, format = format)
        val url = NSURL.fileURLWithPath(outputPath)
        return renderer.writePDFToURL(url, withActions = { ctx ->
            for (img in pages) {
                ctx?.beginPage()
                img.drawInRect(bounds)
            }
        }, error = null)
    }
}
