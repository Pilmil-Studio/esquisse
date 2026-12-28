import CoreGraphics
import PDFKit
import UIKit

/// Page PDF rendue pour devenir un feuillet : pixels et format papier d'origine.
struct PdfPageImage {
    let width: Int
    let height: Int
    let rgba: [UInt8]
    let widthMm: Double
    let heightMm: Double
    let dpi: Int

    /// Format papier à enregistrer, seulement s'il redonne exactement les pixels (règle d'Android).
    var paper: (widthMm: Double, heightMm: Double, dpi: Int)? {
        let matches = Int((widthMm * Double(dpi) / 25.4).rounded()) == width
            && Int((heightMm * Double(dpi) / 25.4).rounded()) == height
        return matches ? (widthMm, heightMm, dpi) : nil
    }
}

/// Lecture et écriture PDF page par page : une seule page en mémoire à la fois.
enum PdfPages {
    static let maxImportedPages = 100
    static let importDpi: CGFloat = 200
    static let maxImportSide: CGFloat = 3072

    /// Résolution entière qui tient dans le plafond ; `nil` si la page dépasse le plafond même à 1 dpi.
    static func dpi(widthPt: CGFloat, heightPt: CGFloat) -> Int? {
        let longest = max(widthPt, heightPt)
        guard widthPt > 0, heightPt > 0, longest.isFinite else { return nil }
        let dpi = min(importDpi, maxImportSide * 72 / longest).rounded(.down)
        return dpi >= 1 ? Int(dpi) : nil
    }

    static func render(_ document: PDFDocument, pageIndex: Int) -> PdfPageImage? {
        guard let page = document.page(at: pageIndex) else { return nil }
        let box = page.bounds(for: .cropBox)
        let sideways = page.rotation % 180 != 0
        let widthPt = sideways ? box.height : box.width
        let heightPt = sideways ? box.width : box.height
        // Résolution entière d'abord, puis les pixels : les deux restent cohérents avec le format papier.
        guard let dpi = dpi(widthPt: widthPt, heightPt: heightPt) else { return nil }
        let widthMm = Double(widthPt) * 25.4 / 72
        let heightMm = Double(heightPt) * 25.4 / 72
        let w = max(64, Int((widthMm * Double(dpi) / 25.4).rounded()))
        let h = max(64, Int((heightMm * Double(dpi) / 25.4).rounded()))
        var rgba = [UInt8](repeating: 0, count: w * h * 4)
        let ok: Bool = rgba.withUnsafeMutableBytes { raw in
            guard let ctx = CGContext(
                data: raw.baseAddress,
                width: w,
                height: h,
                bitsPerComponent: 8,
                bytesPerRow: w * 4,
                space: CGColorSpaceCreateDeviceRGB(),
                bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
            ) else {
                return false
            }
            ctx.setFillColor(red: 1, green: 1, blue: 1, alpha: 1)
            ctx.fill(CGRect(x: 0, y: 0, width: w, height: h))
            ctx.scaleBy(x: CGFloat(w) / widthPt, y: CGFloat(h) / heightPt)
            page.draw(with: .cropBox, to: ctx)
            return true
        }
        guard ok else { return nil }
        return PdfPageImage(
            width: w,
            height: h,
            rgba: rgba,
            widthMm: widthMm,
            heightMm: heightMm,
            dpi: dpi
        )
    }

    /// Taille de page en points : le format papier du feuillet s'il est connu, sinon un point par pixel.
    static func pageSize(pixelWidth: Int, pixelHeight: Int, paperMm: (width: Double, height: Double)?) -> CGSize {
        guard let mm = paperMm else { return CGSize(width: pixelWidth, height: pixelHeight) }
        return CGSize(width: mm.width * 72 / 25.4, height: mm.height * 72 / 25.4)
    }

    struct Source {
        let pngPath: String
        let paperMm: (width: Double, height: Double)?
    }

    /// Une page par image, à sa résolution complète.
    static func write(_ sources: [Source], to url: URL) -> Bool {
        guard !sources.isEmpty else { return false }
        let renderer = UIGraphicsPDFRenderer(bounds: CGRect(x: 0, y: 0, width: 595, height: 842))
        var complete = true
        do {
            try renderer.writePDF(to: url) { ctx in
                for source in sources {
                    autoreleasepool {
                        guard let image = UIImage(contentsOfFile: source.pngPath), let cg = image.cgImage else {
                            complete = false
                            return
                        }
                        let size = pageSize(pixelWidth: cg.width, pixelHeight: cg.height, paperMm: source.paperMm)
                        let bounds = CGRect(origin: .zero, size: size)
                        ctx.beginPage(withBounds: bounds, pageInfo: [:])
                        image.draw(in: bounds)
                    }
                }
            }
        } catch {
            return false
        }
        return complete
    }
}
