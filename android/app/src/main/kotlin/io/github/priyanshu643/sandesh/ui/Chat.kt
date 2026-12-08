@file:OptIn(ExperimentalMaterial3Api::class, ExperimentalFoundationApi::class)

package io.github.priyanshu643.sandesh.ui

import android.content.ClipData
import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.animateContentSize
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.scaleOut
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.automirrored.rounded.Send
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.Block
import androidx.compose.material.icons.rounded.Call
import androidx.compose.material.icons.rounded.Delete
import androidx.compose.material.icons.rounded.Description
import androidx.compose.material.icons.rounded.Done
import androidx.compose.material.icons.rounded.DoneAll
import androidx.compose.material.icons.rounded.Folder
import androidx.compose.material.icons.rounded.Lock
import androidx.compose.material.icons.automirrored.rounded.Logout
import androidx.compose.material.icons.rounded.Mouse
import androidx.compose.material.icons.rounded.MoreVert
import androidx.compose.material.icons.rounded.PersonAdd
import androidx.compose.material.icons.rounded.PhotoLibrary
import androidx.compose.material.icons.rounded.Schedule
import androidx.compose.material.icons.rounded.Tv
import androidx.compose.material.icons.rounded.Videocam
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Checkbox
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TextField
import androidx.compose.material3.TextFieldDefaults
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.platform.ClipEntry
import androidx.compose.ui.platform.LocalClipboard
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.text.font.FontStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.priyanshu643.sandesh.AppModel
import io.github.priyanshu643.sandesh.MainActivity
import io.github.priyanshu643.sandesh.Message
import io.github.priyanshu643.sandesh.Peer
import io.github.priyanshu643.sandesh.Picked
import io.github.priyanshu643.sandesh.Transfer
import io.github.priyanshu643.sandesh.core.Format
import kotlinx.coroutines.launch

@Composable
fun ChatScreen(model: AppModel, chatId: String, activity: MainActivity, onBack: () -> Unit) {
    val peer = model.peers[chatId] ?: run {
        LaunchedEffect(Unit) { onBack() }
        return
    }
    val ui = model.ui
    DisposableEffect(chatId) {
        model.open(chatId)
        onDispose { model.close(chatId) }
    }
    // Files shared from another app go to whoever you open.
    LaunchedEffect(chatId) {
        if (ui.sharing.isNotEmpty()) {
            model.offer(ui.sharing.toList(), chatId)
            ui.sharing.clear()
        }
    }
    val messages = model.chats[chatId] ?: emptyList()
    val online = model.isOnline(chatId)

    Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
        Column(Modifier.fillMaxSize()) {
            ChatTopBar(model, peer, online, activity, onBack)
            Messages(model, peer, messages, Modifier.weight(1f))
            AnimatedContent(
                targetState = peer.blocked,
                transitionSpec = { fadeIn() togetherWith fadeOut() },
                label = "composer",
            ) { blocked ->
                if (blocked) BlockedBar(model, peer) else Composer(model, peer)
            }
        }
    }

    ui.blocking?.takeIf { it == chatId }?.let { BlockDialog(model, peer) }
    ui.deletingChat?.takeIf { it == chatId }?.let { DeleteChatDialog(model, peer) }
    ui.showingCode?.takeIf { it == chatId }?.let { SafetyCodeDialog(model, peer) }
    ui.leaving?.takeIf { it == chatId }?.let {
        AlertDialog(
            onDismissRequest = { ui.leaving = null },
            title = { Text("Leave ${peer.name}?") },
            text = { Text("You won't get its messages any more. The others are told you left.") },
            confirmButton = {
                TextButton(onClick = {
                    ui.leaving = null
                    model.leaveGroup(chatId)
                }) { Text("Leave", color = MaterialTheme.colorScheme.error) }
            },
            dismissButton = { TextButton(onClick = { ui.leaving = null }) { Text("Cancel") } },
        )
    }
    if (ui.addingTo == chatId) {
        PickPeople(
            model, title = "Add to ${peer.name}", askName = false,
            exclude = (peer.members ?: emptyList()).map { it.id }.toSet(),
            onDone = { _, picked -> model.addToGroup(chatId, picked) },
        ) { ui.addingTo = null }
    }
}

@Composable
private fun ChatTopBar(model: AppModel, peer: Peer, online: Boolean, activity: MainActivity, onBack: () -> Unit) {
    var menu by remember { mutableStateOf(false) }
    val ui = model.ui
    TopAppBar(
        navigationIcon = { IconButton(onClick = onBack) { Icon(Icons.AutoMirrored.Rounded.ArrowBack, "Back") } },
        title = {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Avatar(peer, online = online, size = 40.dp)
                Spacer(Modifier.width(12.dp))
                Column {
                    Text(peer.name, style = MaterialTheme.typography.titleMedium, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    AnimatedContent(
                        targetState = when {
                            peer.isGroup -> model.memberNames(peer.id)
                            peer.blocked -> "Blocked"
                            online -> "Nearby"
                            else -> "Not around · messages wait for them"
                        },
                        transitionSpec = { fadeIn() togetherWith fadeOut() },
                        label = "status",
                    ) { status ->
                        Text(
                            status,
                            style = MaterialTheme.typography.labelMedium,
                            color = if (online && !peer.isGroup) Online else MaterialTheme.colorScheme.onSurfaceVariant,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis,
                        )
                    }
                }
            }
        },
        actions = {
            if (!peer.isGroup && !peer.blocked) {
                IconButton(onClick = { activity.withPermissions(activity.callPermissions(false)) { model.call.start(peer.id, video = false) } }, enabled = online) {
                    Icon(Icons.Rounded.Call, "Voice call")
                }
                IconButton(onClick = { activity.withPermissions(activity.callPermissions(true)) { model.call.start(peer.id, video = true) } }, enabled = online) {
                    Icon(Icons.Rounded.Videocam, "Video call")
                }
            }
            Box {
                IconButton(onClick = { menu = true }) { Icon(Icons.Rounded.MoreVert, "More") }
                DropdownMenu(expanded = menu, onDismissRequest = { menu = false }, shape = MaterialTheme.shapes.medium) {
                    fun pick(action: () -> Unit) {
                        menu = false
                        action()
                    }
                    if (peer.isGroup) {
                        DropdownMenuItem(text = { Text("Add people") }, leadingIcon = { Icon(Icons.Rounded.PersonAdd, null) }, onClick = { pick { ui.addingTo = peer.id } })
                        DropdownMenuItem(text = { Text("Delete chat") }, leadingIcon = { Icon(Icons.Rounded.Delete, null) }, onClick = { pick { ui.deletingChat = peer.id } })
                        HorizontalDivider()
                        DropdownMenuItem(
                            text = { Text("Leave group", color = MaterialTheme.colorScheme.error) },
                            leadingIcon = { Icon(Icons.AutoMirrored.Rounded.Logout, null, tint = MaterialTheme.colorScheme.error) },
                            onClick = { pick { ui.leaving = peer.id } },
                        )
                    } else {
                        if (!peer.blocked) {
                            DropdownMenuItem(
                                text = { Text("See their screen") }, enabled = online,
                                leadingIcon = { Icon(Icons.Rounded.Tv, null) }, onClick = { pick { model.remote.ask(peer.id, "screen") } },
                            )
                            DropdownMenuItem(
                                text = { Text("Control their screen") }, enabled = online,
                                leadingIcon = { Icon(Icons.Rounded.Mouse, null) }, onClick = { pick { model.remote.ask(peer.id, "control") } },
                            )
                            HorizontalDivider()
                        }
                        DropdownMenuItem(text = { Text("Encryption") }, leadingIcon = { Icon(Icons.Rounded.Lock, null) }, onClick = { pick { ui.showingCode = peer.id } })
                        DropdownMenuItem(
                            text = { Text(if (peer.blocked) "Unblock" else "Block") },
                            leadingIcon = { Icon(Icons.Rounded.Block, null) },
                            onClick = { pick { if (peer.blocked) model.setBlocked(peer.id, false) else ui.blocking = peer.id } },
                        )
                        DropdownMenuItem(text = { Text("Delete chat…") }, leadingIcon = { Icon(Icons.Rounded.Delete, null) }, onClick = { pick { ui.deletingChat = peer.id } })
                    }
                }
            }
        },
        colors = TopAppBarDefaults.topAppBarColors(containerColor = MaterialTheme.colorScheme.surfaceContainer),
    )
}

@Composable
private fun Messages(model: AppModel, peer: Peer, messages: List<Message>, modifier: Modifier) {
    val list = rememberLazyListState()
    // Messages already there when the chat opened don't animate; new ones do.
    val known = remember(peer.id) { messages.map { it.id }.toHashSet() }
    val reversed = messages.asReversed()
    LaunchedEffect(messages.size) {
        if (list.firstVisibleItemIndex <= 2) list.animateScrollToItem(0)
    }
    if (messages.isEmpty()) {
        Box(modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
            Column(horizontalAlignment = Alignment.CenterHorizontally, modifier = Modifier.padding(32.dp)) {
                Icon(Icons.Rounded.Lock, null, tint = MaterialTheme.colorScheme.onSurfaceVariant)
                Spacer(Modifier.height(8.dp))
                Text(
                    "Messages go straight to ${if (peer.isGroup) "everyone in ${peer.name}" else peer.name} over your Wi-Fi, encrypted. Nothing goes through the internet.",
                    textAlign = TextAlign.Center,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                )
            }
        }
        return
    }
    LazyColumn(
        state = list,
        reverseLayout = true,
        modifier = modifier.fillMaxWidth(),
        contentPadding = PaddingValues(horizontal = 12.dp, vertical = 10.dp),
    ) {
        itemsIndexed(reversed, key = { _, m -> m.id }) { i, message ->
            // In a reversed list, the one above is i + 1 and below is i - 1.
            val above = reversed.getOrNull(i + 1)
            val below = reversed.getOrNull(i - 1)
            val sameAbove = above != null && sameSender(above, message)
            val sameBelow = below != null && sameSender(below, message)
            Box(Modifier.animateItem()) {
                Arrive(message.id !in known, message.out) {
                    when {
                        message.isNote -> Note(model, peer, message)
                        else -> Bubble(model, peer, message, sameAbove, sameBelow)
                    }
                }
            }
        }
    }
}

private fun sameSender(a: Message, b: Message) =
    !a.isNote && !b.isNote && a.out == b.out && a.from == b.from && kotlin.math.abs(a.ts - b.ts) < 5 * 60 * 1000

// New messages float up from where they came from.
@Composable
private fun Arrive(new: Boolean, out: Boolean, content: @Composable () -> Unit) {
    val progress = remember { Animatable(if (new) 0f else 1f) }
    LaunchedEffect(Unit) { if (new) progress.animateTo(1f, bouncy()) }
    Box(
        Modifier.graphicsLayer {
            val p = progress.value
            alpha = p.coerceIn(0f, 1f)
            translationY = (1f - p) * 60f
            scaleX = 0.85f + 0.15f * p
            scaleY = 0.85f + 0.15f * p
            transformOrigin = androidx.compose.ui.graphics.TransformOrigin(if (out) 1f else 0f, 1f)
        },
    ) { content() }
}

@Composable
private fun Note(model: AppModel, peer: Peer, message: Message) {
    val who = if (message.out) "You" else message.from?.let { model.memberName(peer.id, it) } ?: peer.name
    Box(Modifier.fillMaxWidth().padding(vertical = 8.dp), contentAlignment = Alignment.Center) {
        Text(
            "$who ${message.text}",
            style = MaterialTheme.typography.labelMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier
                .clip(RoundedCornerShape(50))
                .background(MaterialTheme.colorScheme.surfaceContainerHigh)
                .padding(horizontal = 12.dp, vertical = 5.dp),
        )
    }
}

@Composable
private fun Bubble(model: AppModel, peer: Peer, message: Message, sameAbove: Boolean, sameBelow: Boolean) {
    val out = message.out
    val big = 20.dp
    val small = 6.dp
    val shape = if (out) {
        RoundedCornerShape(topStart = big, topEnd = if (sameAbove) small else big, bottomEnd = if (sameBelow) small else big, bottomStart = big)
    } else {
        RoundedCornerShape(topStart = if (sameAbove) small else big, topEnd = big, bottomEnd = big, bottomStart = if (sameBelow) small else big)
    }
    val color = when {
        message.isDeleted -> MaterialTheme.colorScheme.surfaceContainerHigh
        out -> Sandesh
        else -> MaterialTheme.colorScheme.surfaceContainerHighest
    }
    val textColor = if (out && !message.isDeleted) Ink else MaterialTheme.colorScheme.onSurface
    var menu by remember { mutableStateOf(false) }
    val haptics = LocalHapticFeedback.current
    val transfer = message.offer?.let { id -> model.transfers.firstOrNull { it.id == id } }

    Column(
        Modifier.fillMaxWidth().padding(top = if (sameAbove) 2.dp else 8.dp),
        horizontalAlignment = if (out) Alignment.End else Alignment.Start,
    ) {
        if (peer.isGroup && !out && !sameAbove && message.from != null) {
            val name = model.memberName(peer.id, message.from)
            Text(
                name,
                style = MaterialTheme.typography.labelMedium,
                color = hueFor(message.from).first,
                modifier = Modifier.padding(start = 12.dp, bottom = 2.dp),
            )
        }
        Box {
            Surface(
                shape = shape,
                color = color,
                modifier = Modifier
                    .widthIn(max = 300.dp)
                    .clip(shape)
                    .combinedClickable(
                        onClick = {},
                        onLongClick = {
                            haptics.performHapticFeedback(HapticFeedbackType.LongPress)
                            menu = true
                        },
                    ),
            ) {
                when {
                    message.isDeleted -> Text(
                        "This message was deleted",
                        fontStyle = FontStyle.Italic,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.padding(horizontal = 14.dp, vertical = 9.dp),
                    )
                    message.offer != null -> FileCard(model, message, transfer, textColor)
                    else -> Text(
                        message.text,
                        color = textColor,
                        style = MaterialTheme.typography.bodyLarge,
                        modifier = Modifier.padding(horizontal = 14.dp, vertical = 9.dp),
                    )
                }
            }
            BubbleMenu(model, peer, message, menu) { menu = false }
        }
        if (!sameBelow) {
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.padding(horizontal = 8.dp, vertical = 3.dp),
            ) {
                Text(timeText(message.ts), style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
                if (out && !message.isDeleted && message.offer == null) {
                    Spacer(Modifier.width(4.dp))
                    AnimatedContent(
                        targetState = message.status,
                        transitionSpec = { scaleIn(bouncy()) + fadeIn() togetherWith scaleOut() + fadeOut() },
                        label = "status",
                    ) { status ->
                        Icon(
                            when (status) {
                                "pending" -> Icons.Rounded.Schedule
                                else -> if (peer.isGroup) Icons.Rounded.DoneAll else Icons.Rounded.Done
                            },
                            if (status == "pending") "Waiting" else "Delivered",
                            tint = if (status == "pending") MaterialTheme.colorScheme.onSurfaceVariant else MaterialTheme.colorScheme.secondary,
                            modifier = Modifier.size(14.dp),
                        )
                    }
                }
            }
        }
    }
}

@Composable
private fun BubbleMenu(model: AppModel, peer: Peer, message: Message, open: Boolean, close: () -> Unit) {
    val clipboard = LocalClipboard.current
    val scope = rememberCoroutineScope()
    DropdownMenu(expanded = open, onDismissRequest = close, shape = MaterialTheme.shapes.medium) {
        if (!message.isDeleted && message.offer == null) {
            DropdownMenuItem(text = { Text("Copy") }, onClick = {
                close()
                scope.launch { clipboard.setClipEntry(ClipEntry(ClipData.newPlainText("Message", message.text))) }
            })
        }
        DropdownMenuItem(text = { Text("Delete for me") }, onClick = {
            close()
            model.deleteMessage(message.id, peer.id, forEveryone = false)
        })
        if (message.out && !message.isDeleted && message.offer == null) {
            DropdownMenuItem(text = { Text("Delete for everyone", color = MaterialTheme.colorScheme.error) }, onClick = {
                close()
                model.deleteMessage(message.id, peer.id, forEveryone = true)
            })
        }
    }
}

// A file in the chat: what it is, how far it got, and what you can do.
@Composable
private fun FileCard(model: AppModel, message: Message, t: Transfer?, textColor: Color) {
    val context = LocalContext.current
    Column(Modifier.width(260.dp).padding(12.dp).animateContentSize(bouncy())) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Box(
                Modifier.size(42.dp).clip(RoundedCornerShape(12.dp)).background(textColor.copy(alpha = 0.12f)),
                contentAlignment = Alignment.Center,
            ) {
                Icon(
                    if (t != null && t.entries.size > 1) Icons.Rounded.Folder else Icons.Rounded.Description,
                    null, tint = textColor,
                )
            }
            Spacer(Modifier.width(10.dp))
            Column(Modifier.weight(1f)) {
                Text(message.text, color = textColor, fontWeight = FontWeight.SemiBold, maxLines = 2, overflow = TextOverflow.Ellipsis)
                Text(
                    t?.let { transferLine(model, it) } ?: "No longer available",
                    color = textColor.copy(alpha = 0.7f),
                    style = MaterialTheme.typography.labelMedium,
                    maxLines = 2,
                )
            }
        }
        if (t != null && (t.state == "active" || t.state == "paused" || (t.state == "failed" && t.done > 0))) {
            Spacer(Modifier.height(10.dp))
            val progress by animateFloatAsState(t.fraction, label = "progress")
            LinearProgressIndicator(
                progress = { progress },
                modifier = Modifier.fillMaxWidth().height(6.dp).clip(RoundedCornerShape(50)),
                color = if (message.out) Ink else Sandesh,
                trackColor = textColor.copy(alpha = 0.15f),
                drawStopIndicator = {},
            )
        }
        if (t != null && !t.out && t.state == "incoming") {
            Spacer(Modifier.height(10.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedButton(onClick = { model.decline(t.id) }, modifier = Modifier.weight(1f)) { Text("Decline") }
                Button(
                    onClick = { model.accept(t.id) },
                    colors = ButtonDefaults.buttonColors(containerColor = Sandesh, contentColor = Ink),
                    modifier = Modifier.weight(1f),
                ) { Text("Accept") }
            }
        }
        if (t != null && !t.out && t.state == "done") {
            Spacer(Modifier.height(8.dp))
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                TextButton(onClick = { model.fileFor(t)?.let { Picked.open(context, it) } }) { Text("Open") }
                TextButton(onClick = { model.fileFor(t)?.let { Picked.share(context, it) } }) { Text("Share") }
            }
        }
    }
}

fun transferLine(model: AppModel, t: Transfer): String {
    val size = Format.size(t.total)
    return when (t.state) {
        "incoming" -> "$size · wants to send you this"
        "waiting" -> "$size · waiting for ${t.peerName}"
        "active" -> {
            val speed = model.speeds[t.id] ?: 0.0
            val eta = Format.eta(t.total - t.done, speed)
            "${Format.size(t.done)} of $size" + (if (speed > 0) " · ${Format.speed(speed)}" else "") + (if (eta.isNotEmpty()) " · $eta" else "")
        }
        "paused" -> "Paused · ${Format.size(t.done)} of $size"
        "done" -> if (t.out) "$size · sent" else "$size · saved in Download/Sandesh"
        "declined" -> "$size · declined"
        "cancelled" -> "$size · cancelled"
        "failed" -> t.error.ifEmpty { "Stopped" } + if (!t.out && t.done > 0) " · ${Format.size(t.done)} of $size" else ""
        else -> size
    }
}

@Composable
private fun Composer(model: AppModel, peer: Peer) {
    val ui = model.ui
    val draft = ui.drafts[peer.id] ?: ""
    var attach by remember { mutableStateOf(false) }
    val photos = rememberLauncherForActivityResult(ActivityResultContracts.PickMultipleVisualMedia()) { uris: List<Uri> ->
        if (uris.isNotEmpty()) model.offer(uris, peer.id)
    }
    val files = rememberLauncherForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { uris: List<Uri> ->
        if (uris.isNotEmpty()) model.offer(uris, peer.id)
    }
    val folder = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocumentTree()) { uri: Uri? ->
        if (uri != null) model.offer(listOf(uri), peer.id, folder = true)
    }
    Surface(color = MaterialTheme.colorScheme.surfaceContainer) {
        Column(Modifier.navigationBarsPadding().imePadding()) {
            AnimatedVisibility(model.preparing) {
                LinearProgressIndicator(Modifier.fillMaxWidth(), color = Sandesh)
            }
            Row(
                Modifier.padding(horizontal = 8.dp, vertical = 8.dp),
                verticalAlignment = Alignment.Bottom,
            ) {
                Box {
                    val turn by animateFloatAsState(if (attach) 45f else 0f, bouncy(), label = "turn")
                    IconButton(onClick = { attach = true }) {
                        Icon(Icons.Rounded.Add, "Send files", modifier = Modifier.graphicsLayer { rotationZ = turn })
                    }
                    DropdownMenu(expanded = attach, onDismissRequest = { attach = false }, shape = MaterialTheme.shapes.medium) {
                        DropdownMenuItem(text = { Text("Photos and videos") }, leadingIcon = { Icon(Icons.Rounded.PhotoLibrary, null) }, onClick = {
                            attach = false
                            photos.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageAndVideo))
                        })
                        DropdownMenuItem(text = { Text("Files") }, leadingIcon = { Icon(Icons.Rounded.Description, null) }, onClick = {
                            attach = false
                            files.launch(arrayOf("*/*"))
                        })
                        DropdownMenuItem(text = { Text("A folder") }, leadingIcon = { Icon(Icons.Rounded.Folder, null) }, onClick = {
                            attach = false
                            folder.launch(null)
                        })
                    }
                }
                TextField(
                    value = draft,
                    onValueChange = { ui.drafts[peer.id] = it },
                    placeholder = { Text("Message") },
                    maxLines = 6,
                    shape = RoundedCornerShape(24.dp),
                    colors = TextFieldDefaults.colors(
                        focusedIndicatorColor = Color.Transparent,
                        unfocusedIndicatorColor = Color.Transparent,
                        focusedContainerColor = MaterialTheme.colorScheme.surfaceContainerHighest,
                        unfocusedContainerColor = MaterialTheme.colorScheme.surfaceContainerHighest,
                        cursorColor = MaterialTheme.colorScheme.onSurface,
                    ),
                    modifier = Modifier.weight(1f),
                )
                AnimatedVisibility(
                    visible = draft.isNotBlank(),
                    enter = scaleIn(bouncy()) + fadeIn(),
                    exit = scaleOut() + fadeOut(),
                ) {
                    val press = remember { MutableInteractionSource() }
                    Box(
                        Modifier
                            .padding(start = 8.dp, bottom = 4.dp)
                            .size(48.dp)
                            .pressScale(press)
                            .clip(CircleShape)
                            .background(Sandesh)
                            .clickable(interactionSource = press, indication = null) {
                                model.send(draft, peer.id)
                                ui.drafts[peer.id] = ""
                            },
                        contentAlignment = Alignment.Center,
                    ) {
                        Icon(Icons.AutoMirrored.Rounded.Send, "Send", tint = Ink)
                    }
                }
            }
        }
    }
}

@Composable
private fun BlockedBar(model: AppModel, peer: Peer) {
    Surface(color = MaterialTheme.colorScheme.surfaceContainer) {
        Row(
            Modifier.navigationBarsPadding().padding(16.dp).fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Text(
                "You blocked ${peer.name}. They can't message, call or send you files.",
                style = MaterialTheme.typography.bodyMedium,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                modifier = Modifier.weight(1f),
            )
            TextButton(onClick = { model.setBlocked(peer.id, false) }) { Text("Unblock") }
        }
    }
}

@Composable
private fun BlockDialog(model: AppModel, peer: Peer) {
    AlertDialog(
        onDismissRequest = { model.ui.blocking = null },
        title = { Text("Block ${peer.name}?") },
        text = { Text("They won't be able to message you, call you, or send you files. They aren't told.") },
        confirmButton = {
            TextButton(onClick = {
                model.ui.blocking = null
                model.setBlocked(peer.id, true)
            }) { Text("Block", color = MaterialTheme.colorScheme.error) }
        },
        dismissButton = { TextButton(onClick = { model.ui.blocking = null }) { Text("Cancel") } },
    )
}

@Composable
private fun DeleteChatDialog(model: AppModel, peer: Peer) {
    var both by remember { mutableStateOf(false) }
    AlertDialog(
        onDismissRequest = { model.ui.deletingChat = null },
        title = { Text("Delete this chat?") },
        text = {
            Column {
                Text("Every message in it is removed from this phone.")
                if (!peer.isGroup) {
                    Spacer(Modifier.height(12.dp))
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        modifier = Modifier.clip(MaterialTheme.shapes.small).clickable { both = !both },
                    ) {
                        Checkbox(checked = both, onCheckedChange = { both = it })
                        Text("Also delete it on ${peer.name}'s side")
                    }
                }
            }
        },
        confirmButton = {
            TextButton(onClick = {
                model.ui.deletingChat = null
                model.deleteChat(peer.id, both)
            }) { Text("Delete", color = MaterialTheme.colorScheme.error) }
        },
        dismissButton = { TextButton(onClick = { model.ui.deletingChat = null }) { Text("Cancel") } },
    )
}

@Composable
private fun SafetyCodeDialog(model: AppModel, peer: Peer) {
    val code = model.safetyCode(peer.id).split(" ")
    AlertDialog(
        onDismissRequest = { model.ui.showingCode = null },
        icon = { Icon(Icons.Rounded.Lock, null) },
        title = { Text("End-to-end encrypted") },
        text = {
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                Text(
                    "Messages, calls and files between you and ${peer.name} are encrypted with keys only your two devices have. " +
                        "To be sure nobody is in between, check that ${peer.name} sees these same numbers.",
                    style = MaterialTheme.typography.bodyMedium,
                )
                Spacer(Modifier.height(16.dp))
                for (row in code.chunked(4)) {
                    Row(horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                        for (group in row) Text(group, style = MaterialTheme.typography.titleMedium.merge(Mono))
                    }
                    Spacer(Modifier.height(6.dp))
                }
            }
        },
        confirmButton = { TextButton(onClick = { model.ui.showingCode = null }) { Text("Done") } },
    )
}
