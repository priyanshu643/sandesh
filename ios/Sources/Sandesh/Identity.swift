import CryptoKit
import Foundation
import Security

// This phone's key and self-signed certificate. A person is their key: the
// id others see is the SHA-256 of the certificate. Both are made on first
// launch, kept in the app's own folder, and loaded into the keychain so TLS
// can use them.
final class Identity {
    let secIdentity: SecIdentity
    let certificate: Data
    let id: String

    private static let tag = Data("io.github.priyanshu643.Sandesh.key".utf8)
    private static let label = "sandesh"

    private init(secIdentity: SecIdentity, certificate: Data) {
        self.secIdentity = secIdentity
        self.certificate = certificate
        id = Wire.fingerprint(certificate)
    }

    enum Failure: LocalizedError {
        case keychain(OSStatus), certificate
        var errorDescription: String? {
            switch self {
            case .keychain(let status): "Couldn't store Sandesh's key (\(status))"
            case .certificate: "Couldn't make Sandesh's encryption key"
            }
        }
    }

    static func load(directory: URL) throws -> Identity {
        let fm = FileManager.default
        try fm.createDirectory(at: directory, withIntermediateDirectories: true)
        let keyURL = directory.appendingPathComponent("key.raw")
        let certURL = directory.appendingPathComponent("cert.der")

        let key: P256.Signing.PrivateKey
        let der: Data
        if let raw = try? Data(contentsOf: keyURL), let saved = try? P256.Signing.PrivateKey(rawRepresentation: raw),
           let cert = try? Data(contentsOf: certURL) {
            key = saved
            der = cert
        } else {
            key = P256.Signing.PrivateKey()
            der = try makeCertificate(key: key)
            try key.rawRepresentation.write(to: keyURL, options: [.atomic, .completeFileProtectionUntilFirstUserAuthentication])
            try der.write(to: certURL, options: .atomic)
        }
        return try install(key: key, certificate: der)
    }

    // Puts the key and certificate in the keychain (replacing what an
    // earlier launch put there) and asks it for the identity pairing them.
    private static func install(key: P256.Signing.PrivateKey, certificate der: Data) throws -> Identity {
        guard let certificate = SecCertificateCreateWithData(nil, der as CFData) else { throw Failure.certificate }
        var error: Unmanaged<CFError>?
        guard let secKey = SecKeyCreateWithData(key.x963Representation as CFData, [
            kSecAttrKeyType: kSecAttrKeyTypeECSECPrimeRandom,
            kSecAttrKeyClass: kSecAttrKeyClassPrivate,
        ] as CFDictionary, &error) else { throw Failure.certificate }

        SecItemDelete([kSecClass: kSecClassKey, kSecAttrApplicationTag: tag] as CFDictionary)
        SecItemDelete([kSecClass: kSecClassCertificate, kSecAttrLabel: label] as CFDictionary)

        var status = SecItemAdd([
            kSecClass: kSecClassKey,
            kSecValueRef: secKey,
            kSecAttrApplicationTag: tag,
            kSecAttrAccessible: kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly,
        ] as CFDictionary, nil)
        guard status == errSecSuccess || status == errSecDuplicateItem else { throw Failure.keychain(status) }
        status = SecItemAdd([
            kSecClass: kSecClassCertificate,
            kSecValueRef: certificate,
            kSecAttrLabel: label,
        ] as CFDictionary, nil)
        guard status == errSecSuccess || status == errSecDuplicateItem else { throw Failure.keychain(status) }

        var result: CFTypeRef?
        status = SecItemCopyMatching([
            kSecClass: kSecClassIdentity,
            kSecReturnRef: true,
            kSecMatchLimit: kSecMatchLimitAll,
        ] as CFDictionary, &result)
        guard status == errSecSuccess, let identities = result as? [SecIdentity] else { throw Failure.keychain(status) }
        for identity in identities {
            var cert: SecCertificate?
            if SecIdentityCopyCertificate(identity, &cert) == errSecSuccess, let cert,
               SecCertificateCopyData(cert) as Data == der {
                return Identity(secIdentity: identity, certificate: der)
            }
        }
        throw Failure.certificate
    }

    // An X.509 v3 certificate for the key, signed by itself, good for a
    // century: the same shape the Linux app makes with OpenSSL.
    private static func makeCertificate(key: P256.Signing.PrivateKey) throws -> Data {
        let ecdsaSHA256 = DER.sequence(DER.oid([0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x02]))
        let name = DER.sequence(DER.set(DER.sequence(DER.oid([0x55, 0x04, 0x03]), DER.utf8("sandesh"))))
        var serial = (0..<16).map { _ in UInt8.random(in: 0...255) }
        serial[0] &= 0x7F
        serial[0] |= 0x01
        let now = Date()
        let tbs = DER.sequence(
            DER.tagged(0xA0, DER.integer([2])),
            DER.integer(serial),
            ecdsaSHA256,
            name,
            DER.sequence(DER.utcTime(now), DER.generalizedTime(now.addingTimeInterval(100 * 365 * 24 * 3600))),
            name,
            key.publicKey.derRepresentation
        )
        let signature = try key.signature(for: tbs).derRepresentation
        return DER.sequence(tbs, ecdsaSHA256, DER.bitString(signature))
    }
}

// Just enough DER to write a certificate.
enum DER {
    static func tagged(_ tag: UInt8, _ content: Data) -> Data {
        var out = Data([tag])
        let n = content.count
        if n < 0x80 {
            out.append(UInt8(n))
        } else {
            var bytes: [UInt8] = []
            var v = n
            while v > 0 { bytes.insert(UInt8(v & 0xFF), at: 0); v >>= 8 }
            out.append(0x80 | UInt8(bytes.count))
            out.append(contentsOf: bytes)
        }
        out.append(content)
        return out
    }

    static func sequence(_ parts: Data...) -> Data { tagged(0x30, parts.reduce(Data(), +)) }
    static func set(_ parts: Data...) -> Data { tagged(0x31, parts.reduce(Data(), +)) }
    static func oid(_ encoded: [UInt8]) -> Data { tagged(0x06, Data(encoded)) }
    static func utf8(_ text: String) -> Data { tagged(0x0C, Data(text.utf8)) }
    static func bitString(_ bytes: Data) -> Data { tagged(0x03, Data([0]) + bytes) }

    static func integer(_ bytes: [UInt8]) -> Data {
        var value = bytes
        while value.count > 1, value[0] == 0, value[1] & 0x80 == 0 { value.removeFirst() }
        if let first = value.first, first & 0x80 != 0 { value.insert(0, at: 0) }
        return tagged(0x02, Data(value))
    }

    static func utcTime(_ date: Date) -> Data { tagged(0x17, Data(stamp(date, "yyMMddHHmmss'Z'").utf8)) }
    static func generalizedTime(_ date: Date) -> Data { tagged(0x18, Data(stamp(date, "yyyyMMddHHmmss'Z'").utf8)) }

    private static func stamp(_ date: Date, _ format: String) -> String {
        let formatter = DateFormatter()
        formatter.locale = Locale(identifier: "en_US_POSIX")
        formatter.timeZone = TimeZone(identifier: "UTC")
        formatter.calendar = Calendar(identifier: .gregorian)
        formatter.dateFormat = format
        return formatter.string(from: date)
    }
}
