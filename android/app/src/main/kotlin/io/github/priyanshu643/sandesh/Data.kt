package io.github.priyanshu643.sandesh

import android.content.Context
import android.os.Environment
import io.github.priyanshu643.sandesh.core.Entry
import io.github.priyanshu643.sandesh.core.Member
import io.github.priyanshu643.sandesh.core.quietly
import kotlinx.serialization.KSerializer
import kotlinx.serialization.Serializable
import kotlinx.serialization.builtins.ListSerializer
import kotlinx.serialization.json.Json
import java.io.File
import java.util.concurrent.Executors

// A person, or a group (with its members, and when the list last changed so
// the newest wins).
@Serializable
data class Peer(
    val id: String,
    val name: String,
    val lastText: String = "",
    val lastTime: Long = 0,
    val unread: Int = 0,
    val group: Boolean = false,
    val members: List<Member>? = null,
    val rev: Long = 0,
    val blocked: Boolean = false,
) {
    val isGroup: Boolean get() = group
}

@Serializable
data class Message(
    val id: String,
    val out: Boolean,
    val text: String = "",
    val ts: Long,
    val status: String,               // pending, sent, received
    val offer: String? = null,        // set for a file message
    val from: String? = null,         // who sent it, in a group
    val kind: String? = null,         // "note" for "Lavi created the group", "deleted" once unsent
    val offers: List<String>? = null, // a file sent to a group: one offer per member
    val waiting: List<String>? = null, // group members it hasn't reached yet
) {
    val isNote: Boolean get() = kind == "note"
    val isDeleted: Boolean get() = kind == "deleted"
}

@Serializable
data class Transfer(
    val id: String,
    val peer: String,
    val peerName: String,
    val name: String,
    val out: Boolean,
    val entries: List<Entry>,
    val total: Long,
    val done: Long = 0,
    val state: String,                // incoming, waiting, active, paused, done, declined, cancelled, failed
    val error: String = "",
    val ts: Long,
    val targets: List<String>? = null, // received files, relative to the download folder
    val group: String? = null,
    val groupName: String? = null,
) {
    val isFinal: Boolean get() = state == "done" || state == "declined" || state == "cancelled"
    val fraction: Float get() = if (total > 0) (done.toFloat() / total).coerceAtMost(1f) else if (state == "done") 1f else 0f
    val topTarget: String? get() = targets?.firstOrNull()?.substringBefore('/')
    val who: String get() = groupName?.let { "$peerName in $it" } ?: peerName
}

@Serializable
data class Settings(
    val name: String = "",
    val background: Boolean = true,   // keep running in the background
    val announced: String? = null,    // the newest version we've told you about
    // How to reach people; any or all at once.
    val lan: Boolean = true,
    val tailscale: Boolean = true,
    val relayLink: String = "",
    val relayOn: Boolean = false,
    val addresses: List<String> = emptyList(),
    val tailnet: List<String> = emptyList(),  // Tailscale addresses Sandesh was found on, to look again
)

// Debug builds only: a fixed port, and addresses to reach directly.
@Serializable
data class Debug(val port: Int? = null, val introduce: List<String> = emptyList())

// Everything lives in the app's own folder: settings.json, peers.json,
// chats/<id>.json and transfers.json. Writes happen off the main thread, in
// order. Received files go to Download/Sandesh, where any file manager
// finds them.
class Store(context: Context) {
    val root = File(context.filesDir, "sandesh").apply { File(this, "chats").mkdirs() }
    val downloads: File = run {
        val shared = File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS), "Sandesh")
        if (shared.isDirectory || shared.mkdirs()) shared
        else File(context.getExternalFilesDir(Environment.DIRECTORY_DOWNLOADS) ?: context.filesDir, "Sandesh").apply { mkdirs() }
    }
    private val writer = Executors.newSingleThreadExecutor { r -> Thread(r, "sandesh-store").apply { isDaemon = true } }

    val json = Json {
        ignoreUnknownKeys = true
        encodeDefaults = false
        explicitNulls = false
    }

    fun <T> read(serializer: KSerializer<T>, name: String): T? = runCatching {
        json.decodeFromString(serializer, File(root, name).readText())
    }.getOrNull()

    fun <T> readList(serializer: KSerializer<T>, name: String): List<T>? = read(ListSerializer(serializer), name)

    fun <T> write(serializer: KSerializer<T>, value: T, name: String) {
        val text = json.encodeToString(serializer, value)
        writer.execute {
            quietly {
                val file = File(root, name)
                val temp = File(file.parentFile, file.name + ".new")
                temp.writeText(text)
                if (!temp.renameTo(file)) {
                    file.delete()
                    temp.renameTo(file)
                }
            }
        }
    }

    fun <T> writeList(serializer: KSerializer<T>, value: List<T>, name: String) = write(ListSerializer(serializer), value, name)

    fun remove(name: String) = writer.execute { File(root, name).delete() }
}
