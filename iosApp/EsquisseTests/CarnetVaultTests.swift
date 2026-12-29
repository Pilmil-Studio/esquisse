import XCTest

final class CarnetVaultTests: XCTestCase {
    private var root: URL!
    /// Coffre fabriqué avec le JDK selon le format d'Android (PBKDF2 100 000 itérations, contenu fictif).
    private let androidContainer = "UElMTUlMAQABAgMEBQYHCAkKCwwNDg8AAYagZGVmZ2hpamtsbW5vc6L6KT6mI9NA6WqcAbwIDIvKyzWnC57CCCDM3IV0JvCHNqhDc4P0jfRfz/jlhFmOL1VNRqJO7SXXWZi0ZkMQuVGG0UVkzlRKQ3lm5tN6jvbL7P3PzCFQ3jc0G0XlizCsCBBV79J8NJncks4PJyy9ymz2z2cz3EZymSVfYIzRSAkQDa/jfZTrO3OV0xUThtJDUUEQfXZnltR5sU2j0eV161MZGRLWBVzgnyVNmeAgr9zM+QNxz1l7GRUgo70FkTHA2taKEf411YbhmrQiomgdLbEHvOcmwEs="

    override func setUpWithError() throws {
        root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
    }

    override func tearDownWithError() throws {
        try? FileManager.default.removeItem(at: root)
    }

    func testRestoresAContainerWrittenTheAndroidWay() throws {
        let data = try XCTUnwrap(Data(base64Encoded: androidContainer))
        let id = try CarnetVault.restore(data, passphrase: "phrase secrète", into: root, suffix: "restauré")
        let dir = root.appendingPathComponent(id)
        XCTAssertEqual(
            try String(contentsOf: dir.appendingPathComponent("feuillet-essai/state.bin"), encoding: .utf8),
            "dessin fabriqué"
        )
        let meta = try XCTUnwrap(
            JSONSerialization.jsonObject(with: Data(contentsOf: dir.appendingPathComponent("meta.json"))) as? [String: Any]
        )
        XCTAssertEqual(meta["title"] as? String, "Carnet d'essai (restauré)")
    }

    func testRoundTripAndErrors() throws {
        let source = root.appendingPathComponent("carnet-source", isDirectory: true)
        let sheet = source.appendingPathComponent("feuillet-a", isDirectory: true)
        try FileManager.default.createDirectory(
            at: sheet.appendingPathComponent("assets/imports"), withIntermediateDirectories: true
        )
        try Data("etat".utf8).write(to: sheet.appendingPathComponent("state.bin"))
        try Data("image".utf8).write(to: sheet.appendingPathComponent("assets/imports/1.png"))
        try Data("secret".utf8).write(to: sheet.appendingPathComponent("inconnu.txt"))

        XCTAssertThrowsError(try CarnetVault.export(carnetDir: source, passphrase: "court")) {
            XCTAssertEqual($0 as? CarnetVaultError, .shortPassphrase)
        }
        let container = try CarnetVault.export(carnetDir: source, passphrase: "assez longue", iterations: 1_000)
        XCTAssertThrowsError(try CarnetVault.restore(container, passphrase: "autre phrase", into: root, suffix: "r")) {
            XCTAssertEqual($0 as? CarnetVaultError, .wrongPassphrase)
        }
        XCTAssertThrowsError(try CarnetVault.restore(Data("rien".utf8), passphrase: "assez longue", into: root, suffix: "r")) {
            XCTAssertEqual($0 as? CarnetVaultError, .corrupted)
        }
        // Original retiré : un identifiant encore présent serait réattribué.
        try FileManager.default.removeItem(at: source)
        let id = try CarnetVault.restore(container, passphrase: "assez longue", into: root, suffix: "r")
        let restored = root.appendingPathComponent(id).appendingPathComponent("feuillet-a")
        XCTAssertEqual(try Data(contentsOf: restored.appendingPathComponent("assets/imports/1.png")), Data("image".utf8))
        XCTAssertFalse(FileManager.default.fileExists(atPath: restored.appendingPathComponent("inconnu.txt").path))
    }

    func testRestoredSheetsNeverShareAnIdWithPresentOnes() throws {
        let repo = NotebookRepository(rootURL: root)
        let original = try XCTUnwrap(repo.createFeuillet(title: "Original", widthPx: 64, heightPx: 64))
        let variant = try XCTUnwrap(repo.createVariant(of: original.id, step: 0, name: "Variante") { _ in true })
        let board = original.dirURL.appendingPathComponent("variant-board.json")
        try Data(#"[{"id":"\#(variant.id)","note":""}]"#.utf8).write(to: board)
        let carnet = original.dirURL.deletingLastPathComponent()
        let container = try CarnetVault.export(carnetDir: carnet, passphrase: "assez longue", iterations: 1_000)
        XCTAssertTrue(repo.renameFeuillet(id: original.id, newTitle: "Modifié"))

        let restoredId = try CarnetVault.restore(
            container, passphrase: "assez longue", into: repo.carnetsRootURL, suffix: "r"
        )
        let sheets = repo.listFeuillets()
        XCTAssertEqual(Set(sheets.map(\.id)).count, sheets.count, "aucun identifiant en double")
        let restored = repo.feuillets(carnetId: restoredId)
        let copy = try XCTUnwrap(restored.first { $0.title == "Original" })
        let copiedVariant = try XCTUnwrap(restored.first { $0.title == "Original · Variante" })
        XCTAssertNotEqual(copy.id, original.id)
        XCTAssertEqual(repo.metaValues(feuilletId: copiedVariant.id)["parentId"] as? String, copy.id)
        let copiedBoard = try String(contentsOf: copy.dirURL.appendingPathComponent("variant-board.json"), encoding: .utf8)
        XCTAssertTrue(copiedBoard.contains(copiedVariant.id))
        XCTAssertFalse(copiedBoard.contains(variant.id))

        XCTAssertTrue(repo.deleteFeuillet(id: copy.id))
        XCTAssertEqual(repo.findFeuillet(id: original.id)?.title, "Modifié")
    }

    func testOutOfRangeGridInRestoredMetadataFallsBackToNone() throws {
        let repo = NotebookRepository(rootURL: root)
        let sheet = try XCTUnwrap(repo.createFeuillet(title: "Grille", widthPx: 64, heightPx: 64))
        for value in [Int64(Int32.max) + 1, -1, 5] {
            repo.setMetaValues(feuilletId: sheet.id, ["gridType": value])
            XCTAssertEqual(repo.findFeuillet(id: sheet.id)?.gridType, 0)
            XCTAssertEqual(PaperSettings(meta: repo.metaValues(feuilletId: sheet.id)).gridType, 0)
        }
    }

    func testPathsOutsideTheWhitelistAreRefused() {
        for path in ["../x/state.bin", "/etc/passwd", "a/../state.bin", "a/inconnu", "a/.cache", "a/proof_receipts/k.pem"] {
            XCTAssertFalse(CarnetVault.isAllowed(path), path)
        }
        for path in ["a/state.bin", "a/assets/fonts/sans.ttf", "a/named-selections/.x.sel", "export-recipes.json"] {
            XCTAssertTrue(CarnetVault.isAllowed(path), path)
        }
    }
}
