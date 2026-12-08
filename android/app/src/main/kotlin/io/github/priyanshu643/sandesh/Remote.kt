package io.github.priyanshu643.sandesh

import android.graphics.BitmapFactory
import android.os.SystemClock
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import io.github.priyanshu643.sandesh.core.Net
import io.github.priyanshu643.sandesh.core.Wire
import io.github.priyanshu643.sandesh.core.json
import io.github.priyanshu643.sandesh.core.str
import kotlinx.serialization.json.JsonObject

// Seeing, or controlling, a friend's computer screen, only ever after they
// press Allow on their Linux Sandesh, and only until either of you ends it.
//
//   remote     us -> them   {remote, what: screen|control}
//   remote-ok  them -> us   {remote}
//   remote-no  them -> us   {remote, reason?}
//   remote-end either way   {remote}
//
// Then their screen arrives as pictures (frame 2) on a media connection
// they open, and our taps and typing go back as input events (frame 4) on
// one we open. This phone doesn't share its own screen yet, so when
// someone asks, it says it can't right now.
class RemoteManager(private val model: AppModel) {
    var state by mutableStateOf("idle")   // idle, asking, open
        private set
    var what by mutableStateOf("")
        private set
    var peer by mutableStateOf("")
        private set
    var picture by mutableStateOf<ImageBitmap?>(null)
        private set
    var message by mutableStateOf("")

    private var id = ""
    private var out: Net.MediaOut? = null
    private val wire = CallWire()
    private var timeout: Runnable? = null
    private var lastMove = 0L

    val peerName: String get() = model.nameOf(peer)
    val control: Boolean get() = what == "control"

    fun ask(peer: String, what: String) {
        if (state != "idle" || (what != "screen" && what != "control")) return
        id = Wire.newId()
        this.peer = peer
        this.what = what
        picture = null
        message = ""
        if (!model.signal(peer, json("t" to "remote", "remote" to id, "what" to what))) {
            message = "${model.nameOf(peer)} isn't around right now"
            this.peer = ""
            id = ""
            return
        }
        state = "asking"
        val task = Runnable { if (state == "asking") finish("${model.nameOf(peer)} didn't answer", tell = true) }
        timeout = task
        model.main.postDelayed(task, 65_000)
    }

    fun end() {
        if (state != "idle") finish("", tell = true)
    }

    fun signal(from: String, envelope: JsonObject) {
        val type = envelope.str("t") ?: ""
        val rid = envelope.str("remote")?.take(64) ?: return
        if (rid.isEmpty()) return
        if (type == "remote") {
            model.signal(from, json("t" to "remote-no", "remote" to rid, "reason" to "busy"))
            return
        }
        if (rid != id || from != peer) return
        when (type) {
            "remote-end" -> finish("${model.nameOf(from)} ended it", tell = false)
            "remote-no" -> if (state == "asking") {
                finish(
                    if (envelope.str("reason") == "busy") "${model.nameOf(from)} can't right now" else "${model.nameOf(from)} said no",
                    tell = false,
                )
            }
            "remote-ok" -> if (state == "asking") {
                timeout?.let { model.main.removeCallbacks(it) }
                state = "open"
                wire.reset(id, peer)
                if (what == "control") {
                    val session = id
                    out = model.net?.openMedia(peer, id) {
                        model.main.post { if (id == session && state == "open") finish("Connection lost", tell = true) }
                    }
                }
            }
        }
    }

    fun frame(from: String, rid: String, type: Int, data: ByteArray) {
        if (type != Net.PICTURE || !wire.matches(rid, from) || !wire.beginDecode()) return
        CallWire.decoder.execute {
            val bitmap = runCatching { BitmapFactory.decodeByteArray(data, 0, data.size) }.getOrNull()
            wire.endDecode()
            if (bitmap != null) {
                val image = bitmap.asImageBitmap()
                model.main.post { if (id == rid && state == "open") picture = image }
            }
        }
    }

    fun mediaClosed(from: String, rid: String) {
        if (state == "open" && rid == id && from == peer) finish("Connection lost", tell = true)
    }

    fun peerGone(id: String) {
        if (id == peer && state != "idle") finish("${model.nameOf(id)} went away", tell = false)
    }

    // MARK: Input, with x and y from 0 to 1 across their screen

    private fun input(event: JsonObject) {
        if (control) out?.send(Net.INPUT, event.toString().toByteArray())
    }

    fun move(x: Float, y: Float, force: Boolean = false) {
        val now = SystemClock.elapsedRealtime()
        if (!force && now - lastMove < 16) return
        lastMove = now
        input(json("k" to "move", "x" to x.coerceIn(0f, 1f).toDouble(), "y" to y.coerceIn(0f, 1f).toDouble()))
    }

    fun button(which: Int, down: Boolean) = input(json("k" to "button", "b" to which, "down" to down))

    fun click(x: Float, y: Float, which: Int = 1) {
        move(x, y, force = true)
        button(which, true)
        button(which, false)
    }

    fun scroll(notches: Float) = input(json("k" to "scroll", "dy" to notches.toDouble()))

    fun key(name: String, mods: List<String> = emptyList()) = input(json("k" to "key", "name" to name, "mods" to mods))

    fun text(text: String) {
        if (text.isNotEmpty()) input(json("k" to "text", "text" to text.take(64)))
    }

    private fun finish(text: String, tell: Boolean) {
        if (tell && peer.isNotEmpty()) model.signal(peer, json("t" to "remote-end", "remote" to id))
        timeout?.let { model.main.removeCallbacks(it) }
        out?.close()
        out = null
        wire.reset("", "")
        id = ""
        peer = ""
        picture = null
        state = "idle"
        message = text
    }
}
