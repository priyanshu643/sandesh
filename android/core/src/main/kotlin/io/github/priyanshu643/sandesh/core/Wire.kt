package io.github.priyanshu643.sandesh.core

import kotlinx.serialization.Serializable
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonNull
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import kotlinx.serialization.json.booleanOrNull
import java.io.File
import java.security.MessageDigest
import java.util.Locale
import java.util.UUID
import kotlin.math.max
import kotlin.math.round

// The same wire format as Sandesh on Linux and iPhone: TLS 1.3 between
// self-signed certificates, a person's id is the SHA-256 of their
// certificate, control traffic is one JSON object per line, and a download
// is a "get" line followed by the raw bytes of the offered files, back to back.
object Wire {
    const val PORT = 53317
    const val FALLBACK_PORT = 47100
    const val VERSION = 1
    const val MAX_LINE = 48 * 1024 * 1024
    const val MAX_FILES = 250_000
    const val MAX_TEXT = 64 * 1024

    fun encode(obj: JsonObject): ByteArray = (obj.toString() + "\n").toByteArray(Charsets.UTF_8)

    fun decode(line: ByteArray): JsonObject? =
        runCatching { Json.parseToJsonElement(String(line, Charsets.UTF_8)) as? JsonObject }.getOrNull()

    fun hex(bytes: ByteArray): String {
        val digits = "0123456789abcdef"
        val out = StringBuilder(bytes.size * 2)
        for (b in bytes) {
            val v = b.toInt() and 0xFF
            out.append(digits[v shr 4]).append(digits[v and 0xF])
        }
        return out.toString()
    }

    fun sha256(bytes: ByteArray): ByteArray = MessageDigest.getInstance("SHA-256").digest(bytes)

    fun fingerprint(certificate: ByteArray): String = hex(sha256(certificate))

    fun isPeerId(id: String): Boolean = id.length == 64 && id.all { it in '0'..'9' || it in 'a'..'f' }

    // A group is named by a random lowercase UUID.
    fun isGroupId(id: String): Boolean {
        val parts = id.split("-")
        return parts.map { it.length } == listOf(8, 4, 4, 4, 12) && id.all { it == '-' || it in '0'..'9' || it in 'a'..'f' }
    }

    fun newId(): String = UUID.randomUUID().toString().lowercase(Locale.ROOT)

    fun cleanName(name: String): String {
        val visible = StringBuilder()
        var i = 0
        while (i < name.length) {
            val cp = name.codePointAt(i)
            i += Character.charCount(cp)
            if (Character.getType(cp) == Character.CONTROL.toInt()) continue
            if (cp in 0xFDD0..0xFDEF || (cp and 0xFFFE) == 0xFFFE) continue
            visible.appendCodePoint(cp)
        }
        val words = visible.split(Regex("\\s+")).filter { it.isNotEmpty() }
        var joined = words.joinToString(" ")
        if (joined.length > 32) {
            joined = joined.substring(0, 32)
            if (Character.isHighSurrogate(joined.last())) joined = joined.dropLast(1)
        }
        return joined.trim()
    }

    fun isSafeRelativePath(path: String): Boolean {
        if (path.isEmpty() || path.toByteArray().size > 4096 || path.startsWith("/") || path.contains('\u0000')) return false
        for (part in path.split("/")) {
            if (part.isEmpty() || part == "." || part == ".." || part.toByteArray().size > 255) return false
            if (part.any { Character.getType(it) == Character.CONTROL.toInt() }) return false
        }
        return true
    }

    fun entriesToJson(entries: List<Entry>): JsonArray =
        JsonArray(entries.map { json("p" to it.p, "s" to it.s) })

    // Rejects anything a hostile peer could use to write outside the
    // download folder or to make one file collide with another's folder.
    fun entries(value: JsonElement?): List<Entry>? {
        val array = value as? JsonArray ?: return null
        if (array.isEmpty() || array.size > MAX_FILES) return null
        val files = HashSet<String>()
        val folders = HashSet<String>()
        val result = ArrayList<Entry>(array.size)
        for (item in array) {
            val obj = item as? JsonObject ?: return null
            val path = obj.str("p") ?: return null
            val size = obj.long("s") ?: return null
            if (!isSafeRelativePath(path) || path in files || path in folders) return null
            var ancestor = path
            while (true) {
                val slash = ancestor.lastIndexOf('/')
                if (slash < 0) break
                ancestor = ancestor.substring(0, slash)
                if (ancestor in files) return null
                folders.add(ancestor)
            }
            files.add(path)
            result.add(Entry(path, size))
        }
        return result
    }

    fun describe(entries: List<Entry>): String {
        val tops = entries.map { it.p.substringBefore('/') }.toSortedSet().toList()
        if (tops.size == 1) return tops[0]
        return "${tops[0]} and ${tops.size - 1} more"
    }

    // Paths under root, with each top-level name made unique ("Game (2)")
    // so a download never lands on something already there.
    fun planTargets(root: File, entries: List<Entry>, reserved: Set<String>): List<String> {
        val renamed = HashMap<String, String>()
        return entries.map { entry ->
            val top = entry.p.substringBefore('/')
            val rest = entry.p.substring(top.length)
            val chosen = renamed.getOrPut(top) {
                val isFolder = rest.isNotEmpty()
                var candidate = top
                var n = 2
                while (candidate in reserved || renamed.containsValue(candidate) ||
                    File(root, candidate).exists() || File(root, "$candidate.part").exists()
                ) {
                    candidate = numbered(top, isFolder, n)
                    n += 1
                }
                candidate
            }
            chosen + rest
        }
    }

    private fun numbered(name: String, isFolder: Boolean, n: Int): String {
        val dot = name.indexOf('.', 1)
        if (!isFolder && dot > 0) return "${name.substring(0, dot)} ($n)${name.substring(dot)}"
        return "$name ($n)"
    }

    // Sixty digits both people see the same if nobody is in between; the
    // Linux and iPhone apps work them out the same way.
    fun safetyCode(me: String, peer: String): String {
        val joined = if (me < peer) me + peer else peer + me
        val hash = sha256(joined.toByteArray())
        return (0 until 12).joinToString(" ") { i ->
            val v = ((hash[2 * i].toInt() and 0xFF) shl 8) or (hash[2 * i + 1].toInt() and 0xFF)
            String.format(Locale.ROOT, "%05d", v)
        }
    }
}

@Serializable
data class Member(val id: String, val name: String)

@Serializable
data class Entry(val p: String, val s: Long)   // p: relative, '/'-separated; the first part is the top-level name

// JSON helpers: reading what a peer sent without trusting its shape.
fun JsonObject.str(key: String): String? = (this[key] as? JsonPrimitive)?.takeIf { it.isString }?.content

fun JsonObject.bool(key: String): Boolean? = (this[key] as? JsonPrimitive)?.takeIf { !it.isString }?.booleanOrNull

fun JsonObject.double(key: String): Double? {
    val p = this[key] as? JsonPrimitive ?: return null
    if (p.isString || p is JsonNull) return null
    return p.content.toDoubleOrNull()?.takeIf { it.isFinite() }
}

// A whole, non-negative number that a double can hold exactly.
fun JsonObject.long(key: String): Long? {
    val d = double(key) ?: return null
    if (d < 0 || d > 9_007_199_254_740_992.0 || d != round(d)) return null
    return d.toLong()
}

fun JsonObject.int(key: String): Int? {
    val d = double(key) ?: return null
    if (d != round(d) || d < Int.MIN_VALUE || d > Int.MAX_VALUE) return null
    return d.toInt()
}

fun JsonObject.obj(key: String): JsonObject? = this[key] as? JsonObject
fun JsonObject.arr(key: String): JsonArray? = this[key] as? JsonArray

fun toJson(value: Any?): JsonElement = when (value) {
    null -> JsonNull
    is JsonElement -> value
    is String -> JsonPrimitive(value)
    is Boolean -> JsonPrimitive(value)
    is Number -> JsonPrimitive(value)
    is Map<*, *> -> JsonObject(value.entries.associate { (k, v) -> k.toString() to toJson(v) })
    is Iterable<*> -> JsonArray(value.map { toJson(it) })
    else -> JsonPrimitive(value.toString())
}

fun json(vararg pairs: Pair<String, Any?>): JsonObject = JsonObject(pairs.associate { (k, v) -> k to toJson(v) })

operator fun JsonObject.plus(other: JsonObject): JsonObject = JsonObject(LinkedHashMap(this).apply { putAll(other) })

// Splits a byte stream into lines.
class LineBuffer {
    private var data = ByteArray(64 * 1024)
    private var start = 0
    private var end = 0
    val size: Int get() = end - start

    fun append(bytes: ByteArray, offset: Int = 0, length: Int = bytes.size) {
        if (end + length > data.size) {
            val live = end - start
            if (live + length <= data.size && start > 0) {
                System.arraycopy(data, start, data, 0, live)
            } else {
                val bigger = ByteArray(max(data.size * 2, live + length))
                System.arraycopy(data, start, bigger, 0, live)
                data = bigger
            }
            start = 0
            end = live
        }
        System.arraycopy(bytes, offset, data, end, length)
        end += length
    }

    fun nextLine(): ByteArray? {
        for (i in start until end) {
            if (data[i] == '\n'.code.toByte()) {
                val line = data.copyOfRange(start, i)
                start = i + 1
                if (start == end) { start = 0; end = 0 }
                return line
            }
        }
        return null
    }

    fun takeRest(): ByteArray {
        val rest = data.copyOfRange(start, end)
        start = 0
        end = 0
        return rest
    }

    // For framed data: look at, skip or take the first count bytes.
    fun peek(count: Int): ByteArray = data.copyOfRange(start, start + count)

    fun skip(count: Int) {
        start += count
        if (start >= end) { start = 0; end = 0 }
    }

    fun take(count: Int): ByteArray = peek(count).also { skip(count) }
}

// Speed over the last two seconds.
class SpeedMeter {
    private val samples = ArrayDeque<Pair<Long, Long>>()   // (nanos, bytes)

    fun sample(bytes: Long, now: Long = System.nanoTime()) {
        samples.addLast(now to bytes)
        while (samples.size > 2 && now - samples.first().first > 2_000_000_000L) samples.removeFirst()
    }

    val bytesPerSecond: Double
        get() {
            if (samples.isEmpty()) return 0.0
            val (t0, b0) = samples.first()
            val (t1, b1) = samples.last()
            val seconds = (t1 - t0) / 1e9
            if (seconds <= 0.2) return 0.0
            return max(0.0, (b1 - b0) / seconds)
        }
}

object Format {
    fun size(bytes: Long): String {
        if (bytes < 1000) return if (bytes == 1L) "1 byte" else "$bytes bytes"
        val units = listOf("KB", "MB", "GB", "TB")
        var value = bytes / 1000.0
        var unit = 0
        while (value >= 1000 && unit < units.size - 1) {
            value /= 1000
            unit++
        }
        val text = if (value >= 100 || unit == 0) String.format(Locale.ROOT, "%.0f", value)
        else String.format(Locale.ROOT, "%.1f", value)
        return "$text ${units[unit]}"
    }

    fun speed(bytesPerSecond: Double): String {
        val mb = bytesPerSecond / 1_000_000
        val mbps = bytesPerSecond * 8 / 1_000_000
        return if (mb >= 10) String.format(Locale.ROOT, "%.0f MB/s · %.0f Mbps", mb, mbps)
        else String.format(Locale.ROOT, "%.1f MB/s · %.0f Mbps", mb, mbps)
    }

    fun eta(remaining: Long, speed: Double): String {
        if (speed <= 1000) return ""
        val seconds = remaining / speed
        return when {
            seconds < 60 -> "${max(1, seconds.toInt())} s left"
            seconds < 3600 -> "${(seconds / 60).toInt()} min left"
            else -> String.format(Locale.ROOT, "%.1f h left", seconds / 3600)
        }
    }
}

fun nowMs(): Long = System.currentTimeMillis()

// For clean-up and best-effort work whose failure changes nothing.
inline fun quietly(block: () -> Unit) {
    try {
        block()
    } catch (_: Exception) {
    }
}
