package io.github.priyanshu643.sandesh

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Matrix
import android.media.AudioAttributes
import android.media.AudioDeviceInfo
import android.media.AudioFocusRequest
import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioRecord
import android.media.AudioTrack
import android.media.MediaRecorder
import android.media.Ringtone
import android.media.RingtoneManager
import android.media.ToneGenerator
import android.media.audiofx.AcousticEchoCanceler
import android.media.audiofx.NoiseSuppressor
import android.os.Build
import android.os.SystemClock
import android.os.VibrationEffect
import android.os.Vibrator
import android.util.Size
import androidx.camera.core.CameraSelector
import androidx.camera.core.ImageAnalysis
import androidx.camera.core.ImageProxy
import androidx.camera.core.resolutionselector.ResolutionSelector
import androidx.camera.core.resolutionselector.ResolutionStrategy
import androidx.camera.lifecycle.ProcessCameraProvider
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.LifecycleRegistry
import io.github.priyanshu643.sandesh.core.Net
import io.github.priyanshu643.sandesh.core.Wire
import io.github.priyanshu643.sandesh.core.bool
import io.github.priyanshu643.sandesh.core.json
import io.github.priyanshu643.sandesh.core.str
import kotlinx.serialization.json.JsonObject
import java.io.ByteArrayOutputStream
import java.util.concurrent.ArrayBlockingQueue
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicReference

// A voice or video call with one person, the same way the Linux and iPhone
// apps do it: ringing and answering travel as envelopes, then each side
// opens its own connection to the other and streams frames of
//   1 = 20 ms of 48 kHz mono 16-bit PCM audio
//   2 = one JPEG video frame
class CallManager(private val context: Context, private val model: AppModel) {
    var state by mutableStateOf("idle")   // idle, calling, ringing, connecting, live
        private set
    var peer by mutableStateOf("")
        private set
    var peerName by mutableStateOf("")
        private set
    var video by mutableStateOf(false)
        private set
    var muted by mutableStateOf(false)
        private set
    var cameraOn by mutableStateOf(false)
        private set
    var speaker by mutableStateOf(false)
        private set
    var remoteImage by mutableStateOf<ImageBitmap?>(null)
        private set
    var localImage by mutableStateOf<ImageBitmap?>(null)
        private set
    var startedAt by mutableStateOf<Long?>(null)
        private set
    var message by mutableStateOf("")
    // Shrunk to a small bubble so you can use the rest of the app.
    var minimized by mutableStateOf(false)

    private var id = ""
    private var out: Net.MediaOut? = null
    private val audio = CallAudio(context)
    private val camera = CallCamera(context)
    private var timeout: Runnable? = null
    private val wire = CallWire()
    private var ringer: Ringtone? = null
    private var ringback: ToneGenerator? = null
    private var vibrating = false

    val isActive: Boolean get() = state != "idle"
    val usesMicrophone: Boolean get() = state == "live" || state == "connecting"
    val usesCamera: Boolean get() = usesMicrophone && video && cameraOn

    init {
        camera.onPreview = { bitmap -> model.main.post { if (cameraOn && isActive) localImage = bitmap.asImageBitmap() } }
    }

    fun start(peer: String, video: Boolean) {
        if (state != "idle") return
        id = Wire.newId()
        this.peer = peer
        peerName = model.nameOf(peer)
        this.video = video
        muted = false
        cameraOn = video
        speaker = video
        remoteImage = null
        localImage = null
        message = ""
        minimized = false
        if (!model.signal(peer, json("t" to "call", "call" to id, "video" to video))) {
            this.peer = ""
            message = "$peerName isn't around right now"
            return
        }
        state = "calling"
        expire(45_000, "No answer")
        startRingback()
        if (video) startCamera()
        KeepAliveService.update(context, model)
    }

    fun accept() {
        if (state != "ringing") return
        stopRinging()
        model.signal(peer, json("t" to "call-accept", "call" to id))
        state = "connecting"
        expire(15_000, "Couldn't connect the call")
        connect()
    }

    fun hangUp() {
        if (state == "idle") return
        end(if (state == "ringing") "Declined" else "Call ended", tell = true)
    }

    fun toggleMute() {
        muted = !muted
        audio.muted = muted
    }

    fun toggleCamera() {
        cameraOn = !cameraOn
        if (cameraOn) startCamera() else {
            camera.stop()
            localImage = null
        }
        KeepAliveService.update(context, model)
    }

    fun flipCamera() = camera.flip()

    fun toggleSpeaker() {
        speaker = !speaker
        audio.route(speaker)
    }

    fun signal(from: String, envelope: JsonObject) {
        val type = envelope.str("t") ?: ""
        val call = (envelope.str("call") ?: "").take(64)
        if (type == "call") {
            if (state != "idle") {
                if (call != id) model.signal(from, json("t" to "call-end", "call" to call, "reason" to "busy"))
                return
            }
            id = call
            peer = from
            peerName = model.nameOf(from)
            video = envelope.bool("video") ?: false
            muted = false
            cameraOn = video
            speaker = video
            remoteImage = null
            localImage = null
            message = ""
            minimized = false
            state = "ringing"
            expire(45_000, "Missed call")
            startRinging()
            return
        }
        if (call != id || from != peer) return
        if (type == "call-accept" && state == "calling") {
            stopRinging()
            state = "connecting"
            expire(15_000, "Couldn't connect the call")
            connect()
        } else if (type == "call-end") {
            end(
                when {
                    envelope.str("reason") == "busy" -> "$peerName is on another call"
                    state == "ringing" -> "Missed call"
                    else -> "Call ended"
                },
                tell = false,
            )
        }
    }

    // Frames from them, on a network thread. Audio goes straight to the
    // speaker; video is decoded off the main thread, and a frame that comes
    // while the last is still decoding is skipped, so the picture never lags.
    fun frame(from: String, call: String, type: Int, data: ByteArray) {
        if (!wire.matches(call, from)) return
        if (type == Net.AUDIO) {
            audio.play(data, call)
        } else if (type == Net.PICTURE && wire.beginDecode()) {
            CallWire.decoder.execute {
                val bitmap = runCatching { BitmapFactory.decodeByteArray(data, 0, data.size) }.getOrNull()
                wire.endDecode()
                if (bitmap != null) {
                    val image = bitmap.asImageBitmap()
                    model.main.post { if (call == id && from == peer) remoteImage = image }
                }
            }
        }
        // Only the first frame needs the main thread, to mark the call live.
        if (wire.markLive(call)) model.main.post { if (call == id && from == peer) goLive() }
    }

    fun mediaClosed(from: String, call: String) {
        if (from == peer && call == id && state == "live") end("Call ended", tell = false)
    }

    fun peerGone(id: String) {
        if (id == peer && state != "idle") end("$peerName went away", tell = false)
    }

    private fun goLive() {
        if (state != "connecting") return
        timeout?.let { model.main.removeCallbacks(it) }
        startedAt = SystemClock.elapsedRealtime()
        state = "live"
        KeepAliveService.update(context, model)
    }

    private fun connect() {
        val call = id
        val media = model.net?.openMedia(peer, call) {
            model.main.post { if (id == call && (state == "live" || state == "connecting")) end("Call dropped", tell = true) }
        }
        out = media
        if (media == null) {
            end("Couldn't reach $peerName", tell = true)
            return
        }
        wire.reset(call, peer)
        audio.muted = muted
        audio.onFrame = { pcm -> media.send(Net.AUDIO, pcm) }
        if (!audio.start(call, speaker)) message = "The microphone isn't available"
        camera.onFrame = { jpeg -> media.send(Net.PICTURE, jpeg) }
        if (video && cameraOn) startCamera()
        KeepAliveService.update(context, model)
    }

    private fun startCamera() {
        if (ContextCompat.checkSelfPermission(context, android.Manifest.permission.CAMERA) == android.content.pm.PackageManager.PERMISSION_GRANTED) {
            camera.start()
        }
    }

    private fun expire(ms: Long, text: String) {
        timeout?.let { model.main.removeCallbacks(it) }
        val call = id
        val task = Runnable { if (id == call && state != "live" && state != "idle") end(text, tell = true) }
        timeout = task
        model.main.postDelayed(task, ms)
    }

    private fun end(text: String, tell: Boolean) {
        if (state == "idle") return
        if (tell && peer.isNotEmpty()) model.signal(peer, json("t" to "call-end", "call" to id))
        timeout?.let { model.main.removeCallbacks(it) }
        stopRinging()
        out?.close()
        out = null
        audio.stop()
        camera.stop()
        camera.onFrame = null
        wire.reset("", "")
        id = ""
        peer = ""
        remoteImage = null
        localImage = null
        startedAt = null
        message = text
        minimized = false
        state = "idle"
        KeepAliveService.update(context, model)
        if (!model.active && !model.keepAwake) model.background()
    }

    // MARK: Ringing

    private fun startRinging() {
        if (model.active) {
            ringer = RingtoneManager.getRingtone(context, RingtoneManager.getDefaultUri(RingtoneManager.TYPE_RINGTONE))?.apply {
                isLooping = true
                audioAttributes = AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_NOTIFICATION_RINGTONE)
                    .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build()
                quietly { play() }
            }
            val vibrator = context.getSystemService(Vibrator::class.java)
            if (vibrator?.hasVibrator() == true) {
                vibrator.vibrate(VibrationEffect.createWaveform(longArrayOf(0, 600, 900), 0))
                vibrating = true
            }
        } else {
            model.notifier.ring(peer, peerName, video)
        }
    }

    private fun startRingback() {
        ringback = runCatching { ToneGenerator(AudioManager.STREAM_VOICE_CALL, 70) }.getOrNull()
        ringback?.startTone(ToneGenerator.TONE_SUP_RINGTONE)
    }

    private fun stopRinging() {
        ringer?.let { quietly { it.stop() } }
        ringer = null
        ringback?.let { quietly { it.stopTone(); it.release() } }
        ringback = null
        if (vibrating) context.getSystemService(Vibrator::class.java)?.cancel()
        vibrating = false
        model.notifier.stopRing()
    }
}

// The microphone (with the phone's echo cancellation) and the earpiece or
// speaker.
class CallAudio(private val context: Context) {
    @Volatile var onFrame: ((ByteArray) -> Unit)? = null
    @Volatile var muted = false
    @Volatile private var call = ""
    @Volatile private var running = false
    private var record: AudioRecord? = null
    private var track: AudioTrack? = null
    private var echo: AcousticEchoCanceler? = null
    private var noise: NoiseSuppressor? = null
    private val incoming = ArrayBlockingQueue<ByteArray>(16)
    private val audioManager = context.getSystemService(AudioManager::class.java)
    private var focus: AudioFocusRequest? = null
    private var savedMode = AudioManager.MODE_NORMAL

    @SuppressLint("MissingPermission")
    fun start(call: String, speaker: Boolean): Boolean {
        stop()
        this.call = call
        val attributes = AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_VOICE_COMMUNICATION)
            .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH).build()
        focus = AudioFocusRequest.Builder(AudioManager.AUDIOFOCUS_GAIN_TRANSIENT).setAudioAttributes(attributes).build()
        focus?.let { audioManager.requestAudioFocus(it) }
        savedMode = audioManager.mode
        audioManager.mode = AudioManager.MODE_IN_COMMUNICATION
        route(speaker)

        val outSize = maxOf(AudioTrack.getMinBufferSize(RATE, AudioFormat.CHANNEL_OUT_MONO, AudioFormat.ENCODING_PCM_16BIT), FRAME * 6)
        track = AudioTrack.Builder()
            .setAudioAttributes(attributes)
            .setAudioFormat(AudioFormat.Builder().setSampleRate(RATE).setEncoding(AudioFormat.ENCODING_PCM_16BIT).setChannelMask(AudioFormat.CHANNEL_OUT_MONO).build())
            .setBufferSizeInBytes(outSize)
            .setTransferMode(AudioTrack.MODE_STREAM)
            .build()
        running = true
        incoming.clear()
        track?.play()
        Thread({ playLoop() }, "sandesh-speaker").start()

        val inSize = maxOf(AudioRecord.getMinBufferSize(RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT), FRAME * 4)
        val recorder = runCatching {
            AudioRecord(MediaRecorder.AudioSource.VOICE_COMMUNICATION, RATE, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT, inSize)
        }.getOrNull()
        if (recorder == null || recorder.state != AudioRecord.STATE_INITIALIZED) {
            recorder?.release()
            return false
        }
        record = recorder
        if (AcousticEchoCanceler.isAvailable()) echo = AcousticEchoCanceler.create(recorder.audioSessionId)?.apply { enabled = true }
        if (NoiseSuppressor.isAvailable()) noise = NoiseSuppressor.create(recorder.audioSessionId)?.apply { enabled = true }
        recorder.startRecording()
        Thread({ recordLoop(recorder) }, "sandesh-microphone").start()
        return true
    }

    fun route(speaker: Boolean) {
        if (Build.VERSION.SDK_INT >= 31) {
            if (speaker) {
                audioManager.availableCommunicationDevices.firstOrNull { it.type == AudioDeviceInfo.TYPE_BUILTIN_SPEAKER }
                    ?.let { audioManager.setCommunicationDevice(it) }
            } else {
                audioManager.clearCommunicationDevice()
            }
        } else {
            @Suppress("DEPRECATION")
            audioManager.isSpeakerphoneOn = speaker
        }
    }

    fun stop() {
        if (!running && record == null && track == null) return
        running = false
        call = ""
        record?.let { quietly { it.stop() }; it.release() }
        record = null
        echo?.release()
        noise?.release()
        echo = null
        noise = null
        track?.let { quietly { it.pause(); it.flush() }; it.release() }
        track = null
        incoming.clear()
        if (Build.VERSION.SDK_INT >= 31) audioManager.clearCommunicationDevice()
        audioManager.mode = savedMode
        focus?.let { audioManager.abandonAudioFocusRequest(it) }
        focus = null
    }

    private fun recordLoop(recorder: AudioRecord) {
        val buffer = ByteArray(FRAME)
        while (running && record === recorder) {
            var have = 0
            while (have < FRAME && running) {
                val n = recorder.read(buffer, have, FRAME - have)
                if (n <= 0) return
                have += n
            }
            if (!running) return
            onFrame?.invoke(if (muted) ByteArray(FRAME) else buffer.copyOf())
        }
    }

    // Their audio, from the network. If it piles up, drop a frame rather
    // than let the call fall further behind.
    fun play(data: ByteArray, call: String) {
        if (!running || call != this.call) return
        if (incoming.size >= 12) return
        incoming.offer(data)
    }

    // After the speaker runs dry, wait for a few frames before starting
    // again, so small Wi-Fi hiccups don't turn into crackles.
    private fun playLoop() {
        val track = track ?: return
        var primed = false
        while (running && this.track === track) {
            if (!primed) {
                if (incoming.size >= PRIME) primed = true else {
                    Thread.sleep(5)
                    continue
                }
            }
            val frame = incoming.poll(60, TimeUnit.MILLISECONDS)
            if (frame == null) {
                primed = false
                continue
            }
            quietly { track.write(frame, 0, frame.size) }
        }
    }

    companion object {
        const val RATE = 48_000
        const val FRAME = 1920   // 20 ms
        const val PRIME = 3
    }
}

// A camera, as JPEGs about 15 times a second.
class CallCamera(private val context: Context) {
    @Volatile var onFrame: ((ByteArray) -> Unit)? = null
    var onPreview: ((Bitmap) -> Unit)? = null
    private var front = true
    private var running = false
    private var provider: ProcessCameraProvider? = null
    private val executor = Executors.newSingleThreadExecutor { r -> Thread(r, "sandesh-camera") }
    private var last = 0L

    private val owner = object : LifecycleOwner {
        val registry = LifecycleRegistry(this)
        override val lifecycle: Lifecycle get() = registry
    }

    init {
        owner.registry.currentState = Lifecycle.State.CREATED
    }

    fun start() {
        running = true
        owner.registry.currentState = Lifecycle.State.RESUMED
        val future = ProcessCameraProvider.getInstance(context)
        future.addListener({
            provider = runCatching { future.get() }.getOrNull()
            if (running) bind()
        }, ContextCompat.getMainExecutor(context))
    }

    fun stop() {
        running = false
        provider?.unbindAll()
        owner.registry.currentState = Lifecycle.State.CREATED
    }

    fun flip() {
        front = !front
        if (running) bind()
    }

    private fun bind() {
        val provider = provider ?: return
        val analysis = ImageAnalysis.Builder()
            .setResolutionSelector(
                ResolutionSelector.Builder()
                    .setResolutionStrategy(ResolutionStrategy(Size(640, 480), ResolutionStrategy.FALLBACK_RULE_CLOSEST_LOWER_THEN_HIGHER))
                    .build(),
            )
            .setBackpressureStrategy(ImageAnalysis.STRATEGY_KEEP_ONLY_LATEST)
            .setOutputImageFormat(ImageAnalysis.OUTPUT_IMAGE_FORMAT_RGBA_8888)
            .build()
        analysis.setAnalyzer(executor) { image -> image.use { handle(it) } }
        val selector = if (front) CameraSelector.DEFAULT_FRONT_CAMERA else CameraSelector.DEFAULT_BACK_CAMERA
        try {
            provider.unbindAll()
            provider.bindToLifecycle(owner, selector, analysis)
        } catch (_: Exception) {
            if (front) {
                front = false
                quietly { provider.bindToLifecycle(owner, CameraSelector.DEFAULT_BACK_CAMERA, analysis) }
            }
        }
    }

    private fun handle(image: ImageProxy) {
        val now = SystemClock.elapsedRealtime()
        if (now - last < 1000 / 15) return
        last = now
        val bitmap = image.toBitmap()
        val matrix = Matrix().apply {
            postRotate(image.imageInfo.rotationDegrees.toFloat())
            if (front) postScale(-1f, 1f)
        }
        val upright = Bitmap.createBitmap(bitmap, 0, 0, bitmap.width, bitmap.height, matrix, true)
        val out = ByteArrayOutputStream(48 * 1024)
        upright.compress(Bitmap.CompressFormat.JPEG, 55, out)
        onFrame?.invoke(out.toByteArray())
        onPreview?.invoke(upright)
    }
}

// Bookkeeping shared with the network threads: which call frames belong
// to, whether a video frame is already being decoded, and whether this call
// has had its first frame.
class CallWire {
    private val target = AtomicReference(Pair("", ""))
    private val decoding = AtomicBoolean(false)
    private val live = AtomicReference("")

    fun reset(call: String, peer: String) {
        target.set(call to peer)
        decoding.set(false)
        live.set("")
    }

    fun matches(call: String, peer: String): Boolean {
        val (c, p) = target.get()
        return c.isNotEmpty() && c == call && p == peer
    }

    fun beginDecode() = decoding.compareAndSet(false, true)
    fun endDecode() = decoding.set(false)
    fun markLive(call: String): Boolean = live.getAndSet(call) != call

    companion object {
        val decoder = Executors.newSingleThreadExecutor { r -> Thread(r, "sandesh-decode") }
    }
}
