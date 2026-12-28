import CryptoKit
import Foundation
import XCTest

final class ProvenanceTests: XCTestCase {

    private let referenceEntropy16 = Data([
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
        0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F,
    ])

    func testDeterministicMasterKeyDerivationProducesValid91ByteSpki() throws {
        let key1 = try AtelierMasterKeyIos.deriveMasterPrivateKey(entropy16: referenceEntropy16)
        let key2 = try AtelierMasterKeyIos.deriveMasterPrivateKey(entropy16: referenceEntropy16)
        XCTAssertEqual(key1.rawRepresentation, key2.rawRepresentation)

        let spki = AtelierMasterKeyIos.exportSpkiDer(publicKey: key1.publicKey)
        XCTAssertEqual(spki.count, 91)
        XCTAssertEqual(spki[26], 0x04)

        let fp = AtelierMasterKeyIos.fingerprintSha256Hex(publicKey: key1.publicKey)
        XCTAssertEqual(fp, "4a1eb5b02fed67f40bfd74d04f88648a3fdb6ae86335e916a2c2de09511da0ea")
        XCTAssertEqual(
            key1.rawRepresentation.map { String(format: "%02x", $0) }.joined(),
            "9e8852ed4a0bd2420d426e0bdad52d9a4edc37ef8a76faf339184300b494d024"
        )
        let shortId = AtelierMasterKeyIos.shortKeyId(fromFingerprintHex: fp)
        XCTAssertEqual(shortId, "ESQ-98FB-BC1F-XNKZ")
        XCTAssertEqual(
            AtelierMasterKeyIos.normalizeShortKeyId(shortId!.lowercased().replacingOccurrences(of: "-", with: " ")),
            shortId
        )

        XCTAssertThrowsError(try AtelierMasterKeyIos.deriveMasterPrivateKey(entropy16: Data([1, 2, 3])))
    }

    func testSignaturesWithDomainSeparatorsCoverProofDeviceCertAndRevocation() throws {
        let master = try AtelierMasterKeyIos.deriveMasterPrivateKey(entropy16: referenceEntropy16)
        let device = P256.Signing.PrivateKey()
        let manifest = Data("{\"schema\":\"fr.pilmil.esquisse.proof.v1\"}".utf8)
        let proofSig = try AtelierMasterKeyIos.signWithDomain(
            privateKey: device,
            domain: AtelierMasterKeyIos.domainProofSig,
            payload: manifest
        )
        XCTAssertEqual(proofSig.count, 64)
        XCTAssertTrue(AtelierMasterKeyIos.verifyWithDomain(
            publicKey: device.publicKey,
            domain: AtelierMasterKeyIos.domainProofSig,
            payload: manifest,
            signatureP1363: proofSig
        ))
        XCTAssertFalse(AtelierMasterKeyIos.verifyWithDomain(
            publicKey: device.publicKey,
            domain: AtelierMasterKeyIos.domainDeviceCert,
            payload: manifest,
            signatureP1363: proofSig
        ))

        let masterFp = AtelierMasterKeyIos.fingerprintSha256Hex(publicKey: master.publicKey)
        let deviceFp = AtelierMasterKeyIos.fingerprintSha256Hex(publicKey: device.publicKey)
        let certPayload = Data("{\"device_fingerprint_sha256\":\"\(deviceFp)\",\"master_fingerprint_sha256\":\"\(masterFp)\"}".utf8)
        let certSig = try AtelierMasterKeyIos.signWithDomain(
            privateKey: master,
            domain: AtelierMasterKeyIos.domainDeviceCert,
            payload: certPayload
        )
        XCTAssertTrue(AtelierMasterKeyIos.verifyWithDomain(
            publicKey: master.publicKey,
            domain: AtelierMasterKeyIos.domainDeviceCert,
            payload: certPayload,
            signatureP1363: certSig
        ))

        let revPayload = Data("{\"revoked_device\":\"\(deviceFp)\"}".utf8)
        let revSig = try AtelierMasterKeyIos.signWithDomain(
            privateKey: master,
            domain: AtelierMasterKeyIos.domainKeyRevoke,
            payload: revPayload
        )
        XCTAssertTrue(AtelierMasterKeyIos.verifyWithDomain(
            publicKey: master.publicKey,
            domain: AtelierMasterKeyIos.domainKeyRevoke,
            payload: revPayload,
            signatureP1363: revSig
        ))
    }

    func testQrKeyPayloadEncodesParsesTruncatesAndRejectsInvalidInputs() {
        let fp = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
        let shortId = AtelierMasterKeyIos.shortKeyId(fromFingerprintHex: fp)!

        let withName = AtelierMasterKeyIos.encodeQrKeyPayload(fingerprintHex: fp, artistName: "Atelier Léa")
        XCTAssertNotNil(withName)
        XCTAssertEqual(withName, "ESQKEY1|id=\(shortId)|fp=\(fp)|name=Atelier%20L%C3%A9a")
        XCTAssertEqual(
            AtelierMasterKeyIos.parseQrKeyPayload(withName!),
            QrKeyPayloadIos(shortId: shortId, fingerprintSha256: fp, artistName: "Atelier Léa")
        )

        let longName = String(repeating: "Élodie🎨", count: 20)
        let truncated = AtelierMasterKeyIos.encodeQrKeyPayload(fingerprintHex: fp, artistName: longName)
        XCTAssertNotNil(truncated)
        XCTAssertLessThanOrEqual(truncated!.utf8.count, AtelierMasterKeyIos.qrMaxByteCapacity)
        let parsedTrunc = AtelierMasterKeyIos.parseQrKeyPayload(truncated!)
        XCTAssertNotNil(parsedTrunc)
        XCTAssertTrue(longName.hasPrefix(parsedTrunc!.artistName))

        XCTAssertNil(AtelierMasterKeyIos.parseQrKeyPayload("ESQKEY1|id=ESQ-0000-0000-0000|fp=\(fp)"))
        XCTAssertNil(AtelierMasterKeyIos.parseQrKeyPayload("id=\(shortId)|fp=\(fp)"))
        XCTAssertNil(AtelierMasterKeyIos.parseQrKeyPayload("ESQKEY1|id=\(shortId)|fp=\(fp)|name=%ZZ"))
    }
}
