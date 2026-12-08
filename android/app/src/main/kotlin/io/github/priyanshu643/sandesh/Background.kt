package io.github.priyanshu643.sandesh

import android.Manifest
import android.annotation.SuppressLint
import android.app.Application
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.content.pm.ServiceInfo
import android.media.AudioAttributes
import android.media.RingtoneManager
import android.net.wifi.WifiManager
import android.os.Build
import android.os.IBinder
import android.os.PowerManager
import androidx.core.app.NotificationCompat
import androidx.core.app.Person
import androidx.core.content.ContextCompat
import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.ProcessLifecycleOwner
import io.github.priyanshu643.sandesh.core.str
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonPrimitive
import java.net.HttpURLConnection
import java.net.URL

class SandeshApp : Application() {
    lateinit var model: AppModel
        private set

    override fun onCreate() {
        super.onCreate()
        instance = this
        model = AppModel(this)
        ProcessLifecycleOwner.get().lifecycle.addObserver(object : DefaultLifecycleObserver {
            override fun onStart(owner: LifecycleOwner) = model.wake()
            override fun onStop(owner: LifecycleOwner) = model.background()
        })
    }

    companion object {
        lateinit var instance: SandeshApp
            private set
        val model: AppModel get() = instance.model
    }
}

// Notifications: a message, a file or a call while Sandesh isn't on screen
// (or is showing a different chat). Tapping one opens that chat.
class Notifier(private val context: Context) {
    sealed interface Kind {
        data class Chat(val chat: String) : Kind
        data object Update : Kind
    }

    private val manager = context.getSystemService(NotificationManager::class.java)
    private val lines = HashMap<String, ArrayDeque<String>>()

    init {
        val ringtone = RingtoneManager.getDefaultUri(RingtoneManager.TYPE_RINGTONE)
        manager.createNotificationChannels(
            listOf(
                NotificationChannel(MESSAGES, "Messages", NotificationManager.IMPORTANCE_HIGH),
                NotificationChannel(CALLS, "Calls", NotificationManager.IMPORTANCE_HIGH).apply {
                    setSound(
                        ringtone,
                        AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_NOTIFICATION_RINGTONE)
                            .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION).build(),
                    )
                    enableVibration(true)
                },
                NotificationChannel(FILES, "Files", NotificationManager.IMPORTANCE_DEFAULT),
                NotificationChannel(LIVE, "Streams", NotificationManager.IMPORTANCE_DEFAULT),
                NotificationChannel(RUNNING, "Running in the background", NotificationManager.IMPORTANCE_MIN).apply {
                    description = "Keeps Sandesh reachable so messages and calls arrive"
                    setShowBadge(false)
                },
                NotificationChannel(UPDATES, "Updates", NotificationManager.IMPORTANCE_LOW),
            ),
        )
    }

    // Android 13 added a permission for notifications; before it they're allowed.
    private fun allowed(): Boolean =
        Build.VERSION.SDK_INT < 33 ||
            ContextCompat.checkSelfPermission(context, Manifest.permission.POST_NOTIFICATIONS) == PackageManager.PERMISSION_GRANTED

    fun openIntent(chat: String?, action: String? = null): PendingIntent {
        val intent = Intent(context, MainActivity::class.java)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP)
            .putExtra(MainActivity.EXTRA_OPEN, chat)
        if (action != null) intent.action = action
        val code = (chat ?: "").hashCode() * 31 + (action ?: "").hashCode()
        return PendingIntent.getActivity(context, code, intent, PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE)
    }

    private fun base(channel: String, title: String, body: String) =
        NotificationCompat.Builder(context, channel)
            .setSmallIcon(R.drawable.ic_notification)
            .setColor(0xFFFFD60A.toInt())
            .setContentTitle(title)
            .setContentText(body)
            .setAutoCancel(true)

    @SuppressLint("MissingPermission")
    fun message(chat: String, title: String, body: String) {
        if (!allowed()) return
        val list = lines.getOrPut(chat) { ArrayDeque() }
        list.addLast(body)
        while (list.size > 6) list.removeFirst()
        val builder = base(MESSAGES, title, body)
            .setCategory(NotificationCompat.CATEGORY_MESSAGE)
            .setContentIntent(openIntent(chat))
            .setNumber(list.size)
        if (list.size > 1) {
            val style = NotificationCompat.InboxStyle()
            list.forEach { style.addLine(it) }
            builder.setStyle(style)
        } else {
            builder.setStyle(NotificationCompat.BigTextStyle().bigText(body))
        }
        manager.notify(chat, 1, builder.build())
    }

    @SuppressLint("MissingPermission")
    fun post(channel: String, tag: String, title: String, body: String, kind: Kind) {
        if (!allowed()) return
        val open = when (kind) {
            is Kind.Chat -> openIntent(kind.chat)
            Kind.Update -> openIntent("update")
        }
        manager.notify(tag, 1, base(channel, title, body).setContentIntent(open).build())
    }

    fun clear(chat: String) {
        lines.remove(chat)
        manager.cancel(chat, 1)
    }

    // A call coming in: full screen over the lock screen when the phone
    // allows it, otherwise a heads-up with Answer and Decline.
    @SuppressLint("MissingPermission")
    fun ring(peer: String, name: String, video: Boolean) {
        if (!allowed()) return
        val caller = Person.Builder().setName(name).setImportant(true).build()
        val decline = PendingIntent.getBroadcast(
            context, 7, Intent(context, ActionReceiver::class.java).setAction(ActionReceiver.DECLINE),
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
        )
        val answer = openIntent(peer, MainActivity.ACTION_ANSWER)
        val notification = base(CALLS, if (video) "$name is video calling" else "$name is calling", "Sandesh call")
            .setCategory(NotificationCompat.CATEGORY_CALL)
            .setPriority(NotificationCompat.PRIORITY_MAX)
            .setOngoing(true)
            .setAutoCancel(false)
            .setContentIntent(openIntent(peer))
            .setFullScreenIntent(openIntent(peer), true)
            .setStyle(NotificationCompat.CallStyle.forIncomingCall(caller, decline, answer).setIsVideo(video))
            .build()
        notification.flags = notification.flags or Notification.FLAG_INSISTENT
        manager.notify("call", 2, notification)
    }

    fun stopRing() = manager.cancel("call", 2)

    fun running(text: String): Notification {
        val stop = PendingIntent.getBroadcast(
            context, 8, Intent(context, ActionReceiver::class.java).setAction(ActionReceiver.STOP_BACKGROUND),
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
        )
        return NotificationCompat.Builder(context, RUNNING)
            .setSmallIcon(R.drawable.ic_notification)
            .setColor(0xFFFFD60A.toInt())
            .setContentTitle("Sandesh is on")
            .setContentText(text)
            .setOngoing(true)
            .setShowWhen(false)
            .setSilent(true)
            .setContentIntent(openIntent(null))
            .addAction(0, "Turn off", stop)
            .setForegroundServiceBehavior(NotificationCompat.FOREGROUND_SERVICE_IMMEDIATE)
            .build()
    }

    companion object {
        const val MESSAGES = "messages"
        const val CALLS = "calls"
        const val FILES = "files"
        const val LIVE = "live"
        const val RUNNING = "running"
        const val UPDATES = "updates"
    }
}

// Android stops apps soon after you leave them, and a stopped app can't hear
// messages, calls or file offers. This keeps Sandesh running, with a quiet
// notification saying so. It uses some battery, so it can be turned off in
// Account. During a call it also keeps the microphone and camera going.
class KeepAliveService : Service() {
    private var wake: PowerManager.WakeLock? = null
    private var wifi: WifiManager.WifiLock? = null

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        val model = SandeshApp.model
        val call = model.call
        val text = when {
            call.state == "live" -> "On a call with ${call.peerName}"
            call.isActive -> "Calling ${call.peerName}"
            else -> "Ready for messages, calls and files"
        }
        // "Special use" exists from Android 14; earlier ones need no type for it.
        val base = if (Build.VERSION.SDK_INT >= 34) ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE else 0
        var types = base
        if (call.usesMicrophone && granted(Manifest.permission.RECORD_AUDIO)) types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE
        if (call.usesCamera && granted(Manifest.permission.CAMERA)) types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA
        try {
            if (types == 0) startForeground(NOTIFICATION, model.notifier.running(text))
            else startForeground(NOTIFICATION, model.notifier.running(text), types)
        } catch (_: Exception) {
            try {
                if (base == 0) startForeground(NOTIFICATION, model.notifier.running(text))
                else startForeground(NOTIFICATION, model.notifier.running(text), base)
            } catch (_: Exception) {
                stopSelf()
                return START_NOT_STICKY
            }
        }
        model.startNetwork()
        if (wake == null) {
            wake = getSystemService(PowerManager::class.java)
                .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "sandesh:reachable")
                .apply { setReferenceCounted(false); acquire() }
        }
        if (wifi == null) {
            wifi = (applicationContext.getSystemService(Context.WIFI_SERVICE) as WifiManager)
                .createWifiLock(WifiManager.WIFI_MODE_FULL_LOW_LATENCY, "sandesh")
                .apply { setReferenceCounted(false); acquire() }
        }
        return START_STICKY
    }

    private fun granted(permission: String) =
        ContextCompat.checkSelfPermission(this, permission) == PackageManager.PERMISSION_GRANTED

    override fun onDestroy() {
        wake?.release()
        wifi?.release()
        wake = null
        wifi = null
        super.onDestroy()
    }

    companion object {
        private const val NOTIFICATION = 3

        // Runs when you want Sandesh in the background, or during a call.
        fun update(context: Context, model: AppModel) {
            val wanted = (model.keepAwake && model.myName.isNotEmpty()) || model.call.isActive
            val intent = Intent(context, KeepAliveService::class.java)
            if (wanted) {
                try {
                    ContextCompat.startForegroundService(context, intent)
                } catch (_: Exception) {
                    // Not allowed from the background right now; it starts next time Sandesh opens.
                }
            } else {
                context.stopService(intent)
            }
        }
    }
}

class ActionReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        val model = SandeshApp.model
        when (intent.action) {
            DECLINE -> model.call.hangUp()
            STOP_BACKGROUND -> model.keepRunning(false)
        }
    }

    companion object {
        const val DECLINE = "io.github.priyanshu643.sandesh.DECLINE"
        const val STOP_BACKGROUND = "io.github.priyanshu643.sandesh.STOP_BACKGROUND"
    }
}

class BootReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action != Intent.ACTION_BOOT_COMPLETED && intent.action != Intent.ACTION_MY_PACKAGE_REPLACED) return
        val model = SandeshApp.model
        if (model.keepAwake && model.myName.isNotEmpty()) KeepAliveService.update(context, model)
    }
}

// Asks GitHub, at launch and twice a day, whether a newer Sandesh is out.
// That's the only thing Sandesh sends to the internet.
object Updates {
    fun latest(done: (Pair<String, String>?) -> Unit) {
        Thread {
            val result = runCatching {
                val connection = URL("https://api.github.com/repos/priyanshu643/sandesh/releases/latest").openConnection() as HttpURLConnection
                connection.setRequestProperty("User-Agent", "Sandesh")
                connection.setRequestProperty("Accept", "application/vnd.github+json")
                connection.connectTimeout = 20_000
                connection.readTimeout = 20_000
                val text = connection.inputStream.use { it.readBytes().toString(Charsets.UTF_8) }
                val release = Json.parseToJsonElement(text) as JsonObject
                if ((release["draft"] as? JsonPrimitive)?.content == "true" || (release["prerelease"] as? JsonPrimitive)?.content == "true") return@runCatching null
                val tag = release.str("tag_name")?.removePrefix("v") ?: return@runCatching null
                if (!isNewer(tag, BuildConfig.VERSION_NAME)) return@runCatching null
                val apk = (release["assets"] as? JsonArray)?.mapNotNull { it as? JsonObject }
                    ?.firstOrNull { it.str("name")?.endsWith(".apk") == true }?.str("browser_download_url")
                tag to (apk ?: release.str("html_url") ?: "https://github.com/priyanshu643/sandesh/releases/latest")
            }.getOrNull()
            done(result)
        }.start()
    }

    fun isNewer(a: String, b: String): Boolean {
        val x = a.split(".").map { it.toIntOrNull() ?: 0 }
        val y = b.split(".").map { it.toIntOrNull() ?: 0 }
        for (i in 0 until maxOf(x.size, y.size)) {
            val p = x.getOrElse(i) { 0 }
            val q = y.getOrElse(i) { 0 }
            if (p != q) return p > q
        }
        return false
    }
}
