import AVFoundation
import CoreGraphics
import CoreVideo
import Foundation
import PDFKit
import UIKit
import UniformTypeIdentifiers

/// Métadonnées d'un feuillet compatible avec le format `meta.json` Android (`LibraryRepository`).
struct IosFeuilletMeta {
    let id: String
    let carnetId: String
    var title: String
    var paperColorArgb: Int64
    var gridType: Int
    var widthPx: Int
    var heightPx: Int
    let createdAtMs: Int64
    var updatedAtMs: Int64
    let dirURL: URL
}

/// Gestionnaire hors ligne des carnets et feuillets sous `<Documents>/carnets/<carnet>/<feuillet>/`.
final class NotebookRepository {
    private let fileManager = FileManager.default
    let carnetsRootURL: URL

    init(rootURL: URL? = nil) {
        let base = rootURL ?? fileManager.urls(for: .documentDirectory, in: .userDomainMask).first!
        self.carnetsRootURL = base.appendingPathComponent("carnets", isDirectory: true)
        try? fileManager.createDirectory(at: carnetsRootURL, withIntermediateDirectories: true)
        ensureDefaultNotebook()
    }

    private func nowMs() -> Int64 {
        Int64((Date().timeIntervalSince1970 * 1000.0).rounded())
    }

    private func ensureDefaultNotebook() {
        let defaultCarnet = carnetsRootURL.appendingPathComponent("carnet-defaut", isDirectory: true)
        if !fileManager.fileExists(atPath: defaultCarnet.path) {
            try? fileManager.createDirectory(at: defaultCarnet, withIntermediateDirectories: true)
            let now = nowMs()
            let carnetMeta: [String: Any] = [
                "id": "carnet-defaut",
                "title": "Mon carnet",
                "coverColorArgb": 0xFFD9CDBA,
                "createdAtMs": now,
                "updatedAtMs": now,
            ]
            writeJson(carnetMeta, to: defaultCarnet.appendingPathComponent("meta.json"))
        }
        if listFeuillets().isEmpty {
            _ = createFeuillet(carnetId: "carnet-defaut", title: "Feuillet 1", widthPx: 2048, heightPx: 2048)
        }
    }

    func listFeuillets() -> [IosFeuilletMeta] {
        guard let carnetDirs = try? fileManager.contentsOfDirectory(
            at: carnetsRootURL,
            includingPropertiesForKeys: [.isDirectoryKey],
            options: [.skipsHiddenFiles]
        ) else {
            return []
        }

        var result: [IosFeuilletMeta] = []
        for carnetDir in carnetDirs {
            guard (try? carnetDir.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true else { continue }
            let carnetId = carnetDir.lastPathComponent
            guard let sheetDirs = try? fileManager.contentsOfDirectory(
                at: carnetDir,
                includingPropertiesForKeys: [.isDirectoryKey],
                options: [.skipsHiddenFiles]
            ) else {
                continue
            }
            for sheetDir in sheetDirs {
                guard (try? sheetDir.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true else { continue }
                result.append(readFeuilletMeta(dirURL: sheetDir, carnetId: carnetId))
            }
        }
        return result.sorted { $0.updatedAtMs > $1.updatedAtMs }
    }

    func findFeuillet(id: String) -> IosFeuilletMeta? {
        listFeuillets().first { $0.id == id }
    }

    func createFeuillet(
        carnetId: String = "carnet-defaut",
        title: String,
        widthPx: Int = 2048,
        heightPx: Int = 2048
    ) -> IosFeuilletMeta? {
        let carnetDir = carnetsRootURL.appendingPathComponent(carnetId, isDirectory: true)
        try? fileManager.createDirectory(at: carnetDir, withIntermediateDirectories: true)

        let id = "feuillet-\(UUID().uuidString.prefix(8).lowercased())"
        let dirURL = carnetDir.appendingPathComponent(id, isDirectory: true)
        do {
            try fileManager.createDirectory(at: dirURL, withIntermediateDirectories: true)
        } catch {
            return nil
        }

        let now = nowMs()
        let meta = IosFeuilletMeta(
            id: id,
            carnetId: carnetId,
            title: title.isEmpty ? "Feuillet" : title,
            paperColorArgb: 0xFFF7F4EE,
            gridType: 0,
            widthPx: max(64, widthPx),
            heightPx: max(64, heightPx),
            createdAtMs: now,
            updatedAtMs: now,
            dirURL: dirURL
        )
        writeFeuilletMeta(meta)
        return meta
    }

    @discardableResult
    func renameFeuillet(id: String, newTitle: String) -> Bool {
        let trimmed = newTitle.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !trimmed.isEmpty, var meta = findFeuillet(id: id) else { return false }
        meta.title = trimmed
        meta.updatedAtMs = nowMs()
        writeFeuilletMeta(meta)
        return true
    }

    @discardableResult
    func deleteFeuillet(id: String) -> Bool {
        guard let meta = findFeuillet(id: id) else { return false }
        do {
            try fileManager.removeItem(at: meta.dirURL)
            if listFeuillets().isEmpty {
                _ = createFeuillet(carnetId: "carnet-defaut", title: "Feuillet 1", widthPx: 2048, heightPx: 2048)
            }
            return true
        } catch {
            return false
        }
    }

    func touchFeuillet(id: String) {
        guard var meta = findFeuillet(id: id) else { return }
        meta.updatedAtMs = nowMs()
        writeFeuilletMeta(meta)
    }

    /// Aligne `meta.json` sur la taille réelle de la toile ; vrai si elle a changé.
    @discardableResult
    func updateFeuilletSize(id: String, widthPx: Int, heightPx: Int) -> Bool {
        guard var meta = findFeuillet(id: id), meta.widthPx != widthPx || meta.heightPx != heightPx else { return false }
        meta.widthPx = widthPx
        meta.heightPx = heightPx
        writeFeuilletMeta(meta)
        return true
    }

    private func readFeuilletMeta(dirURL: URL, carnetId: String) -> IosFeuilletMeta {
        let id = dirURL.lastPathComponent
        let metaURL = dirURL.appendingPathComponent("meta.json")
        let fallbackNow = nowMs()
        guard let data = try? Data(contentsOf: metaURL),
              let dict = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any] else {
            return IosFeuilletMeta(
                id: id,
                carnetId: carnetId,
                title: id,
                paperColorArgb: 0xFFF7F4EE,
                gridType: 0,
                widthPx: 2048,
                heightPx: 2048,
                createdAtMs: fallbackNow,
                updatedAtMs: fallbackNow,
                dirURL: dirURL
            )
        }

        return IosFeuilletMeta(
            id: (dict["id"] as? String) ?? id,
            carnetId: carnetId,
            title: (dict["title"] as? String) ?? id,
            paperColorArgb: (dict["paperColorArgb"] as? NSNumber)?.int64Value ?? 0xFFF7F4EE,
            gridType: (dict["gridType"] as? NSNumber)?.intValue ?? 0,
            widthPx: (dict["widthPx"] as? NSNumber)?.intValue ?? 2048,
            heightPx: (dict["heightPx"] as? NSNumber)?.intValue ?? 2048,
            createdAtMs: (dict["createdAtMs"] as? NSNumber)?.int64Value ?? fallbackNow,
            updatedAtMs: (dict["updatedAtMs"] as? NSNumber)?.int64Value ?? fallbackNow,
            dirURL: dirURL
        )
    }

    private func writeFeuilletMeta(_ meta: IosFeuilletMeta) {
        let dict: [String: Any] = [
            "id": meta.id,
            "title": meta.title,
            "paperColorArgb": meta.paperColorArgb,
            "gridType": meta.gridType,
            "widthPx": meta.widthPx,
            "heightPx": meta.heightPx,
            "createdAtMs": meta.createdAtMs,
            "updatedAtMs": meta.updatedAtMs,
        ]
        writeJson(dict, to: meta.dirURL.appendingPathComponent("meta.json"))
    }

    private func writeJson(_ dict: [String: Any], to url: URL) {
        guard let data = try? JSONSerialization.data(withJSONObject: dict, options: [.prettyPrinted, .sortedKeys]) else {
            return
        }
        try? data.write(to: url, options: .atomic)
    }
}

/// Utilitaires de plateforme iOS / iPadOS hors ligne : stockage local, sélecteur de documents,
/// feuille de partage iPad, import/export PDF et encodage timelapse MP4.
enum PlatformIos {
    static let sharedNotebook = NotebookRepository()
    private static var activePickerDelegate: DocumentPickerBridge?

    static func defaultDocumentDirectory() -> String {
        if let first = sharedNotebook.listFeuillets().first {
            return first.dirURL.path
        }
        let docs = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first!
        let dir = docs.appendingPathComponent("carnets/carnet-defaut/feuillet-1", isDirectory: true)
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        return dir.path
    }

    static func temporaryExportURL(fileName: String) -> URL {
        FileManager.default.temporaryDirectory.appendingPathComponent(fileName)
    }

    // MARK: - UIDocumentPickerViewController (ORA, PSD, ABR, PDF, PNG, JPG)

    static func supportedImportTypes() -> [UTType] {
        var types: [UTType] = [.png, .jpeg, .pdf]
        for ext in ["ora", "psd", "abr"] {
            if let custom = UTType(filenameExtension: ext) {
                types.append(custom)
            }
        }
        return types
    }

    static func presentImportPicker(from presenter: UIViewController?, completion: @escaping (URL?) -> Void) {
        guard let host = presenter ?? topMostViewController() else {
            completion(nil)
            return
        }
        let picker = UIDocumentPickerViewController(forOpeningContentTypes: supportedImportTypes(), asCopy: true)
        picker.allowsMultipleSelection = false
        let bridge = DocumentPickerBridge { url in
            activePickerDelegate = nil
            completion(url)
        }
        activePickerDelegate = bridge
        picker.delegate = bridge
        host.present(picker, animated: true)
    }

    // MARK: - UIActivityViewController (Export / Partage)

    static func presentShareSheet(url: URL, from presenter: UIViewController? = nil) {
        guard let host = presenter ?? topMostViewController() else { return }
        let activity = UIActivityViewController(activityItems: [url], applicationActivities: nil)
        if let popover = activity.popoverPresentationController {
            popover.sourceView = host.view
            popover.sourceRect = CGRect(
                x: host.view.bounds.midX,
                y: 80,
                width: 1,
                height: 1
            )
        }
        host.present(activity, animated: true)
    }

    static func topMostViewController() -> UIViewController? {
        let scenes = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }
        let root = scenes.flatMap(\.windows).first(where: \.isKeyWindow)?.rootViewController
        var current = root
        while let presented = current?.presentedViewController {
            current = presented
        }
        return current
    }

    // MARK: - PDFKit (Import & Export multi-pages avec libération explicite)

    static func renderPdfFirstPageRgba(url: URL, maxSide: Int = 2048) -> (width: Int, height: Int, rgba: [UInt8])? {
        guard let doc = PDFDocument(url: url), doc.pageCount > 0, let page = doc.page(at: 0) else {
            return nil
        }
        let mediaBox = page.bounds(for: .mediaBox)
        guard mediaBox.width > 0, mediaBox.height > 0 else { return nil }
        let scale = min(1.0, CGFloat(maxSide) / max(mediaBox.width, mediaBox.height))
        let w = max(1, Int((mediaBox.width * scale).rounded()))
        let h = max(1, Int((mediaBox.height * scale).rounded()))
        var rgba = [UInt8](repeating: 0, count: w * h * 4)

        let ok: Bool = rgba.withUnsafeMutableBytes { raw in
            guard let ptr = raw.baseAddress else { return false }
            let cs = CGColorSpaceCreateDeviceRGB()
            guard let ctx = CGContext(
                data: ptr,
                width: w,
                height: h,
                bitsPerComponent: 8,
                bytesPerRow: w * 4,
                space: cs,
                bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
            ) else {
                return false
            }
            ctx.setFillColor(red: 1, green: 1, blue: 1, alpha: 1)
            ctx.fill(CGRect(x: 0, y: 0, width: w, height: h))
            ctx.saveGState()
            ctx.scaleBy(x: CGFloat(w) / mediaBox.width, y: CGFloat(h) / mediaBox.height)
            ctx.translateBy(x: -mediaBox.origin.x, y: -mediaBox.origin.y)
            if let pageRef = page.pageRef {
                ctx.drawPDFPage(pageRef)
            }
            ctx.restoreGState()
            return true
        }
        return ok ? (w, h, rgba) : nil
    }

    static func exportRgbaPagesToPdf(outputURL: URL, pages: [(width: Int, height: Int, rgba: [UInt8])]) -> Bool {
        guard let first = pages.first, first.width > 0, first.height > 0 else { return false }
        let bounds = CGRect(x: 0, y: 0, width: first.width, height: first.height)
        let renderer = UIGraphicsPDFRenderer(bounds: bounds)
        do {
            try renderer.writePDF(to: outputURL) { ctx in
                for page in pages {
                    autoreleasepool {
                        guard let image = uiImageFromRgba(page.rgba, width: page.width, height: page.height) else {
                            return
                        }
                        ctx.beginPage(withBounds: CGRect(x: 0, y: 0, width: page.width, height: page.height), pageInfo: [:])
                        image.draw(in: CGRect(x: 0, y: 0, width: page.width, height: page.height))
                    }
                }
            }
            return true
        } catch {
            return false
        }
    }

    // MARK: - Conversion RGBA8 <-> UIImage

    static func uiImageFromRgba(_ rgba: [UInt8], width: Int, height: Int) -> UIImage? {
        guard width > 0, height > 0, rgba.count >= width * height * 4 else { return nil }
        let data = Data(rgba.prefix(width * height * 4))
        guard let provider = CGDataProvider(data: data as CFData) else { return nil }
        let cs = CGColorSpaceCreateDeviceRGB()
        guard let cg = CGImage(
            width: width,
            height: height,
            bitsPerComponent: 8,
            bitsPerPixel: 32,
            bytesPerRow: width * 4,
            space: cs,
            bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.last.rawValue),
            provider: provider,
            decode: nil,
            shouldInterpolate: true,
            intent: .defaultIntent
        ) else {
            return nil
        }
        return UIImage(cgImage: cg)
    }

    static func decodeImageRgba(at url: URL, maxSide: Int = 4096) -> (width: Int, height: Int, rgba: [UInt8])? {
        guard let img = UIImage(contentsOfFile: url.path)?.cgImage else { return nil }
        let srcW = img.width
        let srcH = img.height
        guard srcW > 0, srcH > 0 else { return nil }
        let scale = min(1.0, Double(maxSide) / Double(max(srcW, srcH)))
        let w = max(1, Int((Double(srcW) * scale).rounded()))
        let h = max(1, Int((Double(srcH) * scale).rounded()))
        var rgba = [UInt8](repeating: 0, count: w * h * 4)
        let ok: Bool = rgba.withUnsafeMutableBytes { raw in
            guard let ptr = raw.baseAddress else { return false }
            let cs = CGColorSpaceCreateDeviceRGB()
            guard let ctx = CGContext(
                data: ptr,
                width: w,
                height: h,
                bitsPerComponent: 8,
                bytesPerRow: w * 4,
                space: cs,
                bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue
            ) else {
                return false
            }
            ctx.draw(img, in: CGRect(x: 0, y: 0, width: w, height: h))
            return true
        }
        return ok ? (w, h, rgba) : nil
    }

    // MARK: - AVFoundation Timelapse MP4 avec contre-pression

    static func exportTimelapseMp4(
        outputURL: URL,
        width: Int,
        height: Int,
        fps: Int = 24,
        nextRgbaFrame: @escaping () -> [UInt8]?,
        completion: @escaping (Bool) -> Void
    ) {
        guard width > 0, height > 0, fps > 0 else {
            completion(false)
            return
        }
        try? FileManager.default.removeItem(at: outputURL)
        guard let writer = try? AVAssetWriter(outputURL: outputURL, fileType: .mp4) else {
            completion(false)
            return
        }

        let settings: [String: Any] = [
            AVVideoCodecKey: AVVideoCodecType.h264,
            AVVideoWidthKey: width,
            AVVideoHeightKey: height,
        ]
        let input = AVAssetWriterInput(mediaType: .video, outputSettings: settings)
        input.expectsMediaDataInRealTime = false

        let pixelAttrs: [String: Any] = [
            kCVPixelBufferPixelFormatTypeKey as String: Int(kCVPixelFormatType_32BGRA),
            kCVPixelBufferWidthKey as String: width,
            kCVPixelBufferHeightKey as String: height,
        ]
        let adaptor = AVAssetWriterInputPixelBufferAdaptor(
            assetWriterInput: input,
            sourcePixelBufferAttributes: pixelAttrs
        )
        guard writer.canAdd(input) else {
            completion(false)
            return
        }
        writer.add(input)
        guard writer.startWriting() else {
            completion(false)
            return
        }
        writer.startSession(atSourceTime: CMTime(value: 0, timescale: CMTimeScale(fps)))

        let queue = DispatchQueue(label: "fr.esquisse.timelapse.export")
        var frameIndex: Int64 = 0
        var finished = false

        input.requestMediaDataWhenReady(on: queue) {
            while input.isReadyForMoreMediaData && !finished {
                autoreleasepool {
                    guard let rgba = nextRgbaFrame(), rgba.count >= width * height * 4 else {
                        finished = true
                        input.markAsFinished()
                        writer.finishWriting {
                            let ok = writer.status == .completed
                            DispatchQueue.main.async { completion(ok) }
                        }
                        return
                    }

                    var pixelBuffer: CVPixelBuffer?
                    let status: CVReturn
                    if let pool = adaptor.pixelBufferPool {
                        status = CVPixelBufferPoolCreatePixelBuffer(nil, pool, &pixelBuffer)
                    } else {
                        status = CVPixelBufferCreate(
                            nil,
                            width,
                            height,
                            kCVPixelFormatType_32BGRA,
                            nil,
                            &pixelBuffer
                        )
                    }
                    guard status == kCVReturnSuccess, let pb = pixelBuffer else {
                        finished = true
                        input.markAsFinished()
                        writer.cancelWriting()
                        DispatchQueue.main.async { completion(false) }
                        return
                    }

                    CVPixelBufferLockBaseAddress(pb, [])
                    if let base = CVPixelBufferGetBaseAddress(pb)?.assumingMemoryBound(to: UInt8.self) {
                        let bytesPerRow = CVPixelBufferGetBytesPerRow(pb)
                        for y in 0..<height {
                            let rowSrc = y * width * 4
                            let rowDst = base.advanced(by: y * bytesPerRow)
                            for x in 0..<width {
                                let s = rowSrc + x * 4
                                let d = x * 4
                                rowDst[d + 0] = rgba[s + 2]
                                rowDst[d + 1] = rgba[s + 1]
                                rowDst[d + 2] = rgba[s + 0]
                                rowDst[d + 3] = rgba[s + 3]
                            }
                        }
                    }
                    CVPixelBufferUnlockBaseAddress(pb, [])

                    let pts = CMTime(value: frameIndex, timescale: CMTimeScale(fps))
                    frameIndex += 1
                    if !adaptor.append(pb, withPresentationTime: pts) {
                        finished = true
                        input.markAsFinished()
                        writer.cancelWriting()
                        DispatchQueue.main.async { completion(false) }
                    }
                }
            }
        }
    }
}

private final class DocumentPickerBridge: NSObject, UIDocumentPickerDelegate {
    private let onPick: (URL?) -> Void

    init(onPick: @escaping (URL?) -> Void) {
        self.onPick = onPick
    }

    func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
        onPick(urls.first)
    }

    func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) {
        onPick(nil)
    }
}
