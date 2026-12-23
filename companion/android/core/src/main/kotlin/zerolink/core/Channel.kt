package zerolink.core

import kotlinx.serialization.Serializable
import kotlinx.serialization.encodeToString
import kotlinx.serialization.json.Json
import java.io.ByteArrayOutputStream
import java.io.Closeable
import java.io.DataInputStream
import java.io.IOException
import java.math.BigInteger
import java.net.InetSocketAddress
import java.net.Socket
import java.nio.ByteBuffer
import java.security.AlgorithmParameters
import java.security.KeyFactory
import java.security.KeyPairGenerator
import java.security.MessageDigest
import java.security.SecureRandom
import java.security.interfaces.ECPublicKey
import java.security.spec.ECGenParameterSpec
import java.security.spec.ECParameterSpec
import java.security.spec.ECPoint
import java.security.spec.ECPublicKeySpec
import java.util.Base64
import javax.crypto.Cipher
import javax.crypto.KeyAgreement
import javax.crypto.Mac
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec

/** Moves whole messages. Calls block; run them on an IO thread. */
interface Transport : Closeable {
    val kind: Kind
    fun read(): ByteArray
    fun write(message: ByteArray)

    enum class Kind { Wifi, Bluetooth }
}

val json = Json { ignoreUnknownKeys = true; explicitNulls = false }

/** The device does not know this phone (any more). */
class UnknownKeyException : IOException("The device does not know this phone.")

object B64 {
    fun encode(b: ByteArray): String = Base64.getUrlEncoder().withoutPadding().encodeToString(b)
    fun decode(s: String): ByteArray = Base64.getUrlDecoder().decode(s)
}

@Serializable
private data class Hello(val v: Int = 0, val k: String? = null, val e: String? = null, val n: String? = null, val err: String? = null)

/** The encrypted channel of PROTOCOL.md, phone side. */
class Channel private constructor(private val transport: Transport, private val tx: SecretKeySpec, private val rx: SecretKeySpec) : Closeable by transport {
    private var sent = 0L
    private var received = 0L
    val kind get() = transport.kind

    @Synchronized
    fun send(type: Int, vararg parts: ByteArray) {
        val plain = ByteArrayOutputStream().apply { write(type); parts.forEach { write(it) } }.toByteArray()
        transport.write(cipher(Cipher.ENCRYPT_MODE, tx, sent++).doFinal(plain))
    }

    fun receive(): ByteArray = cipher(Cipher.DECRYPT_MODE, rx, received++).doFinal(transport.read())

    companion object {
        private val random = SecureRandom()

        fun open(transport: Transport, keyId: String, key: ByteArray): Channel {
            val pair = KeyPairGenerator.getInstance("EC").apply { initialize(ECGenParameterSpec("secp256r1"), random) }.generateKeyPair()
            val first = json.encodeToString(
                Hello(1, keyId, B64.encode(encodePoint(pair.public as ECPublicKey)), B64.encode(ByteArray(16).also(random::nextBytes))),
            ).encodeToByteArray()
            transport.write(first)
            val second = transport.read()
            val hello = try {
                json.decodeFromString<Hello>(second.decodeToString())
            } catch (e: IllegalArgumentException) {
                throw IOException("This is not a ZeroLink device.", e)
            }
            if (hello.err == "unknown_key") throw UnknownKeyException()
            if (hello.v != 1 || hello.e == null) throw IOException("The ZeroLink version on the device does not match this app.")
            val shared = KeyAgreement.getInstance("ECDH").run {
                init(pair.private)
                doPhase(decodePoint(B64.decode(hello.e)), true)
                generateSecret()
            }
            val salt = MessageDigest.getInstance("SHA-256").run { update(first); digest(second) }
            val keys = hkdf(shared + key, salt, "zerolink v1".encodeToByteArray(), 64)
            return Channel(transport, SecretKeySpec(keys, 0, 32, "AES"), SecretKeySpec(keys, 32, 32, "AES"))
        }

        private fun cipher(mode: Int, key: SecretKeySpec, n: Long) = Cipher.getInstance("AES/GCM/NoPadding").apply {
            init(mode, key, GCMParameterSpec(128, ByteBuffer.allocate(12).putInt(0).putLong(n).array()))
        }

        internal fun hkdf(ikm: ByteArray, salt: ByteArray, info: ByteArray, size: Int): ByteArray {
            fun mac(key: ByteArray, vararg data: ByteArray) = Mac.getInstance("HmacSHA256").run {
                init(SecretKeySpec(key, "HmacSHA256"))
                data.forEach(::update)
                doFinal()
            }
            val prk = mac(salt, ikm)
            var block = ByteArray(0)
            val out = ByteArrayOutputStream()
            var i = 1
            while (out.size() < size) {
                block = mac(prk, block, info, byteArrayOf(i++.toByte()))
                out.write(block)
            }
            return out.toByteArray().copyOf(size)
        }

        private fun BigInteger.fixed(): ByteArray {
            val b = toByteArray()
            return if (b.size >= 32) b.copyOfRange(b.size - 32, b.size) else ByteArray(32 - b.size) + b
        }

        private fun encodePoint(k: ECPublicKey) = byteArrayOf(4) + k.w.affineX.fixed() + k.w.affineY.fixed()

        private fun decodePoint(b: ByteArray): ECPublicKey {
            if (b.size != 65 || b[0].toInt() != 4) throw IOException("Bad key from the device.")
            val x = BigInteger(1, b.copyOfRange(1, 33))
            val y = BigInteger(1, b.copyOfRange(33, 65))
            val params = AlgorithmParameters.getInstance("EC").run {
                init(ECGenParameterSpec("secp256r1"))
                getParameterSpec(ECParameterSpec::class.java)
            }
            // Refuse points that are not on the curve: they could reveal the private key.
            val p = (params.curve.field as java.security.spec.ECFieldFp).p
            if (x >= p || y >= p || y.pow(2).mod(p) != (x.pow(3) + params.curve.a * x + params.curve.b).mod(p)) throw IOException("Bad key from the device.")
            return KeyFactory.getInstance("EC").generatePublic(ECPublicKeySpec(ECPoint(x, y), params)) as ECPublicKey
        }
    }
}

/** Messages over a socket: a 4-byte length and the bytes. */
class TcpTransport(host: String, port: Int, connectMs: Int = 4000, socket: Socket = Socket()) : Transport {
    override val kind = Transport.Kind.Wifi
    private val socket = socket.apply {
        tcpNoDelay = true
        soTimeout = 45_000 // status is asked for more often than this
        try {
            connect(InetSocketAddress(host, port), connectMs)
        } catch (e: Exception) {
            close()
            throw e
        }
    }
    private val input = DataInputStream(socket.getInputStream().buffered())

    override fun read(): ByteArray {
        val n = input.readInt()
        if (n !in 1..(1 shl 20)) throw IOException("Bad message size")
        return ByteArray(n).also(input::readFully)
    }

    override fun write(message: ByteArray) {
        socket.getOutputStream().apply {
            write(ByteBuffer.allocate(4 + message.size).putInt(message.size).put(message).array())
            flush()
        }
    }

    override fun close() = socket.close()
}

/** Bluetooth fragments: 1 marks the last one of a message. */
object Fragments {
    fun split(message: ByteArray, size: Int): List<ByteArray> {
        val step = size - 1
        val count = maxOf(1, (message.size + step - 1) / step)
        return List(count) { i ->
            byteArrayOf(if (i == count - 1) 1 else 0) + message.copyOfRange(i * step, minOf((i + 1) * step, message.size))
        }
    }

    class Joiner {
        private val buffer = ByteArrayOutputStream()

        /** Returns the message when [fragment] was its last part. */
        fun add(fragment: ByteArray): ByteArray? {
            if (fragment.isEmpty() || fragment[0] !in 0..1 || buffer.size() + fragment.size > 65_537) throw IOException("Bad Bluetooth fragment")
            buffer.write(fragment, 1, fragment.size - 1)
            if (fragment[0].toInt() == 0) return null
            return buffer.toByteArray().also { buffer.reset() }
        }
    }
}
