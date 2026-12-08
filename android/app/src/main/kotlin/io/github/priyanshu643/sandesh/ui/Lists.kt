@file:OptIn(ExperimentalMaterial3Api::class)

package io.github.priyanshu643.sandesh.ui

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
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
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Add
import androidx.compose.material.icons.rounded.Check
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.Wifi
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ExtendedFloatingActionButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LargeTopAppBar
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.input.nestedscroll.nestedScroll
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import io.github.priyanshu643.sandesh.AppModel
import io.github.priyanshu643.sandesh.LiveManager
import io.github.priyanshu643.sandesh.Peer

// Chats (people) or Groups: newest first, people nearby on top.
@Composable
fun PeopleScreen(model: AppModel, groups: Boolean) {
    val scroll = TopAppBarDefaults.exitUntilCollapsedScrollBehavior()
    val list = if (groups) model.groups else model.people
    val ui = model.ui
    Scaffold(
        modifier = Modifier.nestedScroll(scroll.nestedScrollConnection),
        contentWindowInsets = androidx.compose.foundation.layout.WindowInsets(0, 0, 0, 0),
        topBar = {
            LargeTopAppBar(
                title = { Text(if (groups) "Groups" else "Chats") },
                scrollBehavior = scroll,
                colors = TopAppBarDefaults.topAppBarColors(
                    containerColor = MaterialTheme.colorScheme.background,
                    scrolledContainerColor = MaterialTheme.colorScheme.surfaceContainer,
                ),
            )
        },
        floatingActionButton = {
            if (groups && model.people.isNotEmpty()) {
                ExtendedFloatingActionButton(
                    onClick = { ui.newGroupOpen = true },
                    icon = { Icon(Icons.Rounded.Add, null) },
                    text = { Text("New group") },
                    containerColor = Sandesh,
                    contentColor = Ink,
                )
            }
        },
    ) { padding ->
        LazyColumn(
            contentPadding = PaddingValues(top = padding.calculateTopPadding(), bottom = 96.dp),
            modifier = Modifier.fillMaxSize(),
        ) {
            if (ui.sharing.isNotEmpty()) {
                item(key = "sharing") {
                    ShareBanner(model, Modifier.animateItem())
                }
            }
            if (!groups) {
                items(model.live.available, key = { "live-" + it.id }) { offer ->
                    LiveRow(model, offer, Modifier.animateItem())
                }
            }
            if (list.isEmpty()) {
                item(key = "empty") {
                    if (groups) EmptyGroups(model) else EmptyChats()
                }
            }
            items(list, key = { it.id }) { peer ->
                PeerRow(model, peer, Modifier.animateItem())
            }
        }
    }
    if (ui.newGroupOpen) PickPeople(model, title = "New group", askName = true, exclude = emptySet(), onDone = { name, picked ->
        model.createGroup(name, picked)?.let { ui.openChat = it }
    }) { ui.newGroupOpen = false }
}

@Composable
private fun PeerRow(model: AppModel, peer: Peer, modifier: Modifier = Modifier) {
    val online = model.isOnline(peer.id)
    Row(
        modifier
            .fillMaxWidth()
            .clickable { model.ui.openChat = peer.id }
            .padding(horizontal = 16.dp, vertical = 10.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Avatar(peer, online = online, size = 54.dp)
        Spacer(Modifier.width(14.dp))
        Column(Modifier.weight(1f)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    peer.name,
                    style = MaterialTheme.typography.titleMedium,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f),
                )
                if (peer.lastTime > 0) {
                    Text(
                        timeText(peer.lastTime),
                        style = MaterialTheme.typography.labelMedium,
                        color = if (peer.unread > 0) MaterialTheme.colorScheme.secondary else MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
            }
            Spacer(Modifier.height(3.dp))
            Row(verticalAlignment = Alignment.CenterVertically) {
                val subtitle = when {
                    peer.blocked -> "Blocked"
                    peer.lastText.isNotEmpty() -> peer.lastText
                    peer.isGroup -> model.memberNames(peer.id)
                    online -> "Nearby · say hello"
                    else -> "Not around right now"
                }
                Text(
                    subtitle,
                    style = MaterialTheme.typography.bodyMedium,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f),
                )
                CountBadge(peer.unread, Modifier.padding(start = 8.dp))
            }
        }
    }
}

// "Lavi is live" with a Watch button.
@Composable
private fun LiveRow(model: AppModel, offer: LiveManager.Offer, modifier: Modifier = Modifier) {
    Surface(
        modifier = modifier.padding(horizontal = 16.dp, vertical = 6.dp).fillMaxWidth(),
        shape = MaterialTheme.shapes.large,
        color = MaterialTheme.colorScheme.surfaceContainerHigh,
    ) {
        Row(Modifier.padding(14.dp), verticalAlignment = Alignment.CenterVertically) {
            LivePill()
            Spacer(Modifier.width(12.dp))
            Column(Modifier.weight(1f)) {
                Text("${model.nameOf(offer.host)} is live", style = MaterialTheme.typography.titleSmall, fontWeight = FontWeight.Bold)
                Text(
                    offer.title.ifEmpty { if (offer.kind == "screen") "Their screen" else "A stream" },
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                )
            }
            val press = remember { MutableInteractionSource() }
            Button(
                onClick = { model.live.watch(offer.id) },
                interactionSource = press,
                colors = ButtonDefaults.buttonColors(containerColor = Sandesh, contentColor = Ink),
                modifier = Modifier.pressScale(press),
            ) { Text("Watch") }
        }
    }
}

@Composable
private fun ShareBanner(model: AppModel, modifier: Modifier = Modifier) {
    val count = model.ui.sharing.size
    Surface(
        modifier = modifier.padding(horizontal = 16.dp, vertical = 6.dp).fillMaxWidth(),
        shape = MaterialTheme.shapes.large,
        color = MaterialTheme.colorScheme.primaryContainer,
    ) {
        Row(Modifier.padding(start = 16.dp, top = 8.dp, bottom = 8.dp, end = 4.dp), verticalAlignment = Alignment.CenterVertically) {
            Text(
                if (count == 1) "Pick who gets this file" else "Pick who gets these $count files",
                style = MaterialTheme.typography.titleSmall,
                color = MaterialTheme.colorScheme.onPrimaryContainer,
                modifier = Modifier.weight(1f),
            )
            IconButton(onClick = { model.ui.sharing.clear() }) { Icon(Icons.Rounded.Close, "Don't send") }
        }
    }
}

@Composable
private fun EmptyChats() {
    Column(
        Modifier.fillMaxWidth().padding(top = 40.dp, start = 32.dp, end = 32.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Ripples(Modifier.size(220.dp)) {
            Box(Modifier.size(76.dp).clip(CircleShape).background(Sandesh), contentAlignment = Alignment.Center) {
                Icon(Icons.Rounded.Wifi, null, tint = Ink, modifier = Modifier.size(36.dp))
            }
        }
        Spacer(Modifier.height(12.dp))
        Text("Looking for people nearby…", style = MaterialTheme.typography.titleMedium)
        Spacer(Modifier.height(6.dp))
        Text(
            "Open Sandesh on a laptop or phone on the same Wi-Fi, or on your phone's hotspot. They'll show up here.",
            textAlign = TextAlign.Center,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}

@Composable
private fun EmptyGroups(model: AppModel) {
    Column(
        Modifier.fillMaxWidth().padding(top = 60.dp, start = 32.dp, end = 32.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        Text("No groups yet", style = MaterialTheme.typography.titleMedium)
        Spacer(Modifier.height(6.dp))
        Text(
            if (model.people.isEmpty()) "Once people show up in Chats, you can start a group with them."
            else "Start one with New group. Everyone in it gets every message, even if they join the Wi-Fi later.",
            textAlign = TextAlign.Center,
            style = MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
        )
    }
}

// Picking people: for a new group (with its name), or to add to one.
@Composable
fun PickPeople(
    model: AppModel,
    title: String,
    askName: Boolean,
    exclude: Set<String>,
    onDone: (String, Set<String>) -> Unit,
    onClose: () -> Unit,
) {
    val sheet = rememberModalBottomSheetState(skipPartiallyExpanded = true)
    var name by remember { mutableStateOf("") }
    var picked by remember { mutableStateOf(emptySet<String>()) }
    val people = model.people.filter { it.id !in exclude && !it.blocked }
    ModalBottomSheet(onDismissRequest = onClose, sheetState = sheet) {
        Column(Modifier.navigationBarsPadding().imePadding().padding(horizontal = 20.dp)) {
            Text(title, style = MaterialTheme.typography.headlineSmall)
            Spacer(Modifier.height(16.dp))
            if (askName) {
                OutlinedTextField(
                    value = name,
                    onValueChange = { name = it.take(40) },
                    placeholder = { Text("Group name") },
                    singleLine = true,
                    shape = MaterialTheme.shapes.medium,
                    modifier = Modifier.fillMaxWidth(),
                )
                Spacer(Modifier.height(12.dp))
            }
            if (people.isEmpty()) {
                Text("Everyone you know is already here.", color = MaterialTheme.colorScheme.onSurfaceVariant)
            }
            LazyColumn(Modifier.weight(1f, fill = false), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                items(people, key = { it.id }) { peer ->
                    val on = peer.id in picked
                    Row(
                        Modifier
                            .fillMaxWidth()
                            .clip(MaterialTheme.shapes.medium)
                            .clickable { picked = if (on) picked - peer.id else picked + peer.id }
                            .padding(vertical = 8.dp, horizontal = 4.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Avatar(peer, online = peer.id in model.online, size = 42.dp)
                        Spacer(Modifier.width(12.dp))
                        Text(peer.name, style = MaterialTheme.typography.titleSmall, modifier = Modifier.weight(1f))
                        AnimatedVisibility(on, enter = fadeIn() + expandVertically(), exit = fadeOut() + shrinkVertically()) {
                            Box(Modifier.size(26.dp).clip(CircleShape).background(Sandesh), contentAlignment = Alignment.Center) {
                                Icon(Icons.Rounded.Check, null, tint = Ink, modifier = Modifier.size(18.dp))
                            }
                        }
                    }
                }
            }
            Spacer(Modifier.height(16.dp))
            Button(
                onClick = {
                    onDone(name, picked)
                    onClose()
                },
                enabled = picked.isNotEmpty() && (!askName || name.isNotBlank()),
                colors = ButtonDefaults.buttonColors(containerColor = Sandesh, contentColor = Ink),
                modifier = Modifier.fillMaxWidth().height(52.dp),
                shape = RoundedCornerShape(50),
            ) { Text(if (askName) "Create" else "Add", fontWeight = FontWeight.Bold) }
            Spacer(Modifier.height(16.dp))
        }
    }
}
