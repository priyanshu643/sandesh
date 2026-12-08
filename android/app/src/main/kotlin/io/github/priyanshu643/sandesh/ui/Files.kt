@file:OptIn(ExperimentalMaterial3Api::class)

package io.github.priyanshu643.sandesh.ui

import android.content.Intent
import android.net.Uri
import android.os.PowerManager
import android.provider.Settings
import androidx.compose.animation.animateContentSize
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.ArrowDownward
import androidx.compose.material.icons.rounded.ArrowUpward
import androidx.compose.material.icons.rounded.BatteryChargingFull
import androidx.compose.material.icons.rounded.Edit
import androidx.compose.material.icons.rounded.Hub
import androidx.compose.material.icons.automirrored.rounded.KeyboardArrowRight
import androidx.compose.material.icons.rounded.FolderOpen
import androidx.compose.material.icons.rounded.NewReleases
import androidx.compose.material.icons.rounded.Notifications
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LargeTopAppBar
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.input.nestedscroll.nestedScroll
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.lifecycle.compose.LifecycleResumeEffect
import io.github.priyanshu643.sandesh.AppModel
import io.github.priyanshu643.sandesh.BuildConfig
import io.github.priyanshu643.sandesh.MainActivity
import io.github.priyanshu643.sandesh.Peer
import io.github.priyanshu643.sandesh.Picked
import io.github.priyanshu643.sandesh.Transfer
import io.github.priyanshu643.sandesh.quietly

@Composable
fun FilesScreen(model: AppModel) {
    val scroll = TopAppBarDefaults.exitUntilCollapsedScrollBehavior()
    val context = LocalContext.current
    val list = model.transfers.sortedWith(compareBy<Transfer> { if (it.state == "incoming") 0 else if (it.isFinal) 2 else 1 }.thenByDescending { it.ts })
    Scaffold(
        modifier = Modifier.nestedScroll(scroll.nestedScrollConnection),
        contentWindowInsets = WindowInsets(0, 0, 0, 0),
        topBar = {
            LargeTopAppBar(
                title = { Text("Files") },
                actions = {
                    IconButton(onClick = { Picked.openDownloads(context) }) { Icon(Icons.Rounded.FolderOpen, "Received files") }
                    if (model.transfers.any { it.isFinal || (it.out && it.state == "failed") }) {
                        TextButton(onClick = { model.clearFinished() }) { Text("Clear") }
                    }
                },
                scrollBehavior = scroll,
                colors = TopAppBarDefaults.topAppBarColors(
                    containerColor = MaterialTheme.colorScheme.background,
                    scrolledContainerColor = MaterialTheme.colorScheme.surfaceContainer,
                ),
            )
        },
    ) { padding ->
        LazyColumn(
            contentPadding = PaddingValues(top = padding.calculateTopPadding(), bottom = 24.dp, start = 16.dp, end = 16.dp),
            verticalArrangement = Arrangement.spacedBy(10.dp),
            modifier = Modifier.fillMaxSize(),
        ) {
            if (list.isEmpty()) {
                item {
                    Text(
                        "Files you send and receive show up here. Send one from a chat with the + button, or share it to Sandesh from any app.",
                        textAlign = TextAlign.Center,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        modifier = Modifier.fillMaxWidth().padding(32.dp),
                    )
                }
            }
            items(list, key = { it.id }) { t -> TransferCard(model, t, Modifier.animateItem()) }
        }
    }
}

@Composable
private fun TransferCard(model: AppModel, t: Transfer, modifier: Modifier) {
    val context = LocalContext.current
    Surface(
        modifier = modifier.fillMaxWidth(),
        shape = MaterialTheme.shapes.large,
        color = MaterialTheme.colorScheme.surfaceContainer,
        onClick = { if (t.state == "done" && !t.out) model.fileFor(t)?.let { Picked.open(context, it) } },
    ) {
        Column(Modifier.padding(14.dp).animateContentSize(bouncy())) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Box(
                    Modifier.size(40.dp).clip(RoundedCornerShape(12.dp))
                        .background(if (t.out) MaterialTheme.colorScheme.surfaceContainerHighest else MaterialTheme.colorScheme.primaryContainer),
                    contentAlignment = Alignment.Center,
                ) {
                    Icon(
                        if (t.out) Icons.Rounded.ArrowUpward else Icons.Rounded.ArrowDownward, null,
                        tint = if (t.out) MaterialTheme.colorScheme.onSurface else MaterialTheme.colorScheme.onPrimaryContainer,
                    )
                }
                Spacer(Modifier.width(12.dp))
                Column(Modifier.weight(1f)) {
                    Text(t.name, style = MaterialTheme.typography.titleSmall, maxLines = 1, overflow = TextOverflow.Ellipsis)
                    Text(
                        (if (t.out) "To ${t.who}" else "From ${t.who}") + " · " + transferLine(model, t),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                        maxLines = 2,
                    )
                }
            }
            if (t.state == "active" || t.state == "paused" || (t.state == "failed" && t.done > 0)) {
                Spacer(Modifier.height(10.dp))
                val progress by animateFloatAsState(t.fraction, label = "progress")
                LinearProgressIndicator(
                    progress = { progress },
                    modifier = Modifier.fillMaxWidth().height(6.dp).clip(RoundedCornerShape(50)),
                    color = Sandesh,
                    drawStopIndicator = {},
                )
            }
            val actions = buildList<Pair<String, () -> Unit>> {
                when {
                    t.state == "incoming" -> {
                        add("Decline" to { model.decline(t.id) })
                        add("Accept" to { model.accept(t.id) })
                    }
                    !t.out && t.state == "active" -> {
                        add("Cancel" to { model.cancel(t.id) })
                        add("Pause" to { model.pause(t.id) })
                    }
                    !t.out && (t.state == "paused" || t.state == "failed") -> {
                        add("Cancel" to { model.cancel(t.id) })
                        add("Resume" to { model.resume(t.id) })
                    }
                    t.out && !t.isFinal && t.state != "failed" -> add("Cancel" to { model.cancel(t.id) })
                    !t.out && t.state == "done" -> {
                        add("Share" to { model.fileFor(t)?.let { Picked.share(context, it) } })
                        add("Open" to { model.fileFor(t)?.let { Picked.open(context, it) } })
                    }
                }
            }
            if (actions.isNotEmpty()) {
                Spacer(Modifier.height(10.dp))
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.End), modifier = Modifier.fillMaxWidth()) {
                    actions.forEachIndexed { i, (label, action) ->
                        if (i == actions.size - 1) {
                            Button(onClick = action, colors = ButtonDefaults.buttonColors(containerColor = Sandesh, contentColor = Ink)) { Text(label) }
                        } else {
                            OutlinedButton(onClick = action) { Text(label) }
                        }
                    }
                }
            }
        }
    }
}

// MARK: - Account

@Composable
fun AccountScreen(model: AppModel, activity: MainActivity) {
    val context = LocalContext.current
    var editing by remember { mutableStateOf(false) }
    var name by remember { mutableStateOf(model.myName) }
    // Re-read what Android allows whenever you come back from its settings.
    var refresh by remember { mutableIntStateOf(0) }
    LifecycleResumeEffect(Unit) {
        refresh++
        onPauseOrDispose { }
    }
    val unrestricted = remember(refresh) {
        context.getSystemService(PowerManager::class.java).isIgnoringBatteryOptimizations(context.packageName)
    }
    val notificationsOn = remember(refresh) {
        androidx.core.app.NotificationManagerCompat.from(context).areNotificationsEnabled()
    }
    val me = Peer(id = model.myId.ifEmpty { "me" }, name = model.myName)

    Column(
        Modifier.fillMaxSize().verticalScroll(rememberScrollState()).padding(horizontal = 16.dp),
    ) {
        Spacer(Modifier.height(56.dp))
        Column(Modifier.fillMaxWidth(), horizontalAlignment = Alignment.CenterHorizontally) {
            Avatar(me, size = 96.dp)
            Spacer(Modifier.height(12.dp))
            if (editing) {
                OutlinedTextField(
                    value = name,
                    onValueChange = { name = it.take(40) },
                    singleLine = true,
                    shape = RoundedCornerShape(50),
                    keyboardOptions = KeyboardOptions(imeAction = ImeAction.Done),
                    keyboardActions = KeyboardActions(onDone = { if (model.setName(name)) editing = false }),
                    trailingIcon = { TextButton(onClick = { if (model.setName(name)) editing = false }) { Text("Save") } },
                )
            } else {
                Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.clip(RoundedCornerShape(50)).clickable {
                    name = model.myName
                    editing = true
                }.padding(horizontal = 12.dp, vertical = 4.dp)) {
                    Text(model.myName, style = MaterialTheme.typography.headlineMedium)
                    Spacer(Modifier.width(8.dp))
                    Icon(Icons.Rounded.Edit, "Change name", tint = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.size(20.dp))
                }
            }
            Text(
                "People see this name",
                style = MaterialTheme.typography.bodySmall,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
            )
        }
        Spacer(Modifier.height(24.dp))

        model.update?.let { (version, url) ->
            Card(Icons.Rounded.NewReleases, "Sandesh $version is out", "Download the new app and open it to install the update.") {
                Button(
                    onClick = { context.startActivity(Intent(Intent.ACTION_VIEW, Uri.parse(url)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)) },
                    colors = ButtonDefaults.buttonColors(containerColor = Sandesh, contentColor = Ink),
                ) { Text("Download") }
            }
            Spacer(Modifier.height(12.dp))
        }

        Surface(
            shape = MaterialTheme.shapes.large,
            color = MaterialTheme.colorScheme.surfaceContainer,
            onClick = { model.ui.connectionsOpen = true },
        ) {
            Row(Modifier.padding(16.dp), verticalAlignment = Alignment.CenterVertically) {
                Icon(Icons.Rounded.Hub, null, tint = MaterialTheme.colorScheme.onSurfaceVariant)
                Spacer(Modifier.width(12.dp))
                Column(Modifier.weight(1f)) {
                    Text("Connections", style = MaterialTheme.typography.titleSmall)
                    val s = model.settings
                    val ways = buildList {
                        if (s.lan) add("Local network")
                        if (s.tailscale) add("Tailscale")
                        if (s.relayOn) add("Relay")
                        if (s.addresses.isNotEmpty()) add("${s.addresses.size} " + if (s.addresses.size == 1) "address" else "addresses")
                    }
                    Text(
                        if (ways.isEmpty()) "Nothing is on, so nobody can reach you" else ways.joinToString(" · "),
                        style = MaterialTheme.typography.bodySmall,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                }
                Icon(Icons.AutoMirrored.Rounded.KeyboardArrowRight, null, tint = MaterialTheme.colorScheme.onSurfaceVariant)
            }
        }
        Spacer(Modifier.height(12.dp))
        Surface(shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.surfaceContainer) {
            Column(Modifier.padding(16.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Column(Modifier.weight(1f)) {
                        Text("Keep running in the background", style = MaterialTheme.typography.titleSmall)
                        Text(
                            "So messages, calls and files arrive when Sandesh is closed or the phone is locked. Uses some battery.",
                            style = MaterialTheme.typography.bodySmall,
                            color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                    }
                    Spacer(Modifier.width(12.dp))
                    Switch(
                        checked = model.keepAwake,
                        onCheckedChange = { model.keepRunning(it) },
                        colors = SwitchDefaults.colors(checkedTrackColor = Sandesh, checkedThumbColor = Ink),
                    )
                }
            }
        }
        Spacer(Modifier.height(12.dp))
        if (model.keepAwake && !unrestricted) {
            Card(
                Icons.Rounded.BatteryChargingFull, "Let Sandesh run when the phone sleeps",
                "Android may pause Sandesh to save battery, and then messages wait until you open it. Allow it to run unrestricted.",
            ) {
                Button(
                    onClick = {
                        quietly {
                            context.startActivity(
                                Intent(Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, Uri.parse("package:" + context.packageName))
                                    .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
                            )
                        }
                    },
                    colors = ButtonDefaults.buttonColors(containerColor = Sandesh, contentColor = Ink),
                ) { Text("Allow") }
            }
            Spacer(Modifier.height(12.dp))
        }
        if (!notificationsOn) {
            Card(Icons.Rounded.Notifications, "Notifications are off", "Turn them on to hear about messages, calls and files.") {
                Button(
                    onClick = {
                        activity.withPermissions(activity.firstRunPermissions()) { ok ->
                            if (!ok) {
                                context.startActivity(
                                    Intent(Settings.ACTION_APP_NOTIFICATION_SETTINGS).putExtra(Settings.EXTRA_APP_PACKAGE, context.packageName)
                                        .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK),
                                )
                            }
                            refresh++
                        }
                    },
                    colors = ButtonDefaults.buttonColors(containerColor = Sandesh, contentColor = Ink),
                ) { Text("Turn on") }
            }
            Spacer(Modifier.height(12.dp))
        }

        Surface(shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.surfaceContainer) {
            Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Info("Received files", "Download/Sandesh")
                Info("Your key", model.myId.take(16).chunked(4).joinToString(" "), mono = true)
                Info("Version", BuildConfig.VERSION_NAME)
            }
        }
        Spacer(Modifier.height(16.dp))
        Text(
            "Sandesh talks to people directly, or through your own relay if you set one up, always encrypted end to end. It also asks GitHub twice a day whether there's a newer version.",
            style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.Center,
            modifier = Modifier.fillMaxWidth().padding(horizontal = 12.dp),
        )
        Spacer(Modifier.height(32.dp))
    }
}

@Composable
private fun Card(icon: androidx.compose.ui.graphics.vector.ImageVector, title: String, body: String, action: @Composable () -> Unit) {
    Surface(shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.primaryContainer) {
        Column(Modifier.padding(16.dp)) {
            Row(verticalAlignment = Alignment.Top) {
                Icon(icon, null, tint = MaterialTheme.colorScheme.onPrimaryContainer)
                Spacer(Modifier.width(12.dp))
                Column(Modifier.weight(1f)) {
                    Text(title, style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.onPrimaryContainer)
                    Spacer(Modifier.height(2.dp))
                    Text(body, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onPrimaryContainer.copy(alpha = 0.8f))
                }
            }
            Spacer(Modifier.height(10.dp))
            Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.CenterEnd) { action() }
        }
    }
}

@Composable
private fun Info(label: String, value: String, mono: Boolean = false) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Text(label, style = MaterialTheme.typography.bodyMedium, modifier = Modifier.weight(1f))
        Text(
            value,
            style = if (mono) MaterialTheme.typography.bodyMedium.merge(Mono) else MaterialTheme.typography.bodyMedium,
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            fontWeight = FontWeight.Medium,
        )
    }
}
