package io.github.priyanshu643.sandesh.core

import kotlinx.serialization.json.JsonObject
import java.io.ByteArrayInputStream
import java.io.File
import java.nio.file.Files
import java.security.Signature
import java.util.concurrent.CountDownLatch
import java.util.concurrent.LinkedBlockingQueue
import java.util.concurrent.TimeUnit
import kotlin.random.Random
import kotlin.test.AfterTest
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class NetTest {
    private val temp: File = Files.createTempDirectory("sandesh-test").toFile()
    private val nets = ArrayList<Net>()

    @AfterTest
    fun cleanUp() {
        nets.forEach { it.shutdown() }
        temp.deleteRecursively()
    }

    // Everything a Net tells us, in order.
    class Recorder : Net.Events {
        val log = LinkedBlockingQueue<Pair<String, Any>>()
        override fun seen(id: String, name: String) { log.add("seen" to id) }
        override fun received(peer: String, name: String, envelope: JsonObject) { log.add("received" to envelope) }
        override fun delivered(peer: String, id: String) { log.add("delivered" to id) }
        override fun serveFinished(offer: String, ok: Boolean, error: String) { log.add("served" to (ok to error)) }
        override fun downloadFinished(offer: String, ok: Boolean, error: String) { log.add("downloaded" to (ok to error)) }
        override fun mediaFrame(peer: String, call: String, type: Int, data: ByteArray) { log.add("frame" to (type to data)) }
        override fun mediaClosed(peer: String, call: String) { log.add("mediaClosed" to call) }

        fun next(kind: String, seconds: Long = 10): Any {
            val deadline = System.nanoTime() + seconds * 1_000_000_000
            while (true) {
                val left = deadline - System.nanoTime()
                val item = log.poll(left.coerceAtLeast(0), TimeUnit.NANOSECONDS) ?: error("No $kind within $seconds s")
                if (item.first == kind) return item.second
            }
        }
    }

    private fun peer(name: String): Pair<Net, Recorder> {
        val recorder = Recorder()
        val net = Net(Identity.load(File(temp, name)), recorder, ports = listOf(0), useDiscovery = false)
        nets.add(net)
        net.setName(name)
        net.start()
        // Wait for the listener.
        repeat(100) { if (net.port == 0) Thread.sleep(20) }
        return net to recorder
    }

    private fun introduce(a: Net, b: Net) {
        a.learn(b.identity.id, "", "127.0.0.1", b.port)
        b.learn(a.identity.id, "", "127.0.0.1", a.port)
    }

    @Test
    fun identityIsStableAndSelfSigned() {
        val dir = File(temp, "me")
        val first = Identity.load(dir)
        val again = Identity.load(dir)
        assertEquals(first.id, again.id)
        assertTrue(Wire.isPeerId(first.id))
        first.certificate.verify(first.certificate.publicKey)
        val signer = Signature.getInstance("SHA256withECDSA")
        signer.initSign(again.privateKey)
        signer.update(byteArrayOf(1, 2, 3))
        val signature = signer.sign()
        val verifier = Signature.getInstance("SHA256withECDSA")
        verifier.initVerify(first.certificate.publicKey)
        verifier.update(byteArrayOf(1, 2, 3))
        assertTrue(verifier.verify(signature))
    }

    @Test
    fun safetyCodeMatchesLinuxAndIphone() {
        val a = "a".repeat(64)
        val b = "0123456789abcdef".repeat(4)
        val expected = "27096 11918 07029 57512 51443 42844 47266 21146 27461 40519 24514 36283"
        assertEquals(expected, Wire.safetyCode(a, b))
        assertEquals(expected, Wire.safetyCode(b, a))
    }

    @Test
    fun rejectsUnsafePaths() {
        assertNull(Wire.entries(Wire.entriesToJson(listOf(Entry("../evil", 1)))))
        assertNull(Wire.entries(Wire.entriesToJson(listOf(Entry("/etc/passwd", 1)))))
        assertNull(Wire.entries(Wire.entriesToJson(listOf(Entry("a", 1), Entry("a/b", 1)))))
        assertNull(Wire.entries(Wire.entriesToJson(listOf(Entry("a/b", 1), Entry("a", 1)))))
        assertNotNull(Wire.entries(Wire.entriesToJson(listOf(Entry("Game/a.bin", 1), Entry("Game/b/c.txt", 0)))))
        assertEquals("Ana Lavi", Wire.cleanName("  Ana\u0000\n  Lavi "))
        assertTrue(Wire.isGroupId(Wire.newId()))
    }

    @Test
    fun plansUniqueTargets() {
        val root = File(temp, "downloads").apply { mkdirs() }
        File(root, "photo.jpg").writeText("x")
        File(root, "Game").mkdirs()
        val targets = Wire.planTargets(root, listOf(Entry("photo.jpg", 1), Entry("Game/a", 1), Entry("Game/b", 1)), emptySet())
        assertEquals(listOf("photo (2).jpg", "Game (2)/a", "Game (2)/b"), targets)
    }

    @Test
    fun messagesAreDeliveredAndAcknowledged() {
        val (a, ra) = peer("Ana")
        val (b, rb) = peer("Lavi")
        introduce(a, b)
        ra.next("seen")
        assertTrue(a.send(b.identity.id, json("t" to "msg", "id" to "m1", "text" to "namaste 🙏", "ts" to nowMs())))
        val got = rb.next("received") as JsonObject
        assertEquals("namaste 🙏", got.str("text"))
        assertEquals("m1", ra.next("delivered"))
        // Sending the same id again while it's in flight is a no-op; a new one goes through.
        assertTrue(a.send(b.identity.id, json("t" to "msg", "id" to "m2", "text" to "again")))
        assertEquals("again", (rb.next("received") as JsonObject).str("text"))
        assertFalse(a.send("f".repeat(64), json("t" to "msg")))
    }

    @Test
    fun someoneElseCantAnswerForAPerson() {
        val (a, ra) = peer("Ana")
        val (b, rb) = peer("Lavi")
        val (c, _) = peer("Mallory")
        // Ana thinks Lavi is at Mallory's address.
        a.learn(b.identity.id, "Lavi", "127.0.0.1", c.port)
        ra.next("seen")
        a.send(b.identity.id, json("t" to "msg", "id" to "secret", "text" to "hi"))
        Thread.sleep(1500)
        assertTrue(ra.log.none { it.first == "delivered" })
        assertTrue(rb.log.none { it.first == "received" })
    }

    @Test
    fun filesDownloadAndResume() {
        val (a, ra) = peer("Ana")
        val (b, rb) = peer("Lavi")
        introduce(a, b)
        ra.next("seen")
        rb.next("seen")
        val folder = File(temp, "send/Game").apply { mkdirs() }
        val big = Random(7).nextBytes(3_500_000)
        File(folder, "data.bin").writeBytes(big)
        File(folder, "empty.txt").writeBytes(ByteArray(0))
        val note = File(temp, "send/note.txt").apply { writeText("hello") }
        val entries = listOf(Entry("Game/data.bin", big.size.toLong()), Entry("Game/empty.txt", 0), Entry("note.txt", 5))
        val sources = listOf(FileSource(File(folder, "data.bin")), FileSource(File(folder, "empty.txt")), FileSource(note))
        val offer = Wire.newId()
        a.offers[offer] = Net.Offer(b.identity.id, entries, sources)

        val root = File(temp, "got").apply { mkdirs() }
        val targets = Wire.planTargets(root, entries, emptySet()).map { File(root, it) }
        // Half of the big file is already there from an earlier try.
        targets[0].parentFile.mkdirs()
        File(targets[0].path + ".part").writeBytes(big.copyOfRange(0, 1_000_000))
        b.download(Net.Job(offer, a.identity.id, entries, targets))
        assertEquals(true to "", rb.next("downloaded"))
        assertEquals(true to "", ra.next("served"))
        assertContentEquals(big, targets[0].readBytes())
        assertEquals(0, targets[1].length())
        assertEquals("hello", targets[2].readText())
        assertFalse(File(targets[0].path + ".part").exists())
    }

    @Test
    fun onlyTheRecipientCanDownload() {
        val (a, ra) = peer("Ana")
        val (b, _) = peer("Lavi")
        val (c, rc) = peer("Mallory")
        introduce(a, b)
        introduce(a, c)
        ra.next("seen")
        val file = File(temp, "secret.txt").apply { writeText("secret") }
        val offer = Wire.newId()
        a.offers[offer] = Net.Offer(b.identity.id, listOf(Entry("secret.txt", 6)), listOf(FileSource(file)))
        val target = File(temp, "stolen/secret.txt")
        c.download(Net.Job(offer, a.identity.id, listOf(Entry("secret.txt", 6)), listOf(target)))
        val (ok, _) = rc.next("downloaded") as Pair<*, *>
        assertEquals(false, ok)
        assertFalse(target.exists())
    }

    @Test
    fun mediaFramesArriveInOrder() {
        val (a, ra) = peer("Ana")
        val (b, rb) = peer("Lavi")
        introduce(a, b)
        ra.next("seen")
        val closed = CountDownLatch(1)
        val out = assertNotNull(a.openMedia(b.identity.id, "call-1") { closed.countDown() })
        // Frames sent before the connection is up are dropped; wait for it.
        Thread.sleep(800)
        val pcm = ByteArray(1920) { it.toByte() }
        out.send(Net.AUDIO, pcm)
        out.send(Net.PICTURE, byteArrayOf(9, 9, 9))
        val (t1, d1) = rb.next("frame") as Pair<*, *>
        assertEquals(Net.AUDIO, t1)
        assertContentEquals(pcm, d1 as ByteArray)
        val (t2, _) = rb.next("frame") as Pair<*, *>
        assertEquals(Net.PICTURE, t2)
        out.close()
        assertTrue(closed.await(5, TimeUnit.SECONDS))
        assertEquals("call-1", rb.next("mediaClosed"))
    }

    @Test
    fun reachesThroughRelay() {
        val script = File("../../relay/sandesh-relay").canonicalFile
        val python = listOf("/usr/bin/python3", "/usr/local/bin/python3").firstOrNull { File(it).canExecute() }
        if (!script.isFile || python == null) return
        val port = 40000 + Random.nextInt(20000)
        val relay = ProcessBuilder(python, script.path, "--port", port.toString(), "--data", File(temp, "relay").path, "--host", "127.0.0.1")
            .redirectErrorStream(true).start()
        try {
            val output = relay.inputStream.bufferedReader()
            var link: String? = null
            val deadline = System.currentTimeMillis() + 15_000
            while (link == null && System.currentTimeMillis() < deadline) {
                val line = output.readLine() ?: break
                link = Regex("sandesh://\\S+").find(line)?.value
            }
            val info = assertNotNull(Relay.Info.parse(assertNotNull(link)))
            val (a, ra) = peer("Ana")
            val (b, rb) = peer("Lavi")
            a.configure(lan = false, tailscale = false, targets = emptyList(), relayInfo = info, relayOn = true)
            b.configure(lan = false, tailscale = false, targets = emptyList(), relayInfo = info, relayOn = true)
            assertEquals(b.identity.id, ra.next("seen", 15))
            a.send(b.identity.id, json("t" to "msg", "id" to "r1", "text" to "through the relay"))
            assertEquals("through the relay", (rb.next("received", 15) as JsonObject).str("text"))
            assertEquals("r1", ra.next("delivered", 15))
        } finally {
            relay.destroy()
        }
    }

    @Test
    fun parsesRelayLinks() {
        val pin = "ab".repeat(32)
        assertEquals(Relay.Info("relay.example.com", 53400, "k/y+=", pin), Relay.Info.parse("sandesh://relay?host=relay.example.com&port=53400&key=k%2Fy%2B%3D&pin=$pin"))
        assertNull(Relay.Info.parse("https://relay?host=x&port=1&key=k&pin=$pin"))
        assertNull(Relay.Info.parse("sandesh://relay?host=x&port=1&key=k&pin=short"))
    }

    @Test
    fun lineBufferSplitsAndFrames() {
        val lines = LineBuffer()
        lines.append("{\"a\":1}\n{\"b\"".toByteArray())
        assertEquals("{\"a\":1}", String(lines.nextLine()!!))
        assertNull(lines.nextLine())
        lines.append(":2}\nrest".toByteArray())
        assertEquals("{\"b\":2}", String(lines.nextLine()!!))
        assertEquals("rest", String(lines.takeRest()))
        val big = ByteArrayInputStream(ByteArray(200_000) { 'x'.code.toByte() }).readBytes()
        lines.append(big)
        lines.append("\n".toByteArray())
        assertEquals(200_000, lines.nextLine()!!.size)
    }
}
