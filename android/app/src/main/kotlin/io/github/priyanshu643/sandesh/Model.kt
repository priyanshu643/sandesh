package io.github.priyanshu643.sandesh

import android.content.Context
import android.media.MediaScannerConnection
import android.net.Uri
import android.net.wifi.WifiManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.VibrationEffect
import android.os.Vibrator
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import io.github.priyanshu643.sandesh.core.Entry
import io.github.priyanshu643.sandesh.core.Format
import io.github.priyanshu643.sandesh.core.Identity
import io.github.priyanshu643.sandesh.core.Member
import io.github.priyanshu643.sandesh.core.Net
import io.github.priyanshu643.sandesh.core.Relay
import io.github.priyanshu643.sandesh.core.Source
import io.github.priyanshu643.sandesh.core.Wire
import io.github.priyanshu643.sandesh.core.arr
import io.github.priyanshu643.sandesh.core.double
import io.github.priyanshu643.sandesh.core.json
import io.github.priyanshu643.sandesh.core.nowMs
import io.github.priyanshu643.sandesh.core.plus
import io.github.priyanshu643.sandesh.core.str
import kotlinx.serialization.json.JsonObject
import java.io.File

// What the screens are in the middle of: a chat open, a dialog showing.
class UiState {
    var tab by mutableStateOf("chats")
    var openChat by mutableStateOf<String?>(null)
    val drafts = mutableStateMapOf<String, String>()
    var newGroupOpen by mutableStateOf(false)
    var addingTo by mutableStateOf<String?>(null)
    var leaving by mutableStateOf<String?>(null)
    var blocking by mutableStateOf<String?>(null)
    var deletingChat by mutableStateOf<String?>(null)
    var showingCode by mutableStateOf<String?>(null)
    var attachOpen by mutableStateOf(false)
    var connectionsOpen by mutableStateOf(false)
    // Files shared to Sandesh from another app, waiting for a person to send them to.
    val sharing = mutableStateListOf<Uri>()
}

class AppModel(private val context: Context) {
    val ui = UiState()
    val store = Store(context)
    val notifier = Notifier(context)
    val call = CallManager(context, this)
    val live = LiveManager(this)

    var myName by mutableStateOf("")
        private set
    val peers = mutableStateMapOf<String, Peer>()
    var online by mutableStateOf(emptySet<String>())
        private set
    val chats = mutableStateMapOf<String, List<Message>>()
    var transfers by mutableStateOf(emptyList<Transfer>())
        private set
    val speeds = mutableStateMapOf<String, Double>()
    var problem by mutableStateOf<String?>(null)
    var current by mutableStateOf<String?>(null)
        private set
    var keepAwake by mutableStateOf(true)
        private set
    var update by mutableStateOf<Pair<String, String>?>(null)
        private set
    var active by mutableStateOf(false)
        private set
    var preparing by mutableStateOf(false)
        private set
    var settings by mutableStateOf(Settings())
        private set
    var relayStatus by mutableStateOf("")
        private set

    var net: Net? = null
        private set
    val main = Handler(Looper.getMainLooper())
    private val attempts = HashMap<String, Int>()
    private val userStop = HashMap<String, String>()
    private val sharedFiles = HashMap<String, MutableSet<String>>()   // first offer -> all offers sharing its files
    private var lastUpdateCheck = 0L
    private val multicast = (context.applicationContext.getSystemService(Context.WIFI_SERVICE) as WifiManager)
        .createMulticastLock("sandesh").apply { setReferenceCounted(false) }

    val myId: String get() = net?.identity?.id ?: ""

    val people: List<Peer> get() = sorted(peers.values.filter { !it.isGroup })
    val groups: List<Peer> get() = sorted(peers.values.filter { it.isGroup })

    private fun sorted(list: List<Peer>): List<Peer> = list.sortedWith { a, b ->
        val oa = a.id in online
        val ob = b.id in online
        when {
            oa != ob && !a.isGroup -> if (oa) -1 else 1
            a.lastTime != b.lastTime -> b.lastTime.compareTo(a.lastTime)
            else -> a.name.compareTo(b.name, ignoreCase = true)
        }
    }

    val incomingCount: Int get() = transfers.count { it.state == "incoming" }
    val unreadPeople: Int get() = peers.values.filter { !it.isGroup }.sumOf { it.unread }
    val unreadGroups: Int get() = peers.values.filter { it.isGroup }.sumOf { it.unread }

    init {
        settings = store.read(Settings.serializer(), "settings.json") ?: Settings()
        myName = settings.name
        keepAwake = settings.background
        store.readList(Peer.serializer(), "peers.json")?.forEach { peers[it.id] = it }
        // Offers from this phone can't be served after a restart (the picked
        // files are no longer open), and downloads wait for a tap.
        transfers = (store.readList(Transfer.serializer(), "transfers.json") ?: emptyList()).map {
            when {
                it.isFinal -> it
                it.out -> it.copy(state = "failed", error = "Sandesh was closed. Send it again.")
                it.state == "active" -> it.copy(state = "paused")
                else -> it
            }
        }
        // Debug builds can listen on another port and reach a Sandesh at a
        // fixed address (an emulator can't hear Wi-Fi broadcasts).
        val debug = if (BuildConfig.DEBUG) store.read(Debug.serializer(), "debug.json") else null
        try {
            val identity = Identity.load(File(store.root, "identity"))
            net = Net(identity, Events(), ports = debug?.port?.let { listOf(it) } ?: listOf(Wire.PORT, Wire.FALLBACK_PORT, 0))
                .also { it.setName(myName) }
        } catch (e: Exception) {
            problem = "Couldn't make Sandesh's encryption key: ${e.message}"
        }
        main.postDelayed(object : Runnable {
            override fun run() {
                flushAll()
                main.postDelayed(this, 3000)
            }
        }, 3000)
        main.postDelayed(object : Runnable {
            override fun run() {
                applyConnections()
                main.postDelayed(this, 60_000)
            }
        }, 60_000)
    }

    // MARK: Lifecycle

    // On screen.
    fun wake() {
        active = true
        startNetwork()
        current?.let { notifier.clear(it) }
        checkForUpdate()
        KeepAliveService.update(context, this)
    }

    // Left the app: keep listening if allowed (so messages, files and
    // calls still arrive), otherwise say goodbye.
    fun background() {
        active = false
        if (!(keepAwake && myName.isNotEmpty()) && !call.isActive) {
            net?.sleep()
            multicast.release()
        }
    }

    // Started without a screen: at boot, or by the background service.
    fun startNetwork() {
        if (myName.isEmpty()) return
        quietly { multicast.acquire() }
        net?.start()
        applyConnections()
        if (BuildConfig.DEBUG) {
            store.read(Debug.serializer(), "debug.json")?.introduce?.forEach { address ->
                val host = address.substringBeforeLast(':')
                address.substringAfterLast(':').toIntOrNull()?.let { net?.introduce(host, it) }
            }
        }
    }

    fun keepRunning(on: Boolean) {
        keepAwake = on
        settings = settings.copy(background = on)
        saveSettings()
        KeepAliveService.update(context, this)
    }

    fun setName(name: String): Boolean {
        val cleaned = Wire.cleanName(name)
        if (cleaned.isEmpty()) return false
        myName = cleaned
        settings = settings.copy(name = cleaned)
        saveSettings()
        net?.setName(cleaned)
        startNetwork()
        KeepAliveService.update(context, this)
        return true
    }

    private fun saveSettings() = store.write(Settings.serializer(), settings, "settings.json")

    fun checkForUpdate() {
        if (System.currentTimeMillis() - lastUpdateCheck < 12 * 3600 * 1000L) return
        lastUpdateCheck = System.currentTimeMillis()
        Updates.latest { found ->
            main.post {
                if (found == null) return@post
                update = found
                if (settings.announced != found.first) {
                    settings = settings.copy(announced = found.first)
                    saveSettings()
                    notifier.post(
                        Notifier.UPDATES, "update", "Sandesh ${found.first} is out",
                        "Tap to download the new Android app.", Notifier.Kind.Update,
                    )
                }
            }
        }
    }

    // A notification was tapped: open that chat (or stream).
    fun show(chat: String) {
        if (chat.startsWith("live:")) {
            live.watch(chat.removePrefix("live:"))
            return
        }
        if (chat == "files") {
            ui.openChat = null
            ui.tab = "files"
            return
        }
        if (chat == "update") {
            ui.openChat = null
            ui.tab = "account"
            return
        }
        val peer = peers[chat] ?: return
        ui.tab = if (peer.isGroup) "groups" else "chats"
        ui.openChat = chat
    }

    // MARK: Network events

    private inner class Events : Net.Events {
        override fun seen(id: String, name: String) { main.post { this@AppModel.seen(id, name) } }
        override fun gone(id: String) { main.post { this@AppModel.gone(id) } }
        override fun received(peer: String, name: String, envelope: JsonObject) { main.post { this@AppModel.received(peer, name, envelope) } }
        override fun delivered(peer: String, id: String) { main.post { this@AppModel.delivered(peer, id) } }
        override fun serveProgress(offer: String, done: Long, speed: Double) { main.post { this@AppModel.serveProgress(offer, done, speed) } }
        override fun serveFinished(offer: String, ok: Boolean, error: String) { main.post { this@AppModel.serveFinished(offer, ok, error) } }
        override fun downloadProgress(offer: String, done: Long, speed: Double) { main.post { this@AppModel.downloadProgress(offer, done, speed) } }
        override fun downloadFinished(offer: String, ok: Boolean, error: String) { main.post { this@AppModel.downloadFinished(offer, ok, error) } }
        override fun mediaFrame(peer: String, call: String, type: Int, data: ByteArray) {
            this@AppModel.call.frame(peer, call, type, data)
            live.frame(peer, call, type, data)
        }
        override fun mediaClosed(peer: String, call: String) {
            main.post {
                this@AppModel.call.mediaClosed(peer, call)
                live.mediaClosed(peer, call)
            }
        }
        override fun relayStatus(status: String) { main.post { this@AppModel.relayStatus = status } }
        override fun tailnetPeer(host: String) {
            main.post {
                if (host !in settings.tailnet) {
                    settings = settings.copy(tailnet = (listOf(host) + settings.tailnet).take(32))
                    saveSettings()
                    applyConnections()
                }
            }
        }
    }

    // MARK: Connections

    fun setLan(on: Boolean) = changeConnections { it.copy(lan = on) }
    fun setTailscale(on: Boolean) = changeConnections { it.copy(tailscale = on) }
    fun setRelayOn(on: Boolean) {
        if (on && Relay.Info.parse(settings.relayLink) == null) return
        changeConnections { it.copy(relayOn = on) }
    }

    // An error to show, or null when it worked.
    fun setRelayLink(raw: String): String? {
        val link = raw.trim()
        if (link.isEmpty()) {
            changeConnections { it.copy(relayLink = "", relayOn = false) }
            return null
        }
        if (Relay.Info.parse(link) == null) return "That isn't a relay link. It starts with sandesh://relay? and comes from the relay when it starts."
        changeConnections { it.copy(relayLink = link, relayOn = true) }
        return null
    }

    fun addAddress(raw: String): String? {
        val address = raw.trim()
        if (address.isEmpty() || address.contains(' ') || address.length > 253) {
            return "Type an address like 192.168.1.20, 100.101.102.103, or a Tailscale name like laptop"
        }
        if (settings.addresses.any { it.equals(address, ignoreCase = true) }) return null
        changeConnections { it.copy(addresses = it.addresses + address) }
        return null
    }

    fun removeAddress(address: String) = changeConnections { it.copy(addresses = it.addresses - address) }

    private fun changeConnections(change: (Settings) -> Settings) {
        settings = change(settings)
        saveSettings()
        applyConnections()
    }

    private var resolving = false
    private var resolveAgain = false

    // Typed-in names are looked up off the main thread, then everything goes
    // to the network side. Runs again every minute, since names can move.
    fun applyConnections() {
        val net = net ?: return
        val s = settings
        if (resolving) {
            resolveAgain = true
            return
        }
        resolving = true
        Thread {
            val resolved = s.addresses.flatMap { address ->
                runCatching { java.net.InetAddress.getAllByName(address).filterIsInstance<java.net.Inet4Address>().map { it.hostAddress!! } }
                    .getOrDefault(emptyList())
            }
            val targets = (resolved + if (s.tailscale) s.tailnet else emptyList()).distinct()
            main.post {
                resolving = false
                net.configure(s.lan, s.tailscale, targets, Relay.Info.parse(s.relayLink), s.relayOn)
                if (resolveAgain) {
                    resolveAgain = false
                    applyConnections()
                }
            }
        }.start()
    }

    // For calls and streams: send if they're around.
    fun signal(peer: String, envelope: JsonObject): Boolean {
        val net = net ?: return false
        if (peer !in online) return false
        return net.send(peer, envelope)
    }

    fun nameOf(peer: String): String = peers[peer]?.name ?: "Someone"

    private fun seen(id: String, name: String) {
        online = online + id
        val known = peers[id]
        if (known == null) {
            peers[id] = Peer(id = id, name = name.ifEmpty { "Someone" })
            savePeers()
        } else if (name.isNotEmpty() && known.name != name) {
            peers[id] = known.copy(name = name)
            savePeers()
        }
        flush(id)
        for (group in groups) if (id in members(group.id)) flushGroup(group.id, only = id)
        // Downloads cut off when they went away pick up where they stopped.
        for (t in transfers) {
            if (t.peer == id && !t.out && t.state == "failed" && !t.error.startsWith("Can't")) {
                attempts[t.id] = 0
                startDownload(t.id)
            }
        }
    }

    private fun gone(id: String) {
        online = online - id
        call.peerGone(id)
        live.peerGone(id)
    }

    fun isOnline(chat: String): Boolean {
        val peer = peers[chat] ?: return false
        return if (peer.isGroup) members(chat).any { it in online } else chat in online
    }

    private fun received(peer: String, name: String, envelope: JsonObject) {
        val type = envelope.str("t") ?: ""
        // Nothing from someone you blocked gets through.
        if (peers[peer]?.blocked == true) return
        if (type == "unsend") {
            val group = envelope.str("group")
            val chatId = group ?: peer
            if (group != null) {
                val g = peers[group] ?: return
                if (!g.isGroup || g.members?.any { it.id == peer } != true) return
            }
            val id = envelope.str("msg") ?: return
            val messages = chat(chatId).toMutableList()
            val i = messages.indexOfFirst { it.id == id && !it.out && it.offer == null && (group == null || it.from == peer) }
            if (i < 0) return
            messages[i] = messages[i].copy(kind = "deleted", text = "")
            chats[chatId] = messages
            saveChat(chatId)
            if (i == messages.size - 1) updatePeer(chatId) { it.copy(lastText = "Message deleted") }
            return
        }
        if (type == "clear") {
            if (peers[peer] == null) return
            chats[peer] = emptyList()
            updatePeer(peer) { it.copy(lastText = "", unread = 0) }
            record(peer, Message(Wire.newId(), out = false, text = "deleted this chat", ts = nowMs(), status = "received", from = peer, kind = "note"))
            return
        }
        if (type.startsWith("live")) { live.signal(peer, envelope); return }
        if (type.startsWith("call")) { call.signal(peer, envelope); return }
        // Nobody can see or control this phone: Sandesh has no way to grant
        // it. Anyone who asks is told no at once.
        if (type.startsWith("remote")) {
            val id = envelope.str("remote")?.take(64)
            if (type == "remote" && !id.isNullOrEmpty()) signal(peer, json("t" to "remote-no", "remote" to id, "reason" to "busy"))
            return
        }
        val known = peers[peer]
        if (known == null) {
            peers[peer] = Peer(id = peer, name = name.ifEmpty { "Someone" })
            savePeers()
        } else if (known.name == "Someone" && name.isNotEmpty()) {
            peers[peer] = known.copy(name = name)
            savePeers()
        }
        if (type == "gmsg" || type == "gnote" || (type == "offer" && envelope["group"] != null)) {
            if (!adoptGroup(peer, envelope)) return
            val group = envelope.str("group") ?: return
            if (type == "offer") { offerReceived(peer, envelope, group); return }
            val id = envelope.str("id") ?: return
            val text = envelope.str("text")?.take(Wire.MAX_TEXT) ?: return
            if (id.isEmpty() || id.length > 64 || text.isBlank() || chat(group).any { it.id == id }) return
            record(group, Message(id, out = false, text = text, ts = nowMs(), status = "received", from = peer, kind = if (type == "gnote") "note" else null))
            if (type == "gmsg") notify(group, peers[group]?.name ?: "Group", "${memberName(group, peer)}: $text")
            return
        }
        when (type) {
            "gleave" -> {
                val group = envelope.str("group") ?: return
                val g = peers[group] ?: return
                if (!g.isGroup || g.members?.any { it.id == peer } != true) return
                peers[group] = g.copy(members = g.members.filter { it.id != peer })
                savePeers()
                record(group, Message(Wire.newId(), out = false, text = "left", ts = nowMs(), status = "received", from = peer, kind = "note"))
            }
            "msg" -> {
                val id = envelope.str("id") ?: return
                val text = envelope.str("text")?.take(Wire.MAX_TEXT) ?: return
                if (id.isEmpty() || id.length > 64 || text.isBlank() || chat(peer).any { it.id == id }) return
                record(peer, Message(id, out = false, text = text, ts = nowMs(), status = "received"))
                notify(peer, peers[peer]?.name ?: "Sandesh", text)
            }
            "offer" -> offerReceived(peer, envelope, null)
            else -> {
                val offer = envelope.str("offer") ?: return
                val i = transfers.indexOfFirst { it.id == offer }
                if (i < 0 || transfers[i].peer != peer) return
                val t = transfers[i]
                if (type == "accept" && t.out && t.state == "waiting") {
                    setTransfer(offer) { it.copy(state = "active", error = "") }
                } else if (type == "decline" && t.out && (t.state == "waiting" || t.state == "active")) {
                    withdraw(offer)
                    setTransfer(offer) { it.copy(state = "declined") }
                } else if (type == "cancel" && !t.isFinal) {
                    if (t.out) {
                        withdraw(offer)
                        setTransfer(offer) { it.copy(state = "cancelled") }
                    } else if (t.state == "active") {
                        userStop[offer] = "cancel"
                        net?.stopDownload(offer, "Cancelled")
                    } else {
                        setTransfer(offer) { it.copy(state = "cancelled") }
                        removePartials(t)
                    }
                }
                speeds.remove(offer)
                saveTransfers()
            }
        }
    }

    private fun notify(chat: String, title: String, body: String) {
        if (active && current == chat) return
        notifier.message(chat, title, body)
    }

    private fun offerReceived(peer: String, envelope: JsonObject, group: String?) {
        val chatId = group ?: peer
        val messageId = envelope.str("id") ?: return
        val offer = envelope.str("offer") ?: return
        if (messageId.isEmpty() || messageId.length > 64) return
        if (offer.length != 36 || !offer.all { it in '0'..'9' || it in 'a'..'f' || it == '-' }) return
        if (chat(chatId).any { it.id == messageId } || transfers.any { it.id == offer }) return
        val entries = Wire.entries(envelope["files"]) ?: return
        val t = Transfer(
            id = offer, peer = peer, peerName = memberName(chatId, peer), name = Wire.describe(entries),
            out = false, entries = entries, total = entries.sumOf { it.s }, state = "incoming", ts = nowMs(),
            group = group, groupName = group?.let { peers[it]?.name },
        )
        transfers = listOf(t) + transfers
        saveTransfers()
        record(chatId, Message(messageId, out = false, text = t.name, ts = nowMs(), status = "received", offer = offer, from = if (group == null) null else peer))
        notify(
            chatId,
            if (group == null) "${t.peerName} wants to send you something" else "${t.peerName} shared in ${t.groupName ?: "a group"}",
            "${t.name} (${Format.size(t.total)})",
        )
    }

    private fun delivered(peer: String, id: String) {
        // A message to them, or to a group they're in.
        val candidates = listOf(peer) + groups.filter { peer in members(it.id) }.map { it.id }
        for (chatId in candidates) {
            val messages = chat(chatId).toMutableList()
            val i = messages.indexOfFirst { it.id == id }
            if (i < 0) continue
            val m = messages[i]
            messages[i] = if (peers[chatId]?.isGroup == true) {
                val waiting = m.waiting?.filter { it != peer }
                m.copy(waiting = waiting, status = if (waiting.isNullOrEmpty()) "sent" else m.status)
            } else {
                m.copy(status = "sent")
            }
            chats[chatId] = messages
            saveChat(chatId)
            return
        }
    }

    // MARK: Groups

    fun members(group: String): List<String> = (peers[group]?.members ?: emptyList()).map { it.id }.filter { it != myId }

    fun memberNames(group: String): String =
        (peers[group]?.members ?: emptyList()).joinToString(", ") { if (it.id == myId) "You" else it.name }

    fun memberName(chat: String, id: String): String {
        peers[id]?.let { if (!it.isGroup) return it.name }
        return peers[chat]?.members?.firstOrNull { it.id == id }?.name ?: "Someone"
    }

    // Every group envelope carries the group, so a member who missed an
    // earlier one still learns its name and who's in it. Only members can
    // speak in it, and a newer member list replaces an older one.
    private fun adoptGroup(from: String, envelope: JsonObject): Boolean {
        val group = envelope.str("group") ?: return false
        if (!Wire.isGroupId(group)) return false
        val name = Wire.cleanName(envelope.str("gname") ?: "")
        val rev = envelope.double("rev")?.toLong() ?: 0L
        val list = ArrayList<Member>()
        for (m in envelope.arr("members") ?: emptyList()) {
            val obj = m as? JsonObject ?: continue
            val id = obj.str("id") ?: continue
            if (!Wire.isPeerId(id) || list.size >= 256 || list.any { it.id == id }) continue
            list.add(Member(id, Wire.cleanName(obj.str("name") ?: "")))
        }
        val hasMe = list.any { it.id == myId }
        val hasSender = list.any { it.id == from }
        val existing = peers[group]
        if (existing != null) {
            if (!existing.isGroup || existing.members?.any { it.id == from } != true) return false
            if (rev > existing.rev && hasMe && hasSender && name.isNotEmpty()) {
                peers[group] = existing.copy(name = name, members = list, rev = rev)
                savePeers()
            }
        } else {
            if (!hasMe || !hasSender || name.isEmpty()) return false
            peers[group] = Peer(id = group, name = name, lastTime = nowMs(), group = true, members = list, rev = rev)
            savePeers()
        }
        return true
    }

    private fun groupMeta(group: String): JsonObject {
        val g = peers[group] ?: return JsonObject(emptyMap())
        return json(
            "group" to group, "gname" to g.name, "rev" to g.rev,
            "members" to (g.members ?: emptyList()).map { mapOf("id" to it.id, "name" to it.name) },
        )
    }

    fun createGroup(name: String, ids: Set<String>): String? {
        val cleaned = Wire.cleanName(name)
        val list = arrayListOf(Member(myId, myName))
        for (id in ids.sorted()) {
            if (!Wire.isPeerId(id) || id == myId) continue
            val p = peers[id] ?: continue
            if (!p.isGroup) list.add(Member(id, p.name))
        }
        if (cleaned.isEmpty() || list.size < 2) {
            problem = if (cleaned.isEmpty()) "Give the group a name" else "Pick at least one person for the group"
            return null
        }
        val group = Wire.newId()
        peers[group] = Peer(id = group, name = cleaned, lastTime = nowMs(), group = true, members = list, rev = nowMs())
        savePeers()
        note(group, "created the group")
        return group
    }

    fun addToGroup(group: String, ids: Set<String>) {
        val g = peers[group] ?: return
        if (!g.isGroup) return
        val members = (g.members ?: emptyList()).toMutableList()
        val added = ArrayList<String>()
        for (id in ids.sorted()) {
            if (members.any { it.id == id }) continue
            val p = peers[id] ?: continue
            if (p.isGroup) continue
            members.add(Member(id, p.name))
            added.add(p.name)
        }
        if (added.isEmpty()) return
        peers[group] = g.copy(members = members, rev = nowMs())
        savePeers()
        note(group, "added ${added.joinToString(", ")}")
    }

    fun leaveGroup(group: String) {
        if (peers[group]?.isGroup != true) return
        val net = net ?: return
        for (id in members(group).filter { it in online }) net.send(id, json("t" to "gleave", "group" to group))
        peers.remove(group)
        chats.remove(group)
        store.remove("chats/$group.json")
        savePeers()
        if (ui.openChat == group) ui.openChat = null
    }

    private fun note(group: String, text: String) {
        val to = members(group)
        record(group, Message(Wire.newId(), out = true, text = text, ts = nowMs(), status = if (to.isEmpty()) "sent" else "pending", kind = "note", waiting = to))
        flushGroup(group)
    }

    // MARK: Chat

    fun chat(chatId: String): List<Message> {
        chats[chatId]?.let { return it }
        val messages = store.readList(Message.serializer(), "chats/$chatId.json") ?: emptyList()
        chats[chatId] = messages
        return messages
    }

    fun open(chatId: String) {
        current = chatId
        chat(chatId)
        notifier.clear(chatId)
        if ((peers[chatId]?.unread ?: 0) > 0) updatePeer(chatId) { it.copy(unread = 0) }
    }

    fun close(chatId: String) {
        if (current == chatId) current = null
    }

    fun send(text: String, chatId: String) {
        val trimmed = text.trim()
        if (trimmed.isEmpty() || peers[chatId]?.blocked == true) return
        val group = peers[chatId]?.isGroup == true
        val to = if (group) members(chatId) else emptyList()
        record(
            chatId,
            Message(
                Wire.newId(), out = true, text = text.trim().take(Wire.MAX_TEXT), ts = nowMs(),
                status = if (group && to.isEmpty()) "sent" else "pending", waiting = if (group) to else null,
            ),
        )
        if (group) flushGroup(chatId) else flush(chatId)
    }

    // MARK: Blocking and deleting

    fun setBlocked(peer: String, blocked: Boolean) {
        val p = peers[peer] ?: return
        if (p.isGroup) return
        peers[peer] = p.copy(blocked = blocked)
        if (blocked && call.peer == peer) call.hangUp()
        savePeers()
    }

    // Yours can be deleted for everyone (it becomes "deleted" on every
    // side); anything can be deleted just here.
    fun deleteMessage(id: String, chatId: String, forEveryone: Boolean) {
        val messages = chat(chatId).toMutableList()
        val i = messages.indexOfFirst { it.id == id }
        if (i < 0) return
        val m = messages[i]
        val group = peers[chatId]?.isGroup == true
        if (forEveryone && m.out && m.offer == null) {
            var envelope = json("t" to "unsend", "msg" to id)
            if (group) envelope = envelope + json("group" to chatId)
            val to = if (group) members(chatId) else listOf(chatId)
            for (peer in to) net?.send(peer, envelope)
            messages[i] = m.copy(kind = "deleted", text = "", status = "sent", waiting = null)
            if (i == messages.size - 1) updatePeer(chatId) { it.copy(lastText = "Message deleted") }
        } else {
            messages.removeAt(i)
        }
        chats[chatId] = messages
        saveChat(chatId)
        savePeers()
    }

    fun deleteChat(chatId: String, forBoth: Boolean) {
        if (forBoth && peers[chatId]?.isGroup != true) net?.send(chatId, json("t" to "clear"))
        chats[chatId] = emptyList()
        saveChat(chatId)
        updatePeer(chatId) { it.copy(lastText = "", unread = 0) }
    }

    fun safetyCode(peer: String): String = Wire.safetyCode(myId, peer)

    private fun record(chatId: String, message: Message) {
        chats[chatId] = chat(chatId) + message
        saveChat(chatId)
        val p = peers[chatId]
        if (p != null) {
            val who = if (message.out) "You" else message.from?.let { memberName(chatId, it) }
            val last = when {
                message.isNote -> "${who ?: ""} ${message.text}"
                message.offer != null -> (who?.let { "$it: " } ?: "") + "📎 " + message.text
                else -> (if (p.isGroup || message.out) (who?.let { "$it: " } ?: "") else "") + message.text
            }
            val unread = if (!message.out && !message.isNote && (current != chatId || !active)) p.unread + 1 else p.unread
            peers[chatId] = p.copy(lastText = last, lastTime = message.ts, unread = unread)
            savePeers()
        }
        if (!message.out && !message.isNote && active) tick()
    }

    private fun tick() {
        val vibrator = context.getSystemService(Vibrator::class.java) ?: return
        if (vibrator.hasVibrator()) quietly { vibrator.vibrate(VibrationEffect.createPredefined(VibrationEffect.EFFECT_TICK)) }
    }

    private fun envelope(message: Message, chatId: String, recipient: String): JsonObject? {
        val group = peers[chatId]?.isGroup == true
        var envelope: JsonObject
        if (message.offer != null) {
            val ids = message.offers ?: listOf(message.offer)
            val t = transfers.firstOrNull { it.id in ids && it.peer == recipient } ?: return null
            if (t.state != "waiting" && t.state != "active") return null
            envelope = json("t" to "offer", "id" to message.id, "offer" to t.id, "total" to t.total, "files" to Wire.entriesToJson(t.entries))
        } else if (group) {
            envelope = json("t" to if (message.isNote) "gnote" else "gmsg", "id" to message.id, "text" to message.text, "ts" to message.ts)
        } else {
            return json("t" to "msg", "id" to message.id, "text" to message.text, "ts" to message.ts)
        }
        if (group) envelope = groupMeta(chatId) + envelope
        return envelope
    }

    // Sends everything still unacknowledged. The receiver ignores ids it has
    // already seen, so sending twice is harmless.
    private fun flush(peer: String) {
        val net = net ?: return
        if (peer !in online) return
        for (m in chat(peer)) {
            if (m.out && m.status == "pending") envelope(m, peer, peer)?.let { net.send(peer, it) }
        }
    }

    private fun flushGroup(group: String, only: String? = null) {
        val net = net ?: return
        for (m in chat(group)) {
            if (!m.out || m.status != "pending") continue
            for (member in m.waiting ?: emptyList()) {
                if (member !in online || (only != null && only != member)) continue
                envelope(m, group, member)?.let { net.send(member, it) }
            }
        }
    }

    private fun flushAll() {
        for (peer in online) flush(peer)
        for (group in groups) flushGroup(group.id)
    }

    // MARK: Sending files

    // Files picked from the phone, served straight from where they are
    // while the offer stands.
    fun offer(uris: List<Uri>, chatId: String, folder: Boolean = false) {
        if (uris.isEmpty()) return
        preparing = true
        Thread {
            val result = runCatching { Picked.manifest(context, uris, folder) }
            main.post {
                preparing = false
                result.fold(
                    onSuccess = { (entries, sources) -> createOffer(chatId, entries, sources) },
                    onFailure = { problem = it.message ?: "Can't read those files" },
                )
            }
        }.start()
    }

    private fun createOffer(chatId: String, entries: List<Entry>, sources: List<Source>) {
        val net = net ?: return
        val group = peers[chatId]?.isGroup == true
        val recipients = if (group) members(chatId) else listOf(chatId)
        if (recipients.isEmpty()) { problem = "Nobody else is in this group"; return }
        val name = Wire.describe(entries)
        val total = entries.sumOf { it.s }
        val ids = ArrayList<String>()
        val added = ArrayList<Transfer>()
        for (member in recipients) {
            val id = Wire.newId()
            ids.add(id)
            added.add(
                Transfer(
                    id = id, peer = member, peerName = memberName(chatId, member), name = name, out = true,
                    entries = entries, total = total, state = "waiting", ts = nowMs(),
                    group = if (group) chatId else null, groupName = if (group) peers[chatId]?.name else null,
                ),
            )
            net.offers[id] = Net.Offer(member, entries, sources)
        }
        transfers = added + transfers
        sharedFiles[ids[0]] = ids.toMutableSet()
        saveTransfers()
        record(
            chatId,
            Message(
                Wire.newId(), out = true, text = name, ts = nowMs(), status = "pending", offer = ids[0],
                offers = if (group) ids else null, waiting = if (group) recipients else null,
            ),
        )
        if (group) flushGroup(chatId) else flush(chatId)
    }

    // Stops serving an offer.
    private fun withdraw(offer: String) {
        net?.offers?.remove(offer)
        val owner = sharedFiles.entries.firstOrNull { offer in it.value }?.key ?: return
        sharedFiles[owner]?.remove(offer)
        if (sharedFiles[owner].isNullOrEmpty()) sharedFiles.remove(owner)
    }

    private fun serveProgress(offer: String, done: Long, speed: Double) {
        val t = transfers.firstOrNull { it.id == offer } ?: return
        if (!t.out || t.isFinal) return
        setTransfer(offer) { it.copy(done = done, state = if (it.state == "waiting") "active" else it.state) }
        speeds[offer] = speed
    }

    private fun serveFinished(offer: String, ok: Boolean, error: String) {
        val t = transfers.firstOrNull { it.id == offer } ?: return
        if (!t.out || t.isFinal) return
        speeds.remove(offer)
        if (ok) {
            setTransfer(offer) { it.copy(state = "done", done = it.total, error = "") }
            withdraw(offer)
        } else {
            // They resume on their own when they can; keep the offer up.
            setTransfer(offer) { it.copy(error = error) }
        }
        saveTransfers()
    }

    // MARK: Receiving files

    fun accept(offer: String) {
        val t = transfers.firstOrNull { it.id == offer } ?: return
        if (t.out || t.state != "incoming") return
        val free = store.downloads.usableSpace
        if (t.total > free) {
            problem = "${t.name} needs ${Format.size(t.total)} but the phone has ${Format.size(free)} free."
            return
        }
        val reserved = transfers.filter { !it.out && !it.isFinal }.mapNotNull { it.topTarget }.toSet()
        val targets = Wire.planTargets(store.downloads, t.entries, reserved)
        setTransfer(offer) { it.copy(targets = targets) }
        control(t.peer, "accept", offer)
        startDownload(offer)
    }

    fun decline(offer: String) {
        val t = transfers.firstOrNull { it.id == offer } ?: return
        if (t.state != "incoming") return
        setTransfer(offer) { it.copy(state = "declined") }
        control(t.peer, "decline", offer)
        saveTransfers()
    }

    fun cancel(offer: String) {
        val t = transfers.firstOrNull { it.id == offer } ?: return
        if (t.isFinal) return
        control(t.peer, "cancel", offer)
        if (t.out) {
            setTransfer(offer) { it.copy(state = "cancelled") }
            withdraw(offer)
        } else if (t.state == "active") {
            userStop[offer] = "cancel"
            net?.stopDownload(offer, "Cancelled")
            return
        } else {
            setTransfer(offer) { it.copy(state = "cancelled") }
            removePartials(t)
        }
        speeds.remove(offer)
        saveTransfers()
    }

    fun pause(offer: String) {
        val t = transfers.firstOrNull { it.id == offer } ?: return
        if (t.out || t.state != "active") return
        userStop[offer] = "pause"
        net?.stopDownload(offer, "Paused")
    }

    fun resume(offer: String) {
        val t = transfers.firstOrNull { it.id == offer } ?: return
        if (t.out || (t.state != "paused" && t.state != "failed")) return
        attempts[offer] = 0
        startDownload(offer)
    }

    fun clearFinished() {
        transfers = transfers.filter { !(it.isFinal || (it.out && it.state == "failed")) }
        saveTransfers()
    }

    private fun startDownload(offer: String) {
        val net = net ?: return
        val t = transfers.firstOrNull { it.id == offer } ?: return
        val targets = t.targets ?: return
        userStop.remove(offer)
        setTransfer(offer) { it.copy(state = "active", error = "") }
        saveTransfers()
        net.download(Net.Job(offer, t.peer, t.entries, targets.map { File(store.downloads, it) }))
    }

    private fun downloadProgress(offer: String, done: Long, speed: Double) {
        val t = transfers.firstOrNull { it.id == offer } ?: return
        if (t.state != "active") return
        setTransfer(offer) { it.copy(done = done) }
        speeds[offer] = speed
    }

    private fun downloadFinished(offer: String, ok: Boolean, error: String) {
        val t = transfers.firstOrNull { it.id == offer } ?: return
        speeds.remove(offer)
        val stop = userStop.remove(offer)
        when {
            ok -> {
                setTransfer(offer) { it.copy(state = "done", done = it.total) }
                attempts.remove(offer)
                t.targets?.let { targets ->
                    MediaScannerConnection.scanFile(context, targets.map { File(store.downloads, it).path }.toTypedArray(), null, null)
                }
                if (!active) {
                    notifier.post(
                        Notifier.FILES, "got-$offer", "Received ${t.name}", "From ${t.who} · ${Format.size(t.total)}",
                        Notifier.Kind.Chat(t.group ?: t.peer),
                    )
                }
            }
            stop == "cancel" -> {
                setTransfer(offer) { it.copy(state = "cancelled") }
                removePartials(t)
            }
            stop == "pause" -> setTransfer(offer) { it.copy(state = "paused") }
            else -> {
                // A dropped connection resumes from the exact byte, a few times.
                val attempt = (attempts[offer] ?: 0) + 1
                attempts[offer] = attempt
                setTransfer(offer) { it.copy(state = "failed", error = error) }
                if (attempt <= 5) {
                    main.postDelayed({
                        val now = transfers.firstOrNull { it.id == offer }
                        if (now != null && now.state == "failed" && now.peer in online) startDownload(offer)
                    }, 2000)
                }
            }
        }
        saveTransfers()
    }

    private fun removePartials(t: Transfer) {
        for (target in t.targets ?: return) File(store.downloads, "$target.part").delete()
    }

    private fun control(peer: String, type: String, offer: String) {
        net?.send(peer, json("t" to type, "offer" to offer))
    }

    fun fileFor(t: Transfer): File? = t.topTarget?.let { File(store.downloads, it) }

    private fun setTransfer(id: String, change: (Transfer) -> Transfer) {
        transfers = transfers.map { if (it.id == id) change(it) else it }
    }

    private fun updatePeer(id: String, change: (Peer) -> Peer) {
        val p = peers[id] ?: return
        peers[id] = change(p)
        savePeers()
    }

    // MARK: Saving

    private val savePeersNow = Runnable { store.writeList(Peer.serializer(), peers.values.toList(), "peers.json") }

    private fun savePeers() {
        main.removeCallbacks(savePeersNow)
        main.postDelayed(savePeersNow, 500)
    }

    private fun saveChat(chatId: String) {
        chats[chatId]?.let { store.writeList(Message.serializer(), it, "chats/$chatId.json") }
    }

    private fun saveTransfers() = store.writeList(Transfer.serializer(), transfers, "transfers.json")

    companion object {
        val apiLevel: Int get() = Build.VERSION.SDK_INT
    }
}

inline fun quietly(block: () -> Unit) = io.github.priyanshu643.sandesh.core.quietly(block)
