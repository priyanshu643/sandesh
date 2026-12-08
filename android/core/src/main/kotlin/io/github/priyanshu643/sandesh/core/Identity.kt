package io.github.priyanshu643.sandesh.core

import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream
import java.io.File
import java.net.Socket
import java.security.KeyFactory
import java.security.KeyPairGenerator
import java.security.Principal
import java.security.PrivateKey
import java.security.SecureRandom
import java.security.Signature
import java.security.cert.CertificateFactory
import java.security.cert.X509Certificate
import java.security.spec.ECGenParameterSpec
import java.security.spec.PKCS8EncodedKeySpec
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.TimeZone
import javax.net.ssl.SSLContext
import javax.net.ssl.SSLEngine
import javax.net.ssl.SSLSocket
import javax.net.ssl.X509ExtendedKeyManager
import javax.net.ssl.X509ExtendedTrustManager

// This phone's key and self-signed certificate. A person is their key: the
// id others see is the SHA-256 of the certificate. Both are made on first
// launch and kept in the app's own folder.
class Identity private constructor(val privateKey: PrivateKey, val certificate: X509Certificate, val der: ByteArray) {
    val id: String = Wire.fingerprint(der)

    // TLS 1.3 with this certificate. Certificates are self-signed, so
    // there's no authority to check them against: each side reads the
    // other's fingerprint and compares it with the id it expects instead.
    val tls: SSLContext by lazy {
        val keys = object : X509ExtendedKeyManager() {
            private fun ec(type: String?) = if (type == null || type.startsWith("EC")) ALIAS else null
            private fun ec(types: Array<out String>?) = if (types == null || types.any { it.startsWith("EC") }) ALIAS else null
            override fun getClientAliases(keyType: String?, issuers: Array<out Principal>?) = arrayOf(ALIAS)
            override fun chooseClientAlias(keyType: Array<out String>?, issuers: Array<out Principal>?, socket: Socket?) = ec(keyType)
            override fun getServerAliases(keyType: String?, issuers: Array<out Principal>?) = arrayOf(ALIAS)
            override fun chooseServerAlias(keyType: String?, issuers: Array<out Principal>?, socket: Socket?) = ec(keyType)
            override fun chooseEngineClientAlias(keyType: Array<out String>?, issuers: Array<out Principal>?, engine: SSLEngine?) = ec(keyType)
            override fun chooseEngineServerAlias(keyType: String?, issuers: Array<out Principal>?, engine: SSLEngine?) = ec(keyType)
            override fun getCertificateChain(alias: String?) = arrayOf(certificate)
            override fun getPrivateKey(alias: String?) = privateKey
        }
        val anyone = object : X509ExtendedTrustManager() {
            override fun checkClientTrusted(chain: Array<out X509Certificate>?, authType: String?) {}
            override fun checkServerTrusted(chain: Array<out X509Certificate>?, authType: String?) {}
            override fun checkClientTrusted(chain: Array<out X509Certificate>?, authType: String?, socket: Socket?) {}
            override fun checkServerTrusted(chain: Array<out X509Certificate>?, authType: String?, socket: Socket?) {}
            override fun checkClientTrusted(chain: Array<out X509Certificate>?, authType: String?, engine: SSLEngine?) {}
            override fun checkServerTrusted(chain: Array<out X509Certificate>?, authType: String?, engine: SSLEngine?) {}
            override fun getAcceptedIssuers(): Array<X509Certificate> = emptyArray()
        }
        SSLContext.getInstance("TLSv1.3").apply { init(arrayOf(keys), arrayOf(anyone), SecureRandom()) }
    }

    companion object {
        private const val ALIAS = "sandesh"

        fun load(directory: File): Identity {
            directory.mkdirs()
            val keyFile = File(directory, "key.pk8")
            val certFile = File(directory, "cert.der")
            if (keyFile.exists() && certFile.exists()) {
                quietly {
                    val key = KeyFactory.getInstance("EC").generatePrivate(PKCS8EncodedKeySpec(keyFile.readBytes()))
                    val der = certFile.readBytes()
                    return Identity(key, parse(der), der)
                }
            }
            val generator = KeyPairGenerator.getInstance("EC")
            generator.initialize(ECGenParameterSpec("secp256r1"))
            val pair = generator.generateKeyPair()
            val der = makeCertificate(pair.private, pair.public.encoded)
            writeAtomically(keyFile, pair.private.encoded)
            writeAtomically(certFile, der)
            return Identity(pair.private, parse(der), der)
        }

        // The other side's id, once the handshake is done.
        fun peerId(socket: SSLSocket): String? = runCatching {
            val certs = socket.session.peerCertificates
            if (certs.isEmpty()) null else Wire.fingerprint(certs[0].encoded)
        }.getOrNull()

        private fun parse(der: ByteArray): X509Certificate =
            CertificateFactory.getInstance("X.509").generateCertificate(ByteArrayInputStream(der)) as X509Certificate

        private fun writeAtomically(file: File, bytes: ByteArray) {
            val temp = File(file.parentFile, file.name + ".new")
            temp.writeBytes(bytes)
            if (!temp.renameTo(file)) {
                file.delete()
                temp.renameTo(file)
            }
        }

        // An X.509 v3 certificate for the key, signed by itself, good for a
        // century: the same shape the Linux app makes with OpenSSL.
        private fun makeCertificate(key: PrivateKey, publicKeyInfo: ByteArray): ByteArray {
            val ecdsaSha256 = Der.sequence(Der.oid(byteArrayOf(0x2A, 0x86.toByte(), 0x48, 0xCE.toByte(), 0x3D, 0x04, 0x03, 0x02)))
            val name = Der.sequence(Der.set(Der.sequence(Der.oid(byteArrayOf(0x55, 0x04, 0x03)), Der.utf8("sandesh"))))
            val serial = ByteArray(16).also { SecureRandom().nextBytes(it) }
            serial[0] = ((serial[0].toInt() and 0x7F) or 0x01).toByte()
            val now = Date()
            val later = Date(now.time + 100L * 365 * 24 * 3600 * 1000)
            val tbs = Der.sequence(
                Der.tagged(0xA0, Der.integer(byteArrayOf(2))),
                Der.integer(serial),
                ecdsaSha256,
                name,
                Der.sequence(Der.utcTime(now), Der.generalizedTime(later)),
                name,
                publicKeyInfo,
            )
            val signer = Signature.getInstance("SHA256withECDSA")
            signer.initSign(key)
            signer.update(tbs)
            return Der.sequence(tbs, ecdsaSha256, Der.bitString(signer.sign()))
        }
    }
}

// Just enough DER to write a certificate.
object Der {
    fun tagged(tag: Int, content: ByteArray): ByteArray {
        val out = ByteArrayOutputStream()
        out.write(tag)
        val n = content.size
        if (n < 0x80) {
            out.write(n)
        } else {
            val bytes = ArrayList<Int>()
            var v = n
            while (v > 0) { bytes.add(0, v and 0xFF); v = v shr 8 }
            out.write(0x80 or bytes.size)
            bytes.forEach { out.write(it) }
        }
        out.write(content)
        return out.toByteArray()
    }

    fun sequence(vararg parts: ByteArray) = tagged(0x30, parts.fold(ByteArray(0)) { a, b -> a + b })
    fun set(vararg parts: ByteArray) = tagged(0x31, parts.fold(ByteArray(0)) { a, b -> a + b })
    fun oid(encoded: ByteArray) = tagged(0x06, encoded)
    fun utf8(text: String) = tagged(0x0C, text.toByteArray())
    fun bitString(bytes: ByteArray) = tagged(0x03, byteArrayOf(0) + bytes)

    fun integer(bytes: ByteArray): ByteArray {
        var value = bytes.toList()
        while (value.size > 1 && value[0] == 0.toByte() && (value[1].toInt() and 0x80) == 0) value = value.drop(1)
        if (value.isNotEmpty() && (value[0].toInt() and 0x80) != 0) value = listOf(0.toByte()) + value
        return tagged(0x02, value.toByteArray())
    }

    fun utcTime(date: Date) = tagged(0x17, stamp(date, "yyMMddHHmmss'Z'").toByteArray())
    fun generalizedTime(date: Date) = tagged(0x18, stamp(date, "yyyyMMddHHmmss'Z'").toByteArray())

    private fun stamp(date: Date, format: String): String =
        SimpleDateFormat(format, Locale.US).apply { timeZone = TimeZone.getTimeZone("UTC") }.format(date)
}
