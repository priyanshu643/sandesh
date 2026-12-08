package io.github.priyanshu643.sandesh.core

import kotlinx.serialization.json.JsonObject
import java.io.BufferedOutputStream
import java.io.File
import java.io.FileOutputStream
import java.io.InputStream
import java.io.OutputStream
import java.io.RandomAccessFile
import java.net.ConnectException
import java.net.Inet4Address
import java.net.InetSocketAddress
import java.net.NoRouteToHostException
import java.net.Socket
import java.net.SocketTimeoutException
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.Executors
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicInteger
import java.util.concurrent.atomic.AtomicLong
import javax.net.ssl.SSLServerSocket
import javax.net.ssl.SSLSocket
import kotlin.math.min

// Something this phone offered to send: a file it can open again at any
// byte, as often as the other side asks.
interface Source {
    val name: String
    fun size(): Long?
    fun open(offset: Long): InputStream
}

class FileSource(val file: File) : Source {
    override val name: String get() = file.name
    override fun size(): Long? = if (file.isFile) file.length() else null
    override fun open(offset: Long): InputStream {
        val raf = RandomAccessFile(file, "r")
        raf.seek(offset)
        return java.nio.channels.Channels.newInputStream(raf.channel)
    }
}

// Everything on the network: finding people, delivering messages, serving
// the files this phone offered, downloading the ones it accepted, and the
// media connections calls and streams use. State lives on one executor;
// each connection reads and writes on its own thread. Events arrive on the
// executor, except media frames, which arrive on the connection's thread.
class Net(
    val identity: Identity,
    private val events: Events,
    private val ports: List<Int> = listOf(Wire.PORT, Wire.FALLBACK_PORT, 0),
    private val useDiscovery: Boolean = true,
    discoveryPort: Int = Wire.PORT,
) {
    interface Events {
        fun seen(id: String, name: String) {}
        fun gone(id: String) {}
        fun received(peer: String, name: String, envelope: JsonObject) {}
        fun delivered(peer: String, id: String) {}
        fun serveProgress(offer: String, done: Long, speed: Double) {}
        fun serveFinished(offer: String, ok: Boolean, error: String) {}
        fun downloadProgress(offer: String, done: Long, speed: Double) {}
        fun downloadFinished(offer: String, ok: Boolean, error: String) {}
        fun mediaFrame(peer: String, call: String, type: Int, data: ByteArray) {}
        fun mediaClosed(peer: String, call: String) {}
        fun relayStatus(status: String) {}
        fun tailnetPeer(host: String) {}
    }

    class Offer(val peer: String, val entries: List<Entry>, val sources: List<Source>)
    class Job(val offer: String, val peer: String, val entries: List<Entry>, val targets: List<File>)
    private data class Address(val host: String, val port: Int)

    val exec: ScheduledExecutorService = Executors.newSingleThreadScheduledExecutor { r ->
        Thread(r, "sandesh-net").apply { isDaemon = true }
    }
    private val io = Executors.newCachedThreadPool { r -> Thread(r, "sandesh-io").apply { isDaemon = true } }

    @Volatile var name = ""
        private set
    @Volatile var port = 0
        private set

    private val discovery = Discovery(identity.id, exec, ::directSeen, ::directGone, discoveryPort).also {
        it.onTailnet = { host -> events.tailnetPeer(host) }
    }
    private val relay = Relay(identity.id, exec, io, ::relaySeen, ::relayGone) { events.relayStatus(it) }
    private var server: SSLServerSocket? = null
    private val addresses = ConcurrentHashMap<String, Address>()
    private val outbound = HashMap<String, Outbound>()
    private val downloads = HashMap<String, Download>()
    val offers = ConcurrentHashMap<String, Offer>()
    private var timeouts: ScheduledFuture<*>? = null

    // Runs on the executor, unless it has been shut down.
    internal fun post(block: () -> Unit) {
        if (!exec.isShutdown) quietly { exec.execute(block) }
    }

    // Starts (or, after a sleep, restarts) listening and discovery.
    fun start() = post {
        if (server?.isClosed != false) listen()
        discovery.name = name
        discovery.tcpPort = port
        relay.localPort = port
        if (useDiscovery && !discovery.running) discovery.start()
        if (timeouts == null) timeouts = exec.scheduleWithFixedDelay({ checkTimeouts() }, 2, 2, TimeUnit.SECONDS)
    }

    // Says goodbye and stops being findable; still accepts connections.
    fun sleep() = post {
        discovery.stop(sayBye = true)
        for (peer in outbound.keys.toList()) drop(peer)
    }

    fun shutdown() {
        post {
            discovery.stop(sayBye = true)
            for (peer in outbound.keys.toList()) drop(peer)
            for (d in downloads.values.toList()) d.end(false, "", report = false)
            quietly { server?.close() }
            server = null
        }
        exec.shutdown()
        exec.awaitTermination(2, TimeUnit.SECONDS)
        io.shutdownNow()
    }

    fun setName(name: String) = post {
        this.name = name
        discovery.name = name
        relay.name = name
        discovery.probeNow()
    }

    fun isReachable(peer: String) = addresses.containsKey(peer)

    // A person found some other way than discovery (a typed address, a test).
    fun learn(peer: String, name: String, host: String, port: Int) = post { seen(peer, name, host, port) }

    // Reaches a Sandesh at an address discovery can't see (another subnet,
    // an emulator): learns who answers, and says hello so they learn us too.
    fun introduce(host: String, port: Int) = io.execute {
        quietly {
            val socket = connect(host, port)
            val id = Identity.peerId(socket)
            socket.use {
                val out = it.outputStream
                out.write(hello())
                out.write(Wire.encode(json("t" to "hi")))
                out.flush()
                Thread.sleep(300)
            }
            if (id != null && Wire.isPeerId(id)) post { seen(id, "", host, port) }
        }
    }

    // MARK: TLS

    internal fun connect(host: String, port: Int, timeoutMs: Int = 8000): SSLSocket {
        val raw = Socket()
        try {
            raw.tcpNoDelay = true
            raw.keepAlive = true
            raw.connect(InetSocketAddress(host, port), timeoutMs)
            val socket = identity.tls.socketFactory.createSocket(raw, host, port, true) as SSLSocket
            socket.useClientMode = true
            socket.enabledProtocols = arrayOf("TLSv1.3")
            socket.soTimeout = 15_000
            socket.startHandshake()
            socket.soTimeout = 0
            return socket
        } catch (e: Exception) {
            quietly { raw.close() }
            throw e
        }
    }

    private fun hello(): ByteArray = Wire.encode(json("t" to "hello", "name" to name, "port" to port))

    // MARK: Listening

    private fun listen() {
        for (p in ports) {
            val socket = runCatching {
                (identity.tls.serverSocketFactory.createServerSocket() as SSLServerSocket).apply {
                    reuseAddress = true
                    bind(InetSocketAddress(p), 64)
                    enabledProtocols = arrayOf("TLSv1.3")
                    wantClientAuth = true
                }
            }.getOrNull() ?: continue
            server = socket
            port = socket.localPort
            io.execute {
                while (!socket.isClosed) {
                    val client = runCatching { socket.accept() as SSLSocket }.getOrNull() ?: break
                    io.execute { Inbound(client).run() }
                }
            }
            return
        }
    }

    // How to reach people: the local network, Tailscale, addresses to probe
    // directly (resolved to IPv4), and a relay. Any or all at once.
    fun configure(lan: Boolean, tailscale: Boolean, targets: List<String>, relayInfo: Relay.Info?, relayOn: Boolean) = post {
        discovery.lan = lan
        discovery.tailscale = tailscale
        discovery.targets = targets
        relay.localPort = port
        relay.configure(relayInfo, relayOn)
    }

    // MARK: People

    // Someone can be reachable directly (local network, Tailscale, a typed-in
    // address) and through the relay at once. Directly wins; the relay takes
    // over when the direct path goes quiet, and back again.
    private fun directSeen(id: String, name: String, host: String, port: Int) = seen(id, name, host, port)

    private fun directGone(id: String) {
        if (relay.knows(id)) seen(id, relay.nameOf(id), "127.0.0.1", relay.bridgePort(id)) else gone(id)
    }

    private fun relaySeen(id: String, name: String, host: String, port: Int) {
        if (!discovery.knows(id)) seen(id, name, host, port)
    }

    private fun relayGone(id: String) {
        if (!discovery.knows(id)) gone(id)
    }

    private fun seen(id: String, name: String, host: String, port: Int) {
        val old = addresses[id]
        if (old != null && (old.host != host || old.port != port)) drop(id)
        addresses[id] = Address(host, port)
        events.seen(id, name)
    }

    private fun gone(id: String) {
        addresses.remove(id)
        drop(id)
        events.gone(id)
    }

    private fun heard(peer: String, name: String, host: String?, port: Int, envelope: JsonObject) {
        if (!addresses.containsKey(peer) && host != null && port != 0) {
            addresses[peer] = Address(host, port)
            events.seen(peer, name)
        }
        events.received(peer, name, envelope)
    }

    // MARK: Sending envelopes

    // Queues an envelope; if it has an "id" the peer acknowledges it and
    // delivered fires. Returns false when the peer's address isn't known.
    fun send(peer: String, envelope: JsonObject): Boolean {
        if (!addresses.containsKey(peer)) return false
        post { sendNow(peer, envelope) }
        return true
    }

    private fun sendNow(peer: String, envelope: JsonObject) {
        val address = addresses[peer] ?: return
        val out = outbound.getOrPut(peer) { Outbound(peer, address.host, address.port).also { it.start() } }
        val id = envelope.str("id")
        if (id != null) {
            if (out.waiting.containsKey(id)) return
            out.waiting[id] = System.nanoTime()
        }
        out.write(Wire.encode(envelope))
    }

    private fun drop(peer: String) {
        outbound.remove(peer)?.cancel()
    }

    private fun dropped(out: Outbound) {
        if (outbound[out.peer] === out) outbound.remove(out.peer)
    }

    // A message not acknowledged in 15 seconds means the connection died
    // without noticing; drop it so the next send reconnects.
    private fun checkTimeouts() {
        val now = System.nanoTime()
        for ((peer, out) in outbound.entries.toList()) {
            if (out.waiting.values.any { now - it > 15_000_000_000L }) drop(peer)
        }
    }

    // MARK: Downloads

    fun download(job: Job) = post {
        val address = addresses[job.peer]
        if (address == null) {
            events.downloadFinished(job.offer, false, "They're offline")
            return@post
        }
        downloads[job.offer]?.end(false, "", report = false)
        val download = Download(job, address.host, address.port)
        downloads[job.offer] = download
        io.execute { download.run() }
    }

    fun stopDownload(offer: String, reason: String) = post { downloads[offer]?.end(false, reason) }

    // MARK: Calls and streams

    fun openMedia(peer: String, call: String, closed: () -> Unit): MediaOut? {
        val address = addresses[peer] ?: return null
        val out = MediaOut(peer, call, address.host, address.port, closed)
        io.execute { out.run() }
        return out
    }

    // MARK: - One outgoing connection per person, for messages

    private inner class Outbound(val peer: String, private val host: String, private val port: Int) {
        val waiting = HashMap<String, Long>()   // on the executor
        private val queue = LinkedBlockingQueue<ByteArray>()
        private val cancelled = AtomicBoolean(false)
        @Volatile private var socket: SSLSocket? = null
        @Volatile private var thread: Thread? = null

        fun start() = io.execute { run() }
        fun write(data: ByteArray) { queue.offer(data) }

        fun cancel() {
            if (!cancelled.compareAndSet(false, true)) return
            quietly { socket?.close() }
            thread?.interrupt()
        }

        private fun run() {
            thread = Thread.currentThread()
            try {
                val s = connect(host, port)
                socket = s
                if (cancelled.get()) return
                // Whoever answers must hold the key behind the id they announced.
                if (Identity.peerId(s) != peer) return
                val out = BufferedOutputStream(s.outputStream, 64 * 1024)
                out.write(hello())
                out.flush()
                io.execute { readAcks(s) }
                while (!cancelled.get()) {
                    out.write(queue.take())
                    while (true) out.write(queue.poll() ?: break)
                    out.flush()
                }
            } catch (_: Exception) {
            } finally {
                thread = null
                Thread.interrupted()
                cancel()
                post { dropped(this) }
            }
        }

        private fun readAcks(s: SSLSocket) {
            val lines = LineBuffer()
            val buffer = ByteArray(16 * 1024)
            try {
                val input = s.inputStream
                while (!cancelled.get()) {
                    val n = input.read(buffer)
                    if (n < 0) break
                    lines.append(buffer, 0, n)
                    while (true) {
                        val line = lines.nextLine() ?: break
                        val obj = Wire.decode(line) ?: continue
                        val id = obj.str("id")
                        if (obj.str("t") == "ack" && id != null) {
                            post { if (waiting.remove(id) != null) events.delivered(peer, id) }
                        }
                    }
                    if (lines.size > 1 shl 20) break
                }
            } catch (_: Exception) {
            } finally {
                cancel()
                post { dropped(this) }
            }
        }
    }

    // MARK: - One incoming connection: messages, a download of our files, or media

    private inner class Inbound(private val socket: SSLSocket) {
        private var peer = ""
        private var name = ""
        private var port = 0
        private var hello = false
        private val lines = LineBuffer()
        private var mediaCall: String? = null
        private val media = LineBuffer()
        private var out: OutputStream? = null

        // Serving
        private var offerId = ""
        private var serving = false
        private var complete = false
        private var error = ""
        private var base = 0L
        private val sent = AtomicLong(0)
        private val meter = SpeedMeter()
        private var ticker: ScheduledFuture<*>? = null

        fun run() {
            try {
                socket.soTimeout = 15_000
                socket.startHandshake()
                val id = Identity.peerId(socket)
                if (id == null || !Wire.isPeerId(id)) return
                peer = id
                out = socket.outputStream
                val input = socket.inputStream
                val buffer = ByteArray(64 * 1024)
                while (true) {
                    val n = input.read(buffer)
                    if (n < 0) return
                    if (mediaCall != null) {
                        media.append(buffer, 0, n)
                        if (!parseMedia()) return
                        continue
                    }
                    lines.append(buffer, 0, n)
                    while (mediaCall == null) {
                        val line = lines.nextLine() ?: break
                        val obj = Wire.decode(line) ?: return
                        if (!handle(obj)) return
                        if (serving) {
                            serve(obj)
                            return
                        }
                    }
                    if (mediaCall != null) {
                        val rest = lines.takeRest()
                        media.append(rest)
                        if (!parseMedia()) return
                    }
                    if (lines.size > Wire.MAX_LINE) return
                    if (hello) socket.soTimeout = 0
                }
            } catch (_: Exception) {
            } finally {
                finish()
            }
        }

        private fun write(bytes: ByteArray) = synchronized(this) {
            quietly { out?.write(bytes); out?.flush() }
        }

        // False closes the connection.
        private fun handle(obj: JsonObject): Boolean {
            val type = obj.str("t") ?: ""
            if (!hello) {
                if (type != "hello") return false
                name = Wire.cleanName(obj.str("name") ?: "")
                val p = obj.int("port") ?: 0
                port = if (p in 1..65535) p else 0
                hello = true
                return true
            }
            if (type == "get") {
                serving = true
                return true
            }
            if (type == "media") {
                // From here on: [type: 1 byte][length: 4 bytes, big-endian][payload].
                val call = obj.str("call")?.take(64)
                if (call.isNullOrEmpty()) return false
                mediaCall = call
                return true
            }
            val host = (socket.inetAddress as? Inet4Address)?.hostAddress
            val from = peer
            val fromName = name
            val fromPort = port
            post { heard(from, fromName, host, fromPort, obj) }
            val id = obj.str("id")
            if (!id.isNullOrEmpty()) write(Wire.encode(json("t" to "ack", "id" to id)))
            return true
        }

        private fun parseMedia(): Boolean {
            val call = mediaCall ?: return false
            while (media.size >= 5) {
                val head = media.peek(5)
                val length = ((head[1].toInt() and 0xFF) shl 24) or ((head[2].toInt() and 0xFF) shl 16) or
                    ((head[3].toInt() and 0xFF) shl 8) or (head[4].toInt() and 0xFF)
                if (length < 0 || length > 4 shl 20) return false
                if (media.size < 5 + length) return true
                media.skip(5)
                val payload = media.take(length)
                events.mediaFrame(peer, call, head[0].toInt() and 0xFF, payload)
            }
            return true
        }

        private fun serve(get: JsonObject) {
            offerId = get.str("offer") ?: ""
            // Only the person an offer was made to can download it.
            val offer = offers[offerId]
            if (offer == null || offer.peer != peer) { serving = false; return }
            val index = get.int("index") ?: -1
            val offset = get.long("offset") ?: -1
            val count = offer.entries.size
            val valid = index in 0..count && offset >= 0 &&
                (if (index < count) offset <= offer.entries[index].s else offset == 0L)
            if (!valid) { serving = false; return }
            base = offer.entries.take(index).sumOf { it.s } + offset
            ticker = exec.scheduleAtFixedRate({ tick() }, 0, 250, TimeUnit.MILLISECONDS)
            val output = socket.outputStream
            val chunk = ByteArray(1 shl 20)
            var i = index
            var off = offset
            while (i < count) {
                val entry = offer.entries[i]
                if (off == entry.s) { i++; off = 0; continue }
                val source = offer.sources[i]
                if (source.size() != entry.s) { error = "${source.name} changed after it was offered"; return }
                val stream = runCatching { source.open(off) }.getOrNull()
                if (stream == null) { error = "Can't read ${source.name}"; return }
                stream.use {
                    while (off < entry.s) {
                        if (!offers.containsKey(offerId)) { error = "Cancelled"; return }
                        val want = min(chunk.size.toLong(), entry.s - off).toInt()
                        val n = runCatching { stream.read(chunk, 0, want) }.getOrDefault(-1)
                        if (n <= 0) { error = "Can't read ${source.name}"; return }
                        try {
                            output.write(chunk, 0, n)
                        } catch (_: Exception) {
                            error = "Connection lost"
                            return
                        }
                        off += n
                        sent.addAndGet(n.toLong())
                    }
                }
                i++
                off = 0
            }
            quietly { output.flush() }
            // Everything is sent; it's complete once they hang up.
            complete = true
            quietly {
                socket.soTimeout = 60_000
                val sink = ByteArray(1024)
                while (socket.inputStream.read(sink) >= 0) continue
            }
        }

        private fun tick() {
            // A cancel on this side removes the offer; stop streaming it.
            if (!offers.containsKey(offerId)) quietly { socket.close() }
            meter.sample(base + sent.get())
            events.serveProgress(offerId, base + sent.get(), meter.bytesPerSecond)
        }

        private fun finish() {
            quietly { socket.close() }
            ticker?.cancel(false)
            mediaCall?.let { call -> val p = peer; post { events.mediaClosed(p, call) } }
            if (serving && offerId.isNotEmpty() && ticker != null) {
                val ok = complete && error.isEmpty()
                val message = if (ok) "" else error.ifEmpty { "Connection lost" }
                val done = base + sent.get()
                val offer = offerId
                post {
                    events.serveProgress(offer, done, 0.0)
                    events.serveFinished(offer, ok, message)
                }
            }
        }
    }

    // MARK: - Downloading an accepted offer

    private inner class Download(val job: Job, private val host: String, private val port: Int) {
        private var index = 0
        private var offset = 0L
        private val done = AtomicLong(0)
        private var file: OutputStream? = null
        private val meter = SpeedMeter()
        private var ticker: ScheduledFuture<*>? = null
        private val ended = AtomicBoolean(false)
        @Volatile private var socket: SSLSocket? = null

        // Where to start: the first file not fully on disk, and how much of
        // it is there as a .part.
        private fun resumePoint() {
            var total = 0L
            for ((i, entry) in job.entries.withIndex()) {
                val target = job.targets[i]
                if (target.isFile && target.length() == entry.s) {
                    total += entry.s
                    continue
                }
                val part = File(target.path + ".part")
                var have = if (part.isFile) part.length() else 0L
                if (have > entry.s) {
                    part.delete()
                    have = 0
                }
                index = i
                offset = have
                done.set(total + have)
                return
            }
            index = job.entries.size
            offset = 0
            done.set(total)
        }

        fun run() {
            resumePoint()
            ticker = exec.scheduleAtFixedRate({ tick() }, 0, 250, TimeUnit.MILLISECONDS)
            if (!openCurrent()) return
            if (index >= job.entries.size) { end(true, ""); return }
            var connected = false
            try {
                val s = connect(host, port, 15_000)
                socket = s
                connected = true
                if (ended.get()) { s.close(); return }
                if (Identity.peerId(s) != job.peer) {
                    end(false, "Someone else answered for this person; not downloading")
                    return
                }
                val out = s.outputStream
                out.write(hello())
                out.write(Wire.encode(json("t" to "get", "offer" to job.offer, "index" to index, "offset" to offset)))
                out.flush()
                val input = s.inputStream
                val buffer = ByteArray(1 shl 20)
                while (!ended.get()) {
                    val n = input.read(buffer)
                    if (n < 0) break
                    consume(buffer, n)
                }
                if (index >= job.entries.size) end(true, "") else end(false, "Connection lost")
            } catch (e: Exception) {
                val unreachable = !connected && (e is ConnectException || e is SocketTimeoutException || e is NoRouteToHostException)
                end(false, if (unreachable) "Couldn't reach them" else "Connection lost")
            }
        }

        // Opens the .part file for the current entry, finishing any that
        // are already complete (empty files, or a .part left whole).
        private fun openCurrent(): Boolean {
            while (index < job.entries.size) {
                val entry = job.entries[index]
                val target = job.targets[index]
                val part = File(target.path + ".part")
                val folder = target.parentFile
                if (folder != null && !folder.isDirectory && !folder.mkdirs()) {
                    end(false, "Can't create the folder for ${target.name}")
                    return false
                }
                if (offset == entry.s) {
                    if (!part.exists()) quietly { part.createNewFile() }
                    if (target.exists() || !part.renameTo(target)) {
                        end(false, "Can't finish ${target.name}: something with that name is already there")
                        return false
                    }
                    index++
                    offset = 0
                    continue
                }
                try {
                    RandomAccessFile(part, "rw").use { it.setLength(offset) }
                    file = BufferedOutputStream(FileOutputStream(part, true), 1 shl 20)
                } catch (_: Exception) {
                    end(false, "Can't write ${target.name}")
                    return false
                }
                return true
            }
            return true
        }

        private fun consume(data: ByteArray, count: Int) {
            var at = 0
            while (at < count && !ended.get()) {
                if (index >= job.entries.size) { end(false, "They sent more than they offered"); return }
                val entry = job.entries[index]
                val take = min((count - at).toLong(), entry.s - offset).toInt()
                try {
                    file?.write(data, at, take)
                } catch (_: Exception) {
                    end(false, "Can't write ${job.targets[index].name}: the phone may be full")
                    return
                }
                at += take
                offset += take
                done.addAndGet(take.toLong())
                if (offset == entry.s) {
                    try {
                        file?.close()
                    } catch (_: Exception) {
                        end(false, "Can't write ${job.targets[index].name}: the phone may be full")
                        return
                    }
                    file = null
                    if (!openCurrent()) return
                }
            }
            if (!ended.get() && index >= job.entries.size) end(true, "")
        }

        private fun tick() {
            meter.sample(done.get())
            events.downloadProgress(job.offer, done.get(), meter.bytesPerSecond)
        }

        fun end(ok: Boolean, error: String, report: Boolean = true) {
            if (!ended.compareAndSet(false, true)) return
            ticker?.cancel(false)
            quietly { file?.close() }
            file = null
            quietly { socket?.close() }
            val total = done.get()
            post {
                if (report) {
                    events.downloadProgress(job.offer, total, 0.0)
                    events.downloadFinished(job.offer, ok, error)
                }
                if (downloads[job.offer] === this) downloads.remove(job.offer)
            }
        }
    }

    // MARK: - Our half of a call or stream: what we send, to them

    inner class MediaOut internal constructor(
        private val peer: String,
        private val call: String,
        private val host: String,
        private val port: Int,
        private val closed: () -> Unit,
    ) {
        private val queue = LinkedBlockingQueue<Pair<Int, ByteArray>>()
        private val pending = AtomicInteger(0)
        private val picturesPending = AtomicInteger(0)
        @Volatile private var ready = false
        private val done = AtomicBoolean(false)
        @Volatile private var socket: SSLSocket? = null

        internal fun run() {
            try {
                val s = connect(host, port)
                socket = s
                if (done.get() || Identity.peerId(s) != peer) return
                val out = BufferedOutputStream(s.outputStream, 256 * 1024)
                out.write(hello())
                out.write(Wire.encode(json("t" to "media", "call" to call)))
                out.flush()
                ready = true
                val header = ByteArray(5)
                while (!done.get()) {
                    var next: Pair<Int, ByteArray>? = queue.poll(500, TimeUnit.MILLISECONDS) ?: continue
                    while (next != null) {
                        val (type, data) = next
                        header[0] = type.toByte()
                        header[1] = (data.size ushr 24).toByte()
                        header[2] = (data.size ushr 16).toByte()
                        header[3] = (data.size ushr 8).toByte()
                        header[4] = data.size.toByte()
                        out.write(header)
                        out.write(data)
                        pending.decrementAndGet()
                        if (type == PICTURE) picturesPending.decrementAndGet()
                        next = queue.poll()
                    }
                    out.flush()
                }
            } catch (_: Exception) {
            } finally {
                finish()
            }
        }

        // From any thread. Pictures are dropped while the link is backed
        // up, so they never delay the sound behind them.
        fun send(type: Int, data: ByteArray) {
            if (!ready || done.get()) return
            val picture = type == PICTURE
            if (picture && (picturesPending.get() >= 2 || pending.get() > 12)) return
            if (pending.get() > 100) return
            pending.incrementAndGet()
            if (picture) picturesPending.incrementAndGet()
            queue.offer(type to data)
        }

        fun close() {
            if (done.get()) return
            quietly { socket?.close() }
            finish()
        }

        private fun finish() {
            if (!done.compareAndSet(false, true)) return
            quietly { socket?.close() }
            closed()
        }
    }

    companion object {
        const val AUDIO = 1        // 20 ms of 48 kHz mono 16-bit PCM
        const val PICTURE = 2      // one JPEG
        const val STEREO = 3       // 20 ms of 48 kHz stereo 16-bit PCM
        const val INPUT = 4        // a mouse or key event, as JSON
    }
}
