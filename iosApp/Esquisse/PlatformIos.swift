import AVFoundation
import CoreGraphics
import CoreVideo
import Foundation
import UIKit
import UniformTypeIdentifiers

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
