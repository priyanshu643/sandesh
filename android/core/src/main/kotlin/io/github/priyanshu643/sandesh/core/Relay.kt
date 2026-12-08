package io.github.priyanshu643.sandesh.core

import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import java.io.InputStream
import java.io.OutputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.URI
import java.net.URLDecoder
import java.security.SecureRandom
import java.security.cert.X509Certificate
import java.util.concurrent.ExecutorService
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit
import javax.net.ssl.SSLContext
import javax.net.ssl.SSLSocket
import javax.net.ssl.X509TrustManager

// Reaching people on other networks through a relay server (relay/ in the
// repository). One connection stays open to say who's online. Everyone
// online there gets a small local listener ("bridge") on 127.0.0.1:
// connecting to it asks the relay to join us to that person, and then the
// bytes go both ways. So the rest of Sandesh treats them like anyone else,
// and its own TLS still runs end to end, through the relay. Their
// connections to us arrive the same way, on our own listening port.
//
// State lives on the network executor; sockets are read on io threads.
class Relay(
    private val id: String,
    private val exec: ScheduledExecutorService,
    private val io: ExecutorService,
    private val onSeen: (id: String, name: String, host: String, port: Int) -> Unit,
    private val onGone: (id: String) -> Unit,
    private val onStatus: (String) -> Unit,
) {
    data class Info(val host: String, val port: Int, val key: String, val pin: String) {
        companion object {
            // sandesh://relay?host=…&port=…&key=…&pin=…
            fun parse(link: String): Info? = runCatching {
                val uri = URI(link.trim())
                if (uri.scheme != "sandesh" || uri.host != "relay") return null
                val query = (uri.rawQuery ?: "").split("&").filter { it.contains("=") }.associate {
                    URLDecoder.decode(it.substringBefore("="), "UTF-8") to URLDecoder.decode(it.substringAfter("="), "UTF-8")
                }
                val info = Info(query["host"] ?: "", query["port"]?.toIntOrNull() ?: 0, query["key"] ?: "", (query["pin"] ?: "").lowercase())
                if (info.host.isEmpty() || info.port !in 1..65535 || info.key.isEmpty() || info.pin.length != 64) null else info
            }.getOrNull()
        }
    }

    private class Bridge(val server: ServerSocket, var name: String)

    var name = ""
        set(value) {
            field = value
            if (registered) send(json("t" to "name", "name" to value))
        }
    @Volatile var localPort = 0

    private var info: Info? = null
    private var on = false
    private var registered = false
    @Volatile private var control: SSLSocket? = null
    private var generation = 0
    private val bridges = HashMap<String, Bridge>()
    private var ping: ScheduledFuture<*>? = null
    private var retry: ScheduledFuture<*>? = null
    private var backoff = 2L
    private var problem = ""

    private val tls: SSLContext by lazy {
        val anyone = object : X509TrustManager {
            override fun checkClientTrusted(chain: Array<out X509Certificate>?, authType: String?) {}
            override fun checkServerTrusted(chain: Array<out X509Certificate>?, authType: String?) {}
            override fun getAcceptedIssuers(): Array<X509Certificate> = emptyArray()
        }
        SSLContext.getInstance("TLS").apply { init(null, arrayOf(anyone), SecureRandom()) }
    }

    private fun post(block: () -> Unit) {
        if (!exec.isShutdown) quietly { exec.execute(block) }
    }

    fun knows(peer: String) = bridges.containsKey(peer)
    fun bridgePort(peer: String) = bridges[peer]?.server?.localPort ?: 0
    fun nameOf(peer: String) = bridges[peer]?.name ?: ""

    // On the executor.
    fun configure(info: Info?, on: Boolean) {
        if (info == this.info && on == this.on) return
        stop()
        this.info = info
        this.on = on && info != null
        backoff = 2
        if (this.on) start() else onStatus("")
    }

    fun shutdown() {
        on = false
        stop()
    }

    // A TLS connection to the relay, checked against the certificate pinned
    // in the link, with `hello` already sent.
    private fun open(info: Info, hello: JsonObject): SSLSocket {
        val raw = Socket()
        try {
            raw.tcpNoDelay = true
            raw.keepAlive = true
            raw.connect(InetSocketAddress(info.host, info.port), 10_000)
            val socket = tls.socketFactory.createSocket(raw, info.host, info.port, true) as SSLSocket
            socket.soTimeout = 20_000
            socket.startHandshake()
            val certificate = socket.session.peerCertificates.firstOrNull()?.encoded
            if (certificate == null || Wire.fingerprint(certificate) != info.pin) {
                socket.close()
                throw IllegalStateException("The relay's certificate doesn't match the link")
            }
            socket.outputStream.write(Wire.encode(hello))
            socket.outputStream.flush()
            return socket
        } catch (e: Exception) {
            quietly { raw.close() }
            throw e
        }
    }

    private fun start() {
        val info = info ?: return
        if (!on || control != null) return
        val mine = ++generation
        registered = false
        problem = ""
        onStatus("Connecting to ${info.host}…")
        io.execute {
            try {
                val socket = open(info, json("t" to "register", "v" to 1, "key" to info.key, "id" to id, "name" to name))
                post { if (generation == mine) control = socket else quietly { socket.close() } }
                socket.soTimeout = 0
                val input = socket.inputStream.buffered()
                while (true) {
                    val line = readLine(input, 1 shl 20) ?: break
                    val obj = Wire.decode(line) ?: continue
                    post { if (generation == mine) handle(obj) }
                }
            } catch (e: Exception) {
                post { if (generation == mine && problem.isEmpty()) problem = e.message ?: "" }
            }
            post { if (generation == mine) lost() }
        }
    }

    private fun stop() {
        generation++
        retry?.cancel(false)
        ping?.cancel(false)
        control?.let { quietly { it.close() } }
        control = null
        registered = false
        for (peer in bridges.keys.toList()) offline(peer)
    }

    private fun lost() {
        control?.let { quietly { it.close() } }
        control = null
        ping?.cancel(false)
        registered = false
        for (peer in bridges.keys.toList()) offline(peer)
        if (!on) return
        onStatus(if (problem.isEmpty()) "Can't reach the relay; trying again" else "Can't reach the relay: $problem")
        retry = exec.schedule({ start() }, backoff, TimeUnit.SECONDS)
        backoff = minOf(backoff * 2, 60)
    }

    private fun send(obj: JsonObject) {
        val socket = control ?: return
        if (!io.isShutdown) quietly { io.execute { quietly { synchronized(socket) { socket.outputStream.write(Wire.encode(obj)); socket.outputStream.flush() } } } }
    }

    private fun handle(obj: JsonObject) {
        when (obj.str("t")) {
            "peers" -> {
                registered = true
                backoff = 2
                ping?.cancel(false)
                ping = exec.scheduleWithFixedDelay({ send(json("t" to "ping")) }, 20, 20, TimeUnit.SECONDS)
                // The name may have been set after this connection started.
                if (name.isNotEmpty()) send(json("t" to "name", "name" to name))
                for (p in obj["peers"] as? JsonArray ?: JsonArray(emptyList())) {
                    val o = p as? JsonObject ?: continue
                    online(o.str("id") ?: continue, o.str("name") ?: "")
                }
                status()
            }
            "online" -> {
                online(obj.str("id") ?: return, obj.str("name") ?: "")
                status()
            }
            "offline" -> {
                offline(obj.str("id") ?: return)
                status()
            }
            "incoming" -> incoming(obj.str("session") ?: return)
            "error" -> {
                problem = if (obj.str("why") == "key") "the relay doesn't know this link's key" else obj.str("why") ?: ""
                control?.let { quietly { it.close() } }
            }
        }
    }

    private fun status() {
        val host = info?.host ?: return
        onStatus(
            when (bridges.size) {
                0 -> "Connected to $host · nobody else there yet"
                1 -> "Connected to $host · 1 person there"
                else -> "Connected to $host · ${bridges.size} people there"
            },
        )
    }

    private fun online(peer: String, rawName: String) {
        val name = Wire.cleanName(rawName)
        if (peer == id || !Wire.isPeerId(peer) || name.isEmpty()) return
        val existing = bridges[peer]
        if (existing != null) {
            existing.name = name
            onSeen(peer, name, "127.0.0.1", existing.server.localPort)
            return
        }
        val server = runCatching { ServerSocket(0, 16, LOOPBACK) }.getOrNull() ?: return
        bridges[peer] = Bridge(server, name)
        io.execute {
            while (!server.isClosed) {
                val local = runCatching { server.accept() }.getOrNull() ?: break
                io.execute { outgoing(peer, local) }
            }
        }
        onSeen(peer, name, "127.0.0.1", server.localPort)
    }

    private fun offline(peer: String) {
        val bridge = bridges.remove(peer) ?: return
        quietly { bridge.server.close() }
        onGone(peer)
    }

    // Something here connected to their bridge: ask the relay for them.
    private fun outgoing(peer: String, local: Socket) {
        val info = info ?: return quietly { local.close() }
        try {
            val remote = open(info, json("t" to "connect", "v" to 1, "key" to info.key, "from" to id, "to" to peer, "session" to Wire.newId()))
            val reply = readLine(remote.inputStream, 4096)?.let { Wire.decode(it) }
            if (reply?.str("t") != "ok") {
                remote.close()
                local.close()
                return
            }
            remote.soTimeout = 0
            join(local, remote)
        } catch (_: Exception) {
            quietly { local.close() }
        }
    }

    // They want to reach us: meet them at the relay and hand the connection
    // to our own listener, as if they'd connected to it directly.
    private fun incoming(session: String) {
        val info = info ?: return
        if (session.isEmpty() || session.length > 64 || localPort == 0) return
        io.execute {
            try {
                val remote = open(info, json("t" to "accept", "v" to 1, "key" to info.key, "session" to session))
                val reply = readLine(remote.inputStream, 4096)?.let { Wire.decode(it) }
                if (reply?.str("t") != "ok") {
                    remote.close()
                    return@execute
                }
                remote.soTimeout = 0
                val local = Socket()
                local.tcpNoDelay = true
                local.connect(InetSocketAddress(LOOPBACK, localPort), 5_000)
                join(local, remote)
            } catch (_: Exception) {
            }
        }
    }

    // What one reads, the other writes, until either side closes.
    private fun join(a: Socket, b: Socket) {
        fun copy(from: InputStream, to: OutputStream) {
            val buffer = ByteArray(64 * 1024)
            try {
                while (true) {
                    val n = from.read(buffer)
                    if (n < 0) break
                    to.write(buffer, 0, n)
                    to.flush()
                }
            } catch (_: Exception) {
            }
            quietly { a.close() }
            quietly { b.close() }
        }
        io.execute { copy(a.getInputStream(), b.getOutputStream()) }
        copy(b.getInputStream(), a.getOutputStream())
    }

    companion object {
        // Always IPv4: Android's default loopback is ::1, and the rest of
        // Sandesh talks to bridges at 127.0.0.1.
        private val LOOPBACK: InetAddress = InetAddress.getByAddress(byteArrayOf(127, 0, 0, 1))

        // One line, read a byte at a time so nothing after it is consumed.
        fun readLine(input: InputStream, limit: Int): ByteArray? {
            val out = java.io.ByteArrayOutputStream()
            while (true) {
                val c = input.read()
                if (c < 0) return null
                if (c == '\n'.code) return out.toByteArray()
                out.write(c)
                if (out.size() > limit) return null
            }
        }
    }
}
