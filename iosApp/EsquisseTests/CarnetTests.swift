import XCTest

final class CarnetTests: XCTestCase {
    private var root: URL!

    override func setUpWithError() throws {
        root = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
        try FileManager.default.createDirectory(at: root, withIntermediateDirectories: true)
    }

    override func tearDownWithError() throws {
        try? FileManager.default.removeItem(at: root)
    }

    func testCreateRenameDelete() throws {
        let repo = NotebookRepository(rootURL: root)
        XCTAssertEqual(repo.listCarnets().map(\.id), [NotebookRepository.defaultCarnetId])
        XCTAssertNil(repo.createCarnet(title: "  ", firstSheetTitle: "Feuillet 1"))
        let id = try XCTUnwrap(repo.createCarnet(title: "Voyage", firstSheetTitle: "Feuillet 1"))
        XCTAssertEqual(repo.feuillets(carnetId: id).map(\.title), ["Feuillet 1"])
        XCTAssertTrue(repo.renameCarnet(id: id, newTitle: "Atelier"))
        XCTAssertEqual(repo.listCarnets().first { $0.id == id }?.title, "Atelier")
        XCTAssertEqual(repo.listCarnets().first { $0.id == id }?.sheetCount, 1)
        XCTAssertFalse(repo.deleteCarnet(id: NotebookRepository.defaultCarnetId))
        XCTAssertFalse(repo.deleteCarnet(id: ".."))
        XCTAssertTrue(repo.deleteCarnet(id: id))
        XCTAssertEqual(repo.listCarnets().count, 1)
    }

    func testVariantKeepsMetaAndFollowsItsParent() throws {
        let repo = NotebookRepository(rootURL: root)
        let source = try XCTUnwrap(repo.createFeuillet(title: "Planche", widthPx: 800, heightPx: 600))
        XCTAssertTrue(repo.setMetaValues(feuilletId: source.id, ["paperGrain": 0.25]))

        XCTAssertNil(repo.createVariant(of: source.id, step: 1, name: "raté") { _ in false })
        let first = try XCTUnwrap(repo.createVariant(of: source.id, step: 3, name: "encre") { dir in
            (try? Data("doc".utf8).write(to: dir.appendingPathComponent("state.bin"))) != nil
        })
        XCTAssertEqual(first.title, "Planche · encre")
        XCTAssertEqual(first.widthPx, 800)
        let meta = repo.metaValues(feuilletId: first.id)
        XCTAssertEqual(meta["parentId"] as? String, source.id)
        XCTAssertEqual(meta["forkStep"] as? Int, 3)
        XCTAssertEqual(meta["paperGrain"] as? Double, 0.25)

        let second = try XCTUnwrap(repo.createVariant(of: first.id, step: 1, name: "") { _ in true })
        XCTAssertEqual(Set(repo.variantFamily(of: second.id).map(\.id)), [source.id, first.id, second.id])

        XCTAssertTrue(repo.deleteFeuillet(id: first.id))
        XCTAssertEqual(repo.metaValues(feuilletId: second.id)["parentId"] as? String, source.id)

        let leftovers = try FileManager.default.contentsOfDirectory(
            atPath: source.dirURL.deletingLastPathComponent().path
        ).filter { $0.hasPrefix(".brouillon") }
        XCTAssertEqual(leftovers, [])
    }
}

/// Les deux fichiers de chaînes portent les mêmes clés, et chaque clé écrite dans le code y est.
final class StringsTests: XCTestCase {
    private let sources = URL(fileURLWithPath: #filePath)
        .deletingLastPathComponent()
        .appendingPathComponent("../Esquisse")
        .standardizedFileURL

    private func table(_ language: String) throws -> [String: String] {
        let url = sources.appendingPathComponent("\(language).lproj/Localizable.strings")
        return try XCTUnwrap(NSDictionary(contentsOf: url) as? [String: String], language)
    }

    func testFrenchAndEnglishHaveTheSameKeys() throws {
        let french = try table("fr")
        let english = try table("en")
        XCTAssertEqual(Set(french.keys), Set(english.keys))
        XCTAssertFalse(french.values.contains { $0.isEmpty })
        XCTAssertFalse(english.values.contains { $0.isEmpty })
    }

    /// Clés lues par l'interface Compose du module partagé.
    func testComposeKeysExist() throws {
        let french = try table("fr")
        let file = sources.appendingPathComponent(
            "../../shared/src/iosMain/kotlin/fr/pilmil/esquisse/ui/MainViewController.kt"
        ).standardizedFileURL
        let text = try String(contentsOf: file, encoding: .utf8)
        let pattern = try NSRegularExpression(pattern: #"localized\("([a-zA-Z0-9.]+)"\)"#)
        let matches = pattern.matches(in: text, range: NSRange(text.startIndex..., in: text))
        XCTAssertGreaterThan(matches.count, 20)
        for match in matches {
            let key = String(text[try XCTUnwrap(Range(match.range(at: 1), in: text))])
            XCTAssertNotNil(french[key], key)
        }
    }

    func testEveryLiteralKeyExists() throws {
        let french = try table("fr")
        let pattern = try NSRegularExpression(pattern: #"\bL\("([a-zA-Z0-9.]+)"\)"#)
        let files = try FileManager.default.contentsOfDirectory(at: sources, includingPropertiesForKeys: nil)
        for file in files where file.pathExtension == "swift" {
            let text = try String(contentsOf: file, encoding: .utf8)
            for match in pattern.matches(in: text, range: NSRange(text.startIndex..., in: text)) {
                let key = String(text[try XCTUnwrap(Range(match.range(at: 1), in: text))])
                XCTAssertNotNil(french[key], "\(file.lastPathComponent) : \(key)")
            }
        }
    }
}
