package io.github.priyanshu643.sandesh.core

import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.Inet4Address
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit

// Finds Sandesh users on the same Wi-Fi. Every two seconds this phone
// broadcasts a small beacon (as the Linux app does) and also sends a
// "probe" straight to everyone it already knows, which they answer with a
// beacon. Some routers drop broadcasts, so every ten seconds it probes each
// address on its network too. A person not heard from for seven seconds is
// gone.
//
// Runs on the network executor; the socket is read on its own thread.
class Discovery(
    private val id: String,
    private val exec: ScheduledExecutorService,
    private val onSeen: (id: String, name: String, host: String, port: Int) -> Unit,
    private val onGone: (id: String) -> Unit,
    private val udpPort: Int = Wire.PORT,
) {
    var name = ""
    var tcpPort = 0

    // Which ways to find people (all on the executor): broadcasts and probes
    // on the local network, Tailscale's 100.64.0.0/10, and addresses to probe
    // directly every two seconds. Anything heard from a way that's off is
    // ignored, unless it comes from one of the direct addresses.
    var lan = true
    var tailscale = true
    var targets: List<String> = emptyList()
    var onTailnet: (host: String) -> Unit = {}

    fun knows(peer: String) = sightings.containsKey(peer)

    private data class Sighting(val name: String, val host: String, val port: Int, var last: Long)

    private var socket: DatagramSocket? = null
    private var timer: ScheduledFuture<*>? = null
    private var ticks = 0
    private val sightings = HashMap<String, Sighting>()

    val running: Boolean get() = socket != null

    fun start() {
        stop(sayBye = false)
        val s = runCatching {
            DatagramSocket(null).apply {
                reuseAddress = true
                broadcast = true
                bind(InetSocketAddress(udpPort))
            }
        }.getOrNull() ?: return
        socket = s
        Thread({ read(s) }, "sandesh-discovery").apply { isDaemon = true }.start()
        ticks = 0
        timer = exec.scheduleWithFixedDelay({ tick() }, 0, 2, TimeUnit.SECONDS)
    }

    fun stop(sayBye: Boolean) {
        val s = socket
        if (sayBye && s != null) {
            val bye = packet("bye")
            broadcast(bye)
            for (sighting in sightings.values) send(bye, sighting.host)
            for (target in targets) send(bye, target)
        }
        timer?.cancel(false)
        timer = null
        socket = null
        s?.close()
        for (peer in sightings.keys.toList()) onGone(peer)
        sightings.clear()
    }

    fun probeNow() {
        if (socket != null) quietly { exec.execute { announce(probe = true) } }
    }

    private fun packet(type: String): ByteArray =
        Wire.encode(json("app" to "sandesh", "v" to Wire.VERSION, "t" to type, "id" to id, "name" to name, "port" to tcpPort))

    private fun tick() {
        try {
            announce(probe = ticks == 0)
            if (ticks % 5 == 0) sweep()
            ticks++
            expire()
        } catch (_: Exception) {
        }
    }

    private fun announce(probe: Boolean) {
        if (socket == null || name.isEmpty() || tcpPort == 0) return
        broadcast(packet(if (probe) "probe" else "beacon"))
        val ask = packet("probe")
        val asked = HashSet<String>()
        for (sighting in sightings.values) if (asked.add(sighting.host)) send(ask, sighting.host)
        for (target in targets) if (asked.add(target)) send(ask, target)
    }

    // A probe to every address nearby, for networks that drop broadcasts.
    private fun sweep() {
        if (!lan || socket == null || name.isEmpty() || tcpPort == 0) return
        val data = packet("probe")
        val sent = HashSet<Int>()
        for ((address, prefix) in networks()) {
            // A /24 is 254 tiny packets. Bigger networks get the /24 around
            // this phone's own address, which is where people almost always are.
            val bits = if (prefix < 22) 24 else prefix
            val mask = if (bits == 0) 0 else (-1 shl (32 - bits))
            val base = address and mask
            val last = base or mask.inv()
            var host = base + 1
            while (host < last) {
                if (host != address && sent.add(host)) send(data, host)
                host++
            }
        }
    }

    private fun broadcast(data: ByteArray) {
        if (!lan) return
        send(data, -1) // 255.255.255.255
        for ((address, prefix) in networks()) {
            if (prefix in 1..30) send(data, address or (-1 ushr prefix))
        }
    }

    private fun read(s: DatagramSocket) {
        val buffer = ByteArray(4096)
        while (!s.isClosed) {
            val packet = DatagramPacket(buffer, buffer.size)
            try {
                s.receive(packet)
            } catch (_: Exception) {
                return
            }
            val host = (packet.address as? Inet4Address)?.hostAddress ?: continue
            val data = packet.data.copyOfRange(packet.offset, packet.offset + packet.length)
            quietly { exec.execute { if (socket === s) handle(data, host) } }
        }
    }

    private fun handle(data: ByteArray, host: String) {
        val obj = Wire.decode(data.dropLastWhile { it == '\n'.code.toByte() }.toByteArray()) ?: return
        if (obj.str("app") != "sandesh") return
        val peer = obj.str("id") ?: return
        if (peer == id || !Wire.isPeerId(peer)) return
        if (host !in targets && (if (isTailnet(host)) !tailscale else !lan)) return
        val type = obj.str("t") ?: ""
        if (type == "bye") {
            if (sightings.remove(peer) != null) onGone(peer)
            return
        }
        if (type == "probe" && name.isNotEmpty() && tcpPort != 0) send(packet("beacon"), host)
        val name = Wire.cleanName(obj.str("name") ?: "")
        val port = obj.int("port") ?: return
        if (name.isEmpty() || port <= 0 || port > 65535) return
        val now = System.nanoTime()
        val old = sightings[peer]
        // Heard over two paths (Wi-Fi and Tailscale)? Stick to the local
        // network, and only switch when the current path goes quiet.
        if (old != null && old.host != host) {
            val better = isTailnet(old.host) && !isTailnet(host)
            val stale = now - old.last > 5_000_000_000L
            if (!better && !stale) return
        }
        sightings[peer] = Sighting(name, host, port, now)
        if (old == null || old.name != name || old.host != host || old.port != port) {
            if (isTailnet(host)) onTailnet(host)
            onSeen(peer, name, host, port)
        }
    }

    private fun expire() {
        val now = System.nanoTime()
        val stale = sightings.filter { now - it.value.last > 7_000_000_000L }.keys
        for (peer in stale) {
            sightings.remove(peer)
            onGone(peer)
        }
    }

    private fun send(data: ByteArray, host: String) {
        quietly { send(data, ipv4(InetAddress.getByName(host))) }
    }

    private fun send(data: ByteArray, ip: Int) {
        val s = socket ?: return
        quietly {
            val address = InetAddress.getByAddress(
                byteArrayOf((ip ushr 24).toByte(), (ip ushr 16).toByte(), (ip ushr 8).toByte(), ip.toByte()),
            )
            s.send(DatagramPacket(data, data.size, address, udpPort))
        }
    }

    companion object {
        private val skipped = listOf("rmnet", "ccmni", "pdp", "v4-", "dummy", "tun", "ppp", "ipsec", "docker", "veth", "br-", "virbr")

        fun ipv4(address: InetAddress): Int {
            val b = address.address
            return ((b[0].toInt() and 0xFF) shl 24) or ((b[1].toInt() and 0xFF) shl 16) or
                ((b[2].toInt() and 0xFF) shl 8) or (b[3].toInt() and 0xFF)
        }

        // This device's IPv4 networks (Wi-Fi, its own hotspot, Ethernet), as
        // (address, prefix length); never mobile data.
        fun networks(): List<Pair<Int, Int>> {
            val result = ArrayList<Pair<Int, Int>>()
            val interfaces = runCatching { NetworkInterface.getNetworkInterfaces()?.toList() }.getOrNull() ?: return result
            for (nif in interfaces) {
                val up = runCatching { nif.isUp && !nif.isLoopback && !nif.isPointToPoint }.getOrDefault(false)
                if (!up || skipped.any { nif.name.startsWith(it) }) continue
                for (a in nif.interfaceAddresses) {
                    val inet = a.address as? Inet4Address ?: continue
                    val ip = ipv4(inet)
                    if (ip ushr 16 == 0xA9FE) continue // 169.254: no real network here
                    result.add(ip to a.networkPrefixLength.toInt())
                }
            }
            return result
        }

        fun isTailnet(host: String): Boolean {
            val parts = host.split(".").mapNotNull { it.toIntOrNull() }
            return parts.size == 4 && parts[0] == 100 && parts[1] in 64..127
        }

        fun string(ip: Int) = "${ip ushr 24 and 0xFF}.${ip ushr 16 and 0xFF}.${ip ushr 8 and 0xFF}.${ip and 0xFF}"
    }
}
