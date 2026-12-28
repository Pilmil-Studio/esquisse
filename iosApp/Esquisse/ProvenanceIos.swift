import CryptoKit
import Foundation
import Security

/// Contenu public extrait d'un QR Code de clé d'artiste (`ESQKEY1|id=...|fp=...|name=...`).
/// Ne contient jamais les 12 mots de reprise ni aucune clé privée.
public struct QrKeyPayloadIos: Equatable {
    public let shortId: String
    public let fingerprintSha256: String
    public let artistName: String

    public init(shortId: String, fingerprintSha256: String, artistName: String = "") {
        self.shortId = shortId
        self.fingerprintSha256 = fingerprintSha256
        self.artistName = artistName
    }
}

/// Dérivation déterministe de la Clé d'atelier P-256 et helpers cryptographiques côté iOS / iPadOS.
/// Formule strictement identique à Android (`AtelierMasterKey.kt`).
public enum AtelierMasterKeyIos {
    public static let domainAtelierKey = Data("ESQUISSE-ATELIER-KEY-V1\0".utf8)
    public static let domainP256Priv = Data("P256-PRIV-V1\0".utf8)
    public static let domainProofSig = Data("ESQUISSE-PROOF-SIG-V1\0".utf8)
    public static let domainDeviceCert = Data("ESQUISSE-DEVICE-CERT-V1\0".utf8)
    public static let domainKeyRevoke = Data("ESQUISSE-KEY-REVOKE-V1\0".utf8)

    public static let qrPrefix = "ESQKEY1|"
    public static let qrMaxByteCapacity = 213

    private static let crockford: [Character] = Array("0123456789ABCDEFGHJKMNPQRSTVWXYZ")
    private static let p256OrderN: [UInt8] = [
        0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xBC, 0xE6, 0xFA, 0xAD, 0xA7, 0x17, 0x9E, 0x84,
        0xF3, 0xB9, 0xCA, 0xC2, 0xFC, 0x63, 0x25, 0x51,
    ]
    private static let p256SpkiPrefix: [UInt8] = [
        0x30, 0x59,
        0x30, 0x13,
        0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01,
        0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07,
        0x03, 0x42, 0x00,
    ]

    public enum DerivationError: Error, Equatable {
        case invalidEntropyLength
        case derivationExhausted
        case invalidPrivateKey
    }

    /// Dérive la clé privée maître P-256 déterministe à partir des 16 octets d'entropie brute BIP-39.
    public static func deriveMasterPrivateKey(entropy16: Data) throws -> P256.Signing.PrivateKey {
        guard entropy16.count == 16 else {
            throw DerivationError.invalidEntropyLength
        }
        var prk = Data(HMAC<SHA256>.authenticationCode(for: entropy16, using: SymmetricKey(data: domainAtelierKey)))
        defer { wipe(&prk) }

        let prkKey = SymmetricKey(data: prk)
        for counter in 1...255 {
            var info = Data()
            info.reserveCapacity(domainP256Priv.count + 1)
            info.append(domainP256Priv)
            info.append(UInt8(counter))
            var cand = Data(HMAC<SHA256>.authenticationCode(for: info, using: prkKey))
            defer { wipe(&cand) }
            if isValidP256Scalar(cand) {
                guard let key = try? P256.Signing.PrivateKey(rawRepresentation: cand) else {
                    throw DerivationError.invalidPrivateKey
                }
                return key
            }
        }
        throw DerivationError.derivationExhausted
    }

    /// Exporte une clé publique P-256 au format SPKI DER standard (91 octets).
    public static func exportSpkiDer(publicKey: P256.Signing.PublicKey) -> Data {
        var out = Data()
        out.reserveCapacity(91)
        out.append(contentsOf: p256SpkiPrefix)
        out.append(0x04)
        out.append(publicKey.rawRepresentation)
        return out
    }

    public static func sha256Hex(_ data: Data) -> String {
        SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined()
    }

    public static func fingerprintSha256Hex(publicKey: P256.Signing.PublicKey) -> String {
        sha256Hex(exportSpkiDer(publicKey: publicKey))
    }

    /// Signe `domain || payload` en ECDSA P-256 et retourne la signature IEEE P1363 brute (64 octets).
    public static func signWithDomain(
        privateKey: P256.Signing.PrivateKey,
        domain: Data,
        payload: Data
    ) throws -> Data {
        var message = Data()
        message.reserveCapacity(domain.count + payload.count)
        message.append(domain)
        message.append(payload)
        let sig = try privateKey.signature(for: message)
        return sig.rawRepresentation
    }

    public static func verifyWithDomain(
        publicKey: P256.Signing.PublicKey,
        domain: Data,
        payload: Data,
        signatureP1363: Data
    ) -> Bool {
        guard let sig = try? P256.Signing.ECDSASignature(rawRepresentation: signatureP1363) else {
            return false
        }
        var message = Data()
        message.reserveCapacity(domain.count + payload.count)
        message.append(domain)
        message.append(payload)
        return publicKey.isValidSignature(sig, for: message)
    }

    public static func shortKeyId(fromFingerprintHex hex: String) -> String? {
        guard let bytes = hexDecode(hex.trimmingCharacters(in: .whitespacesAndNewlines)), bytes.count == 32 else {
            return nil
        }
        var symbols = ""
        symbols.reserveCapacity(12)
        var bitBuf = 0
        var bitsInBuf = 0
        var byteIdx = 0
        for _ in 0..<12 {
            while bitsInBuf < 5 {
                bitBuf = (bitBuf << 8) | Int(bytes[byteIdx])
                byteIdx += 1
                bitsInBuf += 8
            }
            bitsInBuf -= 5
            symbols.append(crockford[(bitBuf >> bitsInBuf) & 0x1F])
        }
        let s = Array(symbols)
        return "ESQ-\(String(s[0..<4]))-\(String(s[4..<8]))-\(String(s[8..<12]))"
    }

    public static func normalizeShortKeyId(_ raw: String) -> String? {
        var cleaned = ""
        for ch in raw.trimmingCharacters(in: .whitespacesAndNewlines).uppercased() {
            if ch == "-" || ch == " " { continue }
            if ch == "I" || ch == "L" {
                cleaned.append("1")
            } else if ch == "O" {
                cleaned.append("0")
            } else {
                cleaned.append(ch)
            }
        }
        let body = cleaned.hasPrefix("ESQ") ? String(cleaned.dropFirst(3)) : cleaned
        guard body.count == 12, body.allSatisfy({ crockford.contains($0) }) else {
            return nil
        }
        let s = Array(body)
        return "ESQ-\(String(s[0..<4]))-\(String(s[4..<8]))-\(String(s[8..<12]))"
    }

    public static func encodeQrKeyPayload(fingerprintHex: String, artistName: String = "") -> String? {
        let fp = fingerprintHex.trimmingCharacters(in: .whitespacesAndNewlines).lowercased()
        guard let fpBytes = hexDecode(fp), fpBytes.count == 32, let shortId = shortKeyId(fromFingerprintHex: fp) else {
            return nil
        }
        let base = "\(qrPrefix)id=\(shortId)|fp=\(fp)"
        let cleanName = artistName.trimmingCharacters(in: .whitespacesAndNewlines)
        if cleanName.isEmpty { return base }

        let namePrefix = "\(base)|name="
        let budget = qrMaxByteCapacity - namePrefix.utf8.count
        if budget <= 0 { return base }

        var encodedName = ""
        for scalar in cleanName.unicodeScalars {
            let piece = percentEncodeUtf8(String(scalar))
            if encodedName.utf8.count + piece.utf8.count > budget { break }
            encodedName.append(piece)
        }
        return encodedName.isEmpty ? base : namePrefix + encodedName
    }

    public static func parseQrKeyPayload(_ raw: String) -> QrKeyPayloadIos? {
        let trimmed = raw.trimmingCharacters(in: .whitespacesAndNewlines)
        guard trimmed.hasPrefix(qrPrefix) else { return nil }
        let parts = trimmed.dropFirst(qrPrefix.count).split(separator: "|", omittingEmptySubsequences: false)
        var idRaw: String?
        var fpRaw: String?
        var nameRaw: String?
        for part in parts {
            guard let eq = part.firstIndex(of: "="), eq != part.startIndex else { return nil }
            let key = String(part[..<eq])
            let val = String(part[part.index(after: eq)...])
            switch key {
            case "id": idRaw = val
            case "fp": fpRaw = val
            case "name": nameRaw = val
            default: return nil
            }
        }
        guard let fpInput = fpRaw?.trimmingCharacters(in: .whitespacesAndNewlines).lowercased(),
              let fpBytes = hexDecode(fpInput),
              fpBytes.count == 32,
              let derivedId = shortKeyId(fromFingerprintHex: fpInput) else {
            return nil
        }
        if let idVal = idRaw {
            guard let normId = normalizeShortKeyId(idVal), normId == derivedId else { return nil }
        }
        var artistName = ""
        if let nVal = nameRaw {
            guard let decoded = percentDecodeUtf8(nVal) else { return nil }
            artistName = decoded.trimmingCharacters(in: .whitespacesAndNewlines)
        }
        return QrKeyPayloadIos(shortId: derivedId, fingerprintSha256: fpInput, artistName: artistName)
    }

    private static func isValidP256Scalar(_ bytes: Data) -> Bool {
        guard bytes.count == 32 else { return false }
        let allZero = bytes.allSatisfy { $0 == 0 }
        if allZero { return false }
        for (idx, b) in bytes.enumerated() {
            if b < p256OrderN[idx] { return true }
            if b > p256OrderN[idx] { return false }
        }
        return false
    }

    private static func wipe(_ data: inout Data) {
        data.resetBytes(in: 0..<data.count)
    }

    private static func hexDecode(_ hex: String) -> Data? {
        guard hex.count % 2 == 0 else { return nil }
        var out = Data()
        out.reserveCapacity(hex.count / 2)
        var idx = hex.startIndex
        while idx < hex.endIndex {
            let next = hex.index(idx, offsetBy: 2)
            guard let byte = UInt8(hex[idx..<next], radix: 16) else { return nil }
            out.append(byte)
            idx = next
        }
        return out
    }

    private static func percentEncodeUtf8(_ text: String) -> String {
        let hexDigits: [Character] = Array("0123456789ABCDEF")
        var out = ""
        for b in text.utf8 {
            let isUnreserved = (b >= 0x41 && b <= 0x5A) ||
                (b >= 0x61 && b <= 0x7A) ||
                (b >= 0x30 && b <= 0x39) ||
                b == 0x2D || b == 0x5F || b == 0x2E || b == 0x7E
            if isUnreserved {
                out.append(Character(UnicodeScalar(b)))
            } else {
                out.append("%")
                out.append(hexDigits[Int(b >> 4)])
                out.append(hexDigits[Int(b & 0x0F)])
            }
        }
        return out
    }

    private static func percentDecodeUtf8(_ encoded: String) -> String? {
        var bytes: [UInt8] = []
        bytes.reserveCapacity(encoded.utf8.count)
        let scalars = Array(encoded.unicodeScalars)
        var i = 0
        while i < scalars.count {
            let s = scalars[i]
            if s == "%" {
                guard i + 2 < scalars.count,
                      let hi = UInt8(String(scalars[i + 1]), radix: 16),
                      let lo = UInt8(String(scalars[i + 2]), radix: 16) else {
                    return nil
                }
                bytes.append((hi << 4) | lo)
                i += 3
            } else {
                guard s.value <= 0x7F else { return nil }
                bytes.append(UInt8(s.value))
                i += 1
            }
        }
        return String(bytes: bytes, encoding: .utf8)
    }
}
