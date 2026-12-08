@file:OptIn(ExperimentalMaterial3Api::class)

package io.github.priyanshu643.sandesh.ui

import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.animateContentSize
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.ArrowBack
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.ContentPaste
import androidx.compose.material.icons.rounded.Dns
import androidx.compose.material.icons.rounded.Hub
import androidx.compose.material.icons.rounded.Lan
import androidx.compose.material.icons.rounded.Wifi
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalClipboard
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import io.github.priyanshu643.sandesh.AppModel
import kotlinx.coroutines.launch

// How Sandesh reaches people. Every way can be on at once: the local
// network, Tailscale, a relay server, and addresses typed in by hand.
@Composable
fun ConnectionsScreen(model: AppModel) {
    val s = model.settings
    BackHandler { model.ui.connectionsOpen = false }
    Surface(Modifier.fillMaxSize(), color = MaterialTheme.colorScheme.background) {
        Column(Modifier.fillMaxSize()) {
            TopAppBar(
                title = { Text("Connections") },
                navigationIcon = {
                    IconButton(onClick = { model.ui.connectionsOpen = false }) { Icon(Icons.AutoMirrored.Rounded.ArrowBack, "Back") }
                },
                colors = TopAppBarDefaults.topAppBarColors(containerColor = MaterialTheme.colorScheme.background),
            )
            Column(
                Modifier
                    .fillMaxSize()
                    .verticalScroll(rememberScrollState())
                    .navigationBarsPadding()
                    .imePadding()
                    .padding(horizontal = 16.dp),
                verticalArrangement = Arrangement.spacedBy(12.dp),
            ) {
                Way(
                    Icons.Rounded.Wifi, "Local network",
                    "People on the same Wi-Fi or hotspot show up on their own.",
                    s.lan, onToggle = model::setLan,
                )
                Way(
                    Icons.Rounded.Hub, "Tailscale",
                    "Everyone on your tailnet who runs Sandesh, wherever they are. Turn on Tailscale on this phone. " +
                        "A Linux computer with Sandesh finds this phone by itself; to reach another phone, add its 100.x address below.",
                    s.tailscale, onToggle = model::setTailscale,
                    status = if (s.tailscale && s.tailnet.isNotEmpty()) "Looking again on ${s.tailnet.size} Tailscale " +
                        (if (s.tailnet.size == 1) "address" else "addresses") + " Sandesh was found on" else "",
                )
                RelayCard(model)
                AddressesCard(model)
                Text(
                    "Messages, calls and files are end-to-end encrypted whichever way they go. A relay only passes them along.",
                    style = MaterialTheme.typography.bodySmall,
                    color = MaterialTheme.colorScheme.onSurfaceVariant,
                    modifier = Modifier.padding(horizontal = 4.dp, vertical = 8.dp),
                )
                Spacer(Modifier.height(24.dp))
            }
        }
    }
}

@Composable
private fun Way(
    icon: ImageVector,
    title: String,
    body: String,
    on: Boolean,
    onToggle: ((Boolean) -> Unit)?,
    status: String = "",
    enabled: Boolean = true,
    content: @Composable () -> Unit = {},
) {
    Surface(shape = MaterialTheme.shapes.large, color = MaterialTheme.colorScheme.surfaceContainer) {
        Column(Modifier.padding(16.dp).animateContentSize(bouncy())) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Icon(icon, null, tint = MaterialTheme.colorScheme.onSurfaceVariant)
                Spacer(Modifier.width(12.dp))
                Text(title, style = MaterialTheme.typography.titleMedium, modifier = Modifier.weight(1f))
                if (onToggle != null) {
                    Switch(
                        checked = on,
                        onCheckedChange = onToggle,
                        enabled = enabled,
                        colors = SwitchDefaults.colors(checkedTrackColor = Sandesh, checkedThumbColor = Ink),
                    )
                }
            }
            Spacer(Modifier.height(6.dp))
            Text(body, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            AnimatedVisibility(status.isNotEmpty(), enter = fadeIn() + expandVertically(), exit = fadeOut() + shrinkVertically()) {
                Text(
                    status,
                    style = MaterialTheme.typography.labelMedium,
                    color = MaterialTheme.colorScheme.secondary,
                    modifier = Modifier.padding(top = 8.dp),
                )
            }
            content()
        }
    }
}

@Composable
private fun RelayCard(model: AppModel) {
    val s = model.settings
    var link by remember(s.relayLink) { mutableStateOf(s.relayLink) }
    var problem by remember { mutableStateOf<String?>(null) }
    val clipboard = LocalClipboard.current
    val scope = rememberCoroutineScope()
    Way(
        Icons.Rounded.Dns, "Relay server",
        "For people on other networks. Run sandesh-relay on a server everyone can reach (it comes with the Linux app) and paste the link it prints.",
        s.relayOn, onToggle = model::setRelayOn, enabled = s.relayLink.isNotEmpty(),
        status = if (s.relayOn) model.relayStatus else "",
    ) {
        Spacer(Modifier.height(10.dp))
        OutlinedTextField(
            value = link,
            onValueChange = { link = it },
            placeholder = { Text("sandesh://relay?host=…") },
            singleLine = true,
            shape = RoundedCornerShape(14.dp),
            trailingIcon = {
                IconButton(onClick = {
                    scope.launch {
                        clipboard.getClipEntry()?.clipData?.getItemAt(0)?.text?.toString()?.let { link = it.trim() }
                    }
                }) { Icon(Icons.Rounded.ContentPaste, "Paste") }
            },
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri, imeAction = ImeAction.Done),
            keyboardActions = KeyboardActions(onDone = { problem = model.setRelayLink(link) }),
            modifier = Modifier.fillMaxWidth(),
        )
        problem?.let { Text(it, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(top = 6.dp)) }
        if (link.trim() != s.relayLink) {
            Spacer(Modifier.height(8.dp))
            Button(
                onClick = { problem = model.setRelayLink(link) },
                colors = ButtonDefaults.buttonColors(containerColor = Sandesh, contentColor = Ink),
            ) { Text(if (link.isBlank()) "Remove" else "Use this relay") }
        }
    }
}

@Composable
private fun AddressesCard(model: AppModel) {
    val s = model.settings
    var text by remember { mutableStateOf("") }
    var problem by remember { mutableStateOf<String?>(null) }
    fun add() {
        problem = model.addAddress(text)
        if (problem == null) text = ""
    }
    Way(
        Icons.Rounded.Lan, "Addresses",
        "Computers and phones to look for directly: another subnet, a VPN, or a Tailscale device by name or 100.x address.",
        on = false, onToggle = null,
    ) {
        Spacer(Modifier.height(10.dp))
        Row(verticalAlignment = Alignment.CenterVertically) {
            OutlinedTextField(
                value = text,
                onValueChange = { text = it },
                placeholder = { Text("100.101.102.103 or laptop") },
                singleLine = true,
                shape = RoundedCornerShape(14.dp),
                keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Uri, imeAction = ImeAction.Done),
                keyboardActions = KeyboardActions(onDone = { add() }),
                modifier = Modifier.weight(1f),
            )
            Spacer(Modifier.width(8.dp))
            Button(
                onClick = { add() },
                enabled = text.isNotBlank(),
                colors = ButtonDefaults.buttonColors(containerColor = Sandesh, contentColor = Ink),
            ) { Text("Add") }
        }
        problem?.let { Text(it, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(top = 6.dp)) }
        for (address in s.addresses) {
            Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth().padding(top = 6.dp)) {
                Text(address, style = MaterialTheme.typography.bodyLarge, modifier = Modifier.weight(1f))
                IconButton(onClick = { model.removeAddress(address) }) { Icon(Icons.Rounded.Close, "Remove $address") }
            }
        }
    }
}
