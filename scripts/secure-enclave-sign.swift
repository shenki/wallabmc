// SPDX-FileCopyrightText: © 2026 Tenstorrent USA, Inc.
// SPDX-License-Identifier: Apache-2.0

// Sign with an ECDSA P-256 key held in the macOS Secure Enclave.
//
// The key is one made with "sc_auth create-ctk-identity -l <label> -k p-256
// -t bio", and is named here by that label. See docs/firmware-signing.md.
//
//   swift secure-enclave-sign.swift pubkey <label>
//       Print the public key as PEM.
//
//   swift secure-enclave-sign.swift sign <label> <digest file> <signature file>
//       Sign the 32 byte SHA-256 digest in <digest file> as it is, without
//       hashing it again, and write the DER encoded signature. macOS asks
//       for Touch ID or the login password, as the key was set up.

import Foundation
import Security

func die(_ message: String) -> Never {
    FileHandle.standardError.write("secure-enclave-sign: \(message)\n".data(using: .utf8)!)
    exit(1)
}

func describe(_ error: Unmanaged<CFError>?) -> String {
    guard let error = error?.takeRetainedValue() else { return "unknown error" }
    return CFErrorCopyDescription(error) as String
}

// The identities sc_auth makes are in the access group that smart cards and
// other CryptoTokenKit tokens use, not in a keychain file.
func privateKey(label: String) -> SecKey {
    let query: [String: Any] = [
        kSecClass as String: kSecClassIdentity,
        kSecAttrAccessGroup as String: kSecAttrAccessGroupToken,
        kSecAttrLabel as String: label,
        kSecMatchLimit as String: kSecMatchLimitAll,
        kSecReturnRef as String: true,
    ]
    var result: CFTypeRef?
    let status = SecItemCopyMatching(query as CFDictionary, &result)
    if status == errSecItemNotFound {
        die("no identity labelled \"\(label)\". List them with: sc_auth list-ctk-identities")
    }
    guard status == errSecSuccess, let found = result as? [SecIdentity] else {
        die("looking up \"\(label)\" failed: \(SecCopyErrorMessageString(status, nil) as String? ?? "\(status)")")
    }
    if found.count != 1 {
        die("\(found.count) identities are labelled \"\(label)\", expected one")
    }
    var key: SecKey?
    let keyStatus = SecIdentityCopyPrivateKey(found[0], &key)
    guard keyStatus == errSecSuccess, let key else {
        die("can't get the key of \"\(label)\": \(keyStatus)")
    }
    let attributes = SecKeyCopyAttributes(key) as? [String: Any] ?? [:]
    guard attributes[kSecAttrKeyType as String] as? String == kSecAttrKeyTypeECSECPrimeRandom as String,
          attributes[kSecAttrKeySizeInBits as String] as? Int == 256 else {
        die("\"\(label)\" isn't an ECDSA P-256 key")
    }
    return key
}

func publicKeyPEM(_ key: SecKey) -> String {
    var error: Unmanaged<CFError>?
    guard let publicKey = SecKeyCopyPublicKey(key),
          let point = SecKeyCopyExternalRepresentation(publicKey, &error) as Data? else {
        die("can't read the public key: \(describe(error))")
    }
    // SubjectPublicKeyInfo for id-ecPublicKey on prime256v1, up to the
    // uncompressed point that macOS hands back.
    let header: [UInt8] = [
        0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02,
        0x01, 0x06, 0x08, 0x2a, 0x86, 0x48, 0xce, 0x3d, 0x03, 0x01, 0x07, 0x03,
        0x42, 0x00,
    ]
    let der = Data(header) + point
    let body = der.base64EncodedString(options: [.lineLength64Characters, .endLineWithLineFeed])
    return "-----BEGIN PUBLIC KEY-----\n\(body)\n-----END PUBLIC KEY-----\n"
}

let arguments = CommandLine.arguments
switch arguments.count > 1 ? arguments[1] : "" {
case "pubkey" where arguments.count == 3:
    print(publicKeyPEM(privateKey(label: arguments[2])), terminator: "")

case "sign" where arguments.count == 5:
    guard let digest = FileManager.default.contents(atPath: arguments[3]) else {
        die("can't read \(arguments[3])")
    }
    if digest.count != 32 {
        die("\(arguments[3]) is \(digest.count) bytes, expected a 32 byte SHA-256 digest")
    }
    var error: Unmanaged<CFError>?
    guard let signature = SecKeyCreateSignature(
        privateKey(label: arguments[2]), .ecdsaSignatureDigestX962SHA256,
        digest as CFData, &error) as Data? else {
        die("signing failed: \(describe(error))")
    }
    do {
        try signature.write(to: URL(fileURLWithPath: arguments[4]))
    } catch {
        die("can't write \(arguments[4]): \(error.localizedDescription)")
    }

default:
    die("usage: pubkey <label> | sign <label> <digest file> <signature file>")
}
