import PDFKit
import UIKit
import XCTest

final class NotebookTests: XCTestCase {
    private var root: URL!

    override func setUpWithError() throws {
        root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
    }

    override func tearDownWithError() throws {
        try? FileManager.default.removeItem(at: root)
    }

    private func readJson(_ url: URL) throws -> NSDictionary {
        try XCTUnwrap(JSONSerialization.jsonObject(with: Data(contentsOf: url)) as? NSDictionary)
    }

    /// Feuillet fabriqué comme l'écrit Android, avec des clés qu'iOS ne connaît pas.
    func testUnknownMetaKeysSurviveEveryRewrite() throws {
        let repo = NotebookRepository(rootURL: root)
        let dir = repo.carnetsRootURL.appendingPathComponent("carnet-defaut/feuillet-android", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        let foreign: [String: Any] = [
            "physicalPaper": ["widthMm": 210.0, "heightMm": 297.0, "dpi": 150] as [String: Any],
            "parentId": "feuillet-origine",
            "forkStep": 12,
            "branchName": "essai / encre",
            "lockedLayers": [2, 3],
            "layerFolders": [["id": 1, "name": "Décor", "layers": [2], "hidden": false] as [String: Any]],
            "animationMode": true,
            "animationHolds": ["2": 3],
            "paperGrain": 0.35,
            "clePlusTard": NSNull(),
        ]
        var meta: [String: Any] = [
            "id": "feuillet-android", "title": "Avant", "paperColorArgb": -526610, "gridType": 1,
            "widthPx": 1240, "heightPx": 1754, "createdAtMs": 1_000, "updatedAtMs": 1_000,
        ]
        meta.merge(foreign) { old, _ in old }
        let url = dir.appendingPathComponent("meta.json")
        try JSONSerialization.data(withJSONObject: meta).write(to: url)

        let before = try readJson(url)

        repo.touchFeuillet(id: "feuillet-android")
        XCTAssertTrue(repo.renameFeuillet(id: "feuillet-android", newTitle: "Après"))
        XCTAssertTrue(repo.updateFeuilletSize(id: "feuillet-android", widthPx: 1200, heightPx: 1700))

        let written = try readJson(url)
        for key in foreign.keys {
            XCTAssertNotNil(written[key], key)
            XCTAssertEqual(written[key] as? NSObject, before[key] as? NSObject, key)
        }
        XCTAssertEqual(written["title"] as? String, "Après")
        XCTAssertEqual(written["widthPx"] as? Int, 1200)
        XCTAssertEqual(written["paperColorArgb"] as? Int, -526610)
        XCTAssertEqual(written["gridType"] as? Int, 1)
        XCTAssertEqual(written["createdAtMs"] as? Int, 1_000)
    }

    func testUnreadableMetaIsNotOverwritten() throws {
        let repo = NotebookRepository(rootURL: root)
        let dir = repo.carnetsRootURL.appendingPathComponent("carnet-defaut/feuillet-abime", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        let url = dir.appendingPathComponent("meta.json")
        try Data("{\"title\":".utf8).write(to: url)

        repo.touchFeuillet(id: "feuillet-abime")

        XCTAssertEqual(try String(contentsOf: url), "{\"title\":")
    }

    private func makeFile(_ folder: URL) throws -> URL {
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let url = folder.appendingPathComponent("dessin.png")
        try Data("fabriqué".utf8).write(to: url)
        return url
    }

    /// Un dossier de l'utilisateur nommé « Inbox » n'est pas celui de l'appli.
    func testUserInboxFolderIsNeverDeleted() throws {
        let documents = root.appendingPathComponent("Documents", isDirectory: true)
        for folder in [root.appendingPathComponent("Ailleurs/Inbox"), documents.appendingPathComponent("Projet/Inbox")] {
            let original = try makeFile(folder)
            let received = try ReceivedFile(original, documents: documents)
            received.finish(imported: true)
            XCTAssertTrue(FileManager.default.fileExists(atPath: original.path), folder.path)
            XCTAssertFalse(FileManager.default.fileExists(atPath: received.copy.path))
        }
    }

    func testAppInboxIsClearedOnlyAfterSuccess() throws {
        let documents = root.appendingPathComponent("Documents", isDirectory: true)
        let original = try makeFile(documents.appendingPathComponent("Inbox"))

        let refused = try ReceivedFile(original, documents: documents)
        XCTAssertTrue(FileManager.default.fileExists(atPath: refused.copy.path))
        refused.finish(imported: false)
        XCTAssertTrue(FileManager.default.fileExists(atPath: original.path))
        XCTAssertFalse(FileManager.default.fileExists(atPath: refused.copy.path))

        try ReceivedFile(original, documents: documents).finish(imported: true)
        XCTAssertFalse(FileManager.default.fileExists(atPath: original.path))
    }

    /// Chaîne complète d'un fichier reçu : une insertion refusée par le moteur garde l'original et ne laisse rien.
    func testFailedInsertionKeepsReceivedFileAndLeavesNoSheet() throws {
        let documents = root.appendingPathComponent("Documents", isDirectory: true)
        let original = try makeFile(documents.appendingPathComponent("Inbox"))
        let repo = NotebookRepository(rootURL: root)
        let count = repo.listFeuillets().count

        let received = try ReceivedFile(original, documents: documents)
        // Tampon trop court pour la taille annoncée : l'insertion échoue.
        let refused = HeadlessSheet.createSheet(in: repo, title: "reçu", image: (64, 64, [0, 0, 0, 255]))
        received.finish(imported: refused != nil)

        XCTAssertNil(refused)
        XCTAssertEqual(repo.listFeuillets().count, count)
        XCTAssertTrue(FileManager.default.fileExists(atPath: original.path))

        let retry = try ReceivedFile(original, documents: documents)
        let created = HeadlessSheet.createSheet(
            in: repo, title: "reçu", image: (64, 64, [UInt8](repeating: 255, count: 64 * 64 * 4))
        )
        retry.finish(imported: created != nil)

        XCTAssertNotNil(created)
        XCTAssertEqual(repo.listFeuillets().count, count + 1)
        XCTAssertFalse(FileManager.default.fileExists(atPath: original.path))
    }

    func testOversizedPdfPageIsRefused() {
        XCTAssertEqual(PdfPages.dpi(widthPt: 595, heightPt: 842), 200)
        XCTAssertEqual(PdfPages.dpi(widthPt: 221_184, heightPt: 100), 1)
        XCTAssertNil(PdfPages.dpi(widthPt: 221_185, heightPt: 100))
        XCTAssertNil(PdfPages.dpi(widthPt: 100, heightPt: 288_000))
    }

    func testAbsurdCanvasSizeFallsBackToDefault() throws {
        let repo = NotebookRepository(rootURL: root)
        let dir = repo.carnetsRootURL.appendingPathComponent("carnet-defaut/feuillet-enorme", isDirectory: true)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        try Data("{\"id\":\"feuillet-enorme\",\"widthPx\":2147483648,\"heightPx\":-4}".utf8)
            .write(to: dir.appendingPathComponent("meta.json"))

        let sheet = try XCTUnwrap(repo.findFeuillet(id: "feuillet-enorme"))

        XCTAssertEqual(sheet.widthPx, 2048)
        XCTAssertEqual(sheet.heightPx, 2048)
    }

    /// Page plafonnée par la taille : les pixels redonnent exactement le format papier.
    func testCappedPdfPageKeepsItsPaperFormat() throws {
        let source = root.appendingPathComponent("grand.pdf")
        try UIGraphicsPDFRenderer(bounds: CGRect(x: 0, y: 0, width: 864, height: 1296)).writePDF(to: source) {
            $0.beginPage()
        }
        let page = try XCTUnwrap(PdfPages.render(try XCTUnwrap(PDFDocument(url: source)), pageIndex: 0))
        XCTAssertEqual(page.dpi, 170)
        XCTAssertEqual(page.width, 2040)
        XCTAssertEqual(page.height, 3060)
        XCTAssertNotNil(page.paper)
    }

    /// Deux pages : import en feuillets sans écran, puis export en un PDF au format papier d'origine.
    func testPdfPagesBecomeSheetsAndBack() throws {
        let source = root.appendingPathComponent("source.pdf")
        let a4 = CGRect(x: 0, y: 0, width: 595, height: 842)
        try UIGraphicsPDFRenderer(bounds: a4).writePDF(to: source) { ctx in
            for _ in 0..<2 {
                ctx.beginPage()
                UIColor.black.setFill()
                ctx.fill(CGRect(x: 50, y: 50, width: 200, height: 100))
            }
        }
        let document = try XCTUnwrap(PDFDocument(url: source))
        let repo = NotebookRepository(rootURL: root)
        var sources: [PdfPages.Source] = []
        for index in 0..<document.pageCount {
            let page = try XCTUnwrap(PdfPages.render(document, pageIndex: index))
            XCTAssertEqual(page.width, 1653)
            let sheet = try XCTUnwrap(repo.createFeuillet(
                title: "p. \(index + 1)", widthPx: page.width, heightPx: page.height,
                physicalPaper: page.paper
            ))
            XCTAssertTrue(HeadlessSheet.importImage(
                dir: sheet.dirURL.path, rgba: page.rgba, width: page.width, height: page.height
            ))
            let png = root.appendingPathComponent("p\(index).png").path
            XCTAssertTrue(HeadlessSheet.exportPng(
                dir: sheet.dirURL.path, width: sheet.widthPx, height: sheet.heightPx, to: png
            ))
            let image = try XCTUnwrap(UIImage(contentsOfFile: png)?.cgImage)
            XCTAssertEqual(image.width, page.width)
            XCTAssertEqual(image.height, page.height)
            sources.append(PdfPages.Source(pngPath: png, paperMm: sheet.physicalPaperMm))
        }

        let output = root.appendingPathComponent("sortie.pdf")
        XCTAssertTrue(PdfPages.write(sources, to: output))
        let written = try XCTUnwrap(PDFDocument(url: output))
        XCTAssertEqual(written.pageCount, 2)
        let box = try XCTUnwrap(written.page(at: 1)).bounds(for: .mediaBox)
        XCTAssertEqual(box.width, 595, accuracy: 1)
        XCTAssertEqual(box.height, 842, accuracy: 1)

        // Le rectangle noir est toujours en haut à gauche après l'aller-retour.
        let back = try XCTUnwrap(PdfPages.render(written, pageIndex: 0))
        func red(_ x: Int, _ y: Int) -> UInt8 {
            back.rgba[(y * back.width + x) * 4]
        }
        XCTAssertLessThan(red(back.width / 5, back.height * 100 / 842), 40)
        XCTAssertGreaterThan(red(back.width / 5, back.height * 700 / 842), 215)
    }
}
