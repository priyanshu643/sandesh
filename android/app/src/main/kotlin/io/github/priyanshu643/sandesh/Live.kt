package io.github.priyanshu643.sandesh

import android.graphics.BitmapFactory
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import io.github.priyanshu643.sandesh.core.Net
import io.github.priyanshu643.sandesh.core.Wire
import io.github.priyanshu643.sandesh.core.json
import io.github.priyanshu643.sandesh.core.str
import kotlinx.serialization.json.JsonObject
import java.util.concurrent.ArrayBlockingQueue
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean

// Watching someone go live from their Linux Sandesh: their screen with its
// sound, or a video or song they play for everyone. They announce it with
// "live"; joining asks them to open a media connection to us, which then
// carries frames of
//   2 = a JPEG picture
//   3 = 20 ms of 48 kHz stereo 16-bit audio
class LiveManager(private val model: AppModel) {
    data class Offer(val id: String, val host: String, val title: String, val kind: String, val since: Long)

    val offers = mutableStateMapOf<String, Offer>()   // by host
    var watching by mutableStateOf<Offer?>(null)
        private set
    var image by mutableStateOf<ImageBitmap?>(null)
        private set
    var message by mutableStateOf("")

    private val audio = LiveAudio()
    private val wire = CallWire()
    private val heard = AtomicBoolean(false)
    private var timeout: Runnable? = null

    val available: List<Offer> get() = offers.values.sortedByDescending { it.since }

    fun signal(from: String, envelope: JsonObject) {
        val type = envelope.str("t") ?: ""
        val id = envelope.str("live")?.take(64) ?: return
        if (id.isEmpty()) return
        when (type) {
            "live" -> {
                val kind = envelope.str("kind") ?: ""
                if (kind !in listOf("screen", "video", "music")) return
                val fresh = offers[from]?.id != id
                val offer = Offer(id, from, Wire.cleanName(envelope.str("title") ?: ""), kind, System.currentTimeMillis())
                offers[from] = offer
                if (fresh && model.peers[from]?.blocked != true) {
                    model.notifier.post(
                        Notifier.LIVE, "live-$from", "${model.nameOf(from)} is live",
                        "${offer.title} · Tap to watch", Notifier.Kind.Chat("live:$id"),
                    )
                }
            }
            "live-end" -> {
                if (offers[from]?.id == id) offers.remove(from)
                if (watching?.id == id) end("${model.nameOf(from)} ended the stream", tell = false)
            }
        }
    }

    fun watch(id: String) {
        val offer = offers.values.firstOrNull { it.id == id } ?: return
        if (watching?.id == id) return
        if (watching != null) end("", tell = true)
        watching = offer
        image = null
        message = ""
        wire.reset(offer.id, offer.host)
        heard.set(false)
        audio.start()
        model.signal(offer.host, json("t" to "live-join", "live" to offer.id))
        timeout?.let { model.main.removeCallbacks(it) }
        val task = Runnable {
            if (watching?.id == id && image == null && !heard.get()) end("Couldn't connect to the stream", tell = true)
        }
        timeout = task
        model.main.postDelayed(task, 10_000)
    }

    fun leave() {
        if (watching != null) end("", tell = true)
    }

    fun mediaClosed(from: String, id: String) {
        if (watching?.id == id && watching?.host == from) end("The stream stopped", tell = false)
    }

    fun peerGone(id: String) {
        offers.remove(id)
        if (watching?.host == id) end("${model.nameOf(id)} went away", tell = false)
    }

    private fun end(text: String, tell: Boolean) {
        val w = watching
        if (tell && w != null) model.signal(w.host, json("t" to "live-leave", "live" to w.id))
        timeout?.let { model.main.removeCallbacks(it) }
        wire.reset("", "")
        audio.stop()
        watching = null
        image = null
        message = text
    }

    // From a network thread. Pictures are decoded off the main thread, one
    // at a time; sound goes straight to the speaker.
    fun frame(from: String, id: String, type: Int, data: ByteArray) {
        if (!wire.matches(id, from)) return
        heard.set(true)
        if (type == Net.STEREO) {
            audio.play(data)
        } else if (type == Net.PICTURE && wire.beginDecode()) {
            CallWire.decoder.execute {
                val bitmap = runCatching { BitmapFactory.decodeByteArray(data, 0, data.size) }.getOrNull()
                wire.endDecode()
                if (bitmap != null) {
                    val picture = bitmap.asImageBitmap()
                    model.main.post { if (watching?.id == id) image = picture }
                }
            }
        }
    }
}

// Stereo playback with a little buffering: after running dry, wait for a
// few pieces before starting again, so Wi-Fi hiccups don't crackle.
class LiveAudio {
    @Volatile private var running = false
    private var track: AudioTrack? = null
    private val incoming = ArrayBlockingQueue<ByteArray>(32)

    fun start() {
        stop()
        val size = maxOf(AudioTrack.getMinBufferSize(48_000, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT), 3840 * 8)
        val t = AudioTrack.Builder()
            .setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
            .setAudioFormat(AudioFormat.Builder().setSampleRate(48_000).setEncoding(AudioFormat.ENCODING_PCM_16BIT).setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build())
            .setBufferSizeInBytes(size)
            .setTransferMode(AudioTrack.MODE_STREAM)
            .build()
        track = t
        running = true
        incoming.clear()
        t.play()
        Thread({ loop(t) }, "sandesh-live-audio").start()
    }

    fun stop() {
        running = false
        track?.let { quietly { it.pause(); it.flush() }; it.release() }
        track = null
        incoming.clear()
    }

    fun play(data: ByteArray) {
        if (!running || incoming.size >= 25) return
        incoming.offer(data)
    }

    private fun loop(t: AudioTrack) {
        var primed = false
        while (running && track === t) {
            if (!primed) {
                if (incoming.size >= 6) primed = true else {
                    Thread.sleep(5)
                    continue
                }
            }
            val piece = incoming.poll(80, TimeUnit.MILLISECONDS)
            if (piece == null) {
                primed = false
                continue
            }
            quietly { t.write(piece, 0, piece.size) }
        }
    }
}
