import XCTest

final class CarnetVaultTests: XCTestCase {
    private var root: URL!
    /// Coffre fabriqué avec le JDK selon le format d'Android (PBKDF2 100 000 itérations, contenu fictif).
    private let androidContainer = "UElMTUlMAQABAgMEBQYHCAkKCwwNDg8AAYagZGVmZ2hpamtsbW5vsA/a1Xg3w807U3k7yblzUbG83PZNvVMA+HsldchePUplz3oiDAXykBdhNl0eXMH/T65sU7oUQTCw+r0pWtVbzlgh0k2rcKKiDnut5YnBgAfuPzjbi7yaBysUHaVxRD90lLqvk5wkyA2hHOk6Hgn/5O04dfpkzqfv47NPruHfP3f0FSYVpMBi15jlSm9ceb7jEVo13v9me3c+m5nEJc4FfJ5mTUPAqJkFm7dFrszLGkstQQwbIb++sLEYisHDcp6SpZDcTnNqNnBdE1bbw1JAXPc1hgIF8Pdq1Q=="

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
        let id = try CarnetVault.restore(container, passphrase: "assez longue", into: root, suffix: "r")
        let restored = root.appendingPathComponent(id).appendingPathComponent("feuillet-a")
        XCTAssertEqual(try Data(contentsOf: restored.appendingPathComponent("assets/imports/1.png")), Data("image".utf8))
        XCTAssertFalse(FileManager.default.fileExists(atPath: restored.appendingPathComponent("inconnu.txt").path))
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
