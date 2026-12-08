package io.github.priyanshu643.sandesh.ui

import androidx.activity.compose.PredictiveBackHandler
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.scaleOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.animation.slideOutVertically
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.AccountCircle
import androidx.compose.material.icons.outlined.ChatBubbleOutline
import androidx.compose.material.icons.outlined.Groups
import androidx.compose.material.icons.outlined.SwapVert
import androidx.compose.material.icons.rounded.AccountCircle
import androidx.compose.material.icons.rounded.ChatBubble
import androidx.compose.material.icons.rounded.Groups
import androidx.compose.material.icons.rounded.SwapVert
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Badge
import androidx.compose.material3.BadgedBox
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.NavigationBar
import androidx.compose.material3.NavigationBarItem
import androidx.compose.material3.NavigationBarItemDefaults
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.scale
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import io.github.priyanshu643.sandesh.AppModel
import io.github.priyanshu643.sandesh.MainActivity
import io.github.priyanshu643.sandesh.R
import io.github.priyanshu643.sandesh.core.Wire
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.delay

@Composable
fun Root(model: AppModel, activity: MainActivity) {
    val call = model.call
    val callFull = call.isActive && !(call.minimized && call.state != "ringing")
    val watching = model.live.watching != null

    LaunchedEffect(call.state) { activity.overLockScreen(call.state == "ringing" || call.state == "live" || call.state == "connecting") }
    val view = LocalView.current
    DisposableEffect(call.isActive || watching || model.remote.state == "open") {
        view.keepScreenOn = call.isActive || watching || model.remote.state == "open"
        onDispose { }
    }

    Box(Modifier.fillMaxSize().background(MaterialTheme.colorScheme.background)) {
        AnimatedContent(
            targetState = model.myName.isEmpty(),
            transitionSpec = { (fadeIn(tween(600)) + scaleIn(tween(600), initialScale = 0.94f)) togetherWith fadeOut(tween(300)) },
            label = "start",
        ) { onboarding ->
            if (onboarding) Onboarding(model, activity) else Home(model, activity)
        }

        AnimatedVisibility(
            visible = watching && !callFull,
            enter = fadeIn(tween(250)) + scaleIn(bouncy(), initialScale = 0.9f),
            exit = fadeOut(tween(200)) + scaleOut(targetScale = 0.9f),
        ) { LiveScreen(model) }

        AnimatedVisibility(
            visible = model.remote.state != "idle",
            enter = slideInVertically(bouncy()) { it } + fadeIn(),
            exit = slideOutVertically(tween(250)) { it } + fadeOut(),
        ) { RemoteScreen(model) }

        AnimatedVisibility(
            visible = callFull,
            enter = slideInVertically(bouncy()) { it } + fadeIn(),
            exit = slideOutVertically(tween(300)) { it } + fadeOut(tween(300)),
        ) { CallScreen(model, activity) }

        AnimatedVisibility(
            visible = call.isActive && call.minimized && call.state != "ringing",
            enter = scaleIn(bouncy(), initialScale = 0.4f, transformOrigin = androidx.compose.ui.graphics.TransformOrigin(1f, 0f)) + fadeIn(),
            exit = scaleOut(targetScale = 0.4f, transformOrigin = androidx.compose.ui.graphics.TransformOrigin(1f, 0f)) + fadeOut(),
        ) { MiniCall(model) }

        Toast(call.message) { call.message = "" }
        Toast(model.live.message) { model.live.message = "" }
        Toast(model.remote.message) { model.remote.message = "" }

        model.problem?.let { text ->
            AlertDialog(
                onDismissRequest = { model.problem = null },
                confirmButton = { TextButton(onClick = { model.problem = null }) { Text("OK") } },
                title = { Text("Sandesh") },
                text = { Text(text) },
            )
        }
    }
}

// A short note at the top ("Call ended"), gone after a few seconds.
@Composable
private fun Toast(text: String, clear: () -> Unit) {
    var shown by remember { mutableStateOf("") }
    LaunchedEffect(text) {
        if (text.isNotEmpty()) {
            shown = text
            delay(3200)
            clear()
        }
    }
    Box(Modifier.fillMaxWidth().statusBarsPadding().padding(top = 12.dp), contentAlignment = Alignment.TopCenter) {
        AnimatedVisibility(
            visible = text.isNotEmpty(),
            enter = slideInVertically(bouncy()) { -it * 2 } + fadeIn(),
            exit = slideOutVertically(tween(250)) { -it * 2 } + fadeOut(),
        ) {
            Surface(shape = RoundedCornerShape(50), color = MaterialTheme.colorScheme.inverseSurface, shadowElevation = 6.dp) {
                Text(
                    shown,
                    color = MaterialTheme.colorScheme.inverseOnSurface,
                    style = MaterialTheme.typography.labelLarge,
                    modifier = Modifier.padding(horizontal = 18.dp, vertical = 10.dp),
                )
            }
        }
    }
}

@Composable
private fun Home(model: AppModel, activity: MainActivity) {
    val ui = model.ui
    LaunchedEffect(Unit) { activity.withPermissions(activity.firstRunPermissions()) { } }
    Box(Modifier.fillMaxSize()) {
        Scaffold(
            bottomBar = { BottomBar(model) },
            contentWindowInsets = WindowInsets(0, 0, 0, 0),
        ) { padding ->
            AnimatedContent(
                targetState = ui.tab,
                transitionSpec = {
                    (fadeIn(tween(220, delayMillis = 60)) + scaleIn(tween(220, delayMillis = 60), initialScale = 0.97f)) togetherWith
                        fadeOut(tween(90))
                },
                label = "tab",
            ) { tab ->
                Box(Modifier.padding(padding)) {
                    when (tab) {
                        "chats" -> PeopleScreen(model, groups = false)
                        "groups" -> PeopleScreen(model, groups = true)
                        "files" -> FilesScreen(model)
                        else -> AccountScreen(model, activity)
                    }
                }
            }
        }
        ChatHost(model, activity)
        AnimatedVisibility(
            visible = ui.connectionsOpen,
            enter = slideInHorizontally(bouncy()) { it } + fadeIn(tween(150)),
            exit = slideOutHorizontally(tween(260)) { it } + fadeOut(tween(260)),
        ) { ConnectionsScreen(model) }
    }
}

@Composable
private fun BottomBar(model: AppModel) {
    val ui = model.ui
    NavigationBar(containerColor = MaterialTheme.colorScheme.surfaceContainer) {
        @Composable
        fun item(tab: String, label: String, on: ImageVector, off: ImageVector, badge: String?) {
            val selected = ui.tab == tab
            val bump by animateFloatAsState(if (selected) 1.12f else 1f, bouncy(), label = "bump")
            NavigationBarItem(
                selected = selected,
                onClick = { ui.tab = tab },
                icon = {
                    BadgedBox(badge = { if (badge != null) Badge(containerColor = Sandesh, contentColor = Ink) { Text(badge) } }) {
                        Icon(if (selected) on else off, label, modifier = Modifier.scale(bump))
                    }
                },
                label = { Text(label) },
                colors = NavigationBarItemDefaults.colors(
                    indicatorColor = MaterialTheme.colorScheme.primaryContainer,
                    selectedIconColor = MaterialTheme.colorScheme.onPrimaryContainer,
                ),
            )
        }
        fun count(n: Int) = if (n > 0) (if (n > 99) "99+" else n.toString()) else null
        item("chats", "Chats", Icons.Rounded.ChatBubble, Icons.Outlined.ChatBubbleOutline, count(model.unreadPeople))
        item("groups", "Groups", Icons.Rounded.Groups, Icons.Outlined.Groups, count(model.unreadGroups))
        item("files", "Files", Icons.Rounded.SwapVert, Icons.Outlined.SwapVert, count(model.incomingCount))
        item("account", "Account", Icons.Rounded.AccountCircle, Icons.Outlined.AccountCircle, if (model.update != null) "New" else null)
    }
}

// The open chat slides in over everything. Swiping back previews where
// you're going: the chat shrinks and slides with your finger.
@Composable
private fun ChatHost(model: AppModel, activity: MainActivity) {
    val ui = model.ui
    val open = ui.openChat
    var shown by remember { mutableStateOf<String?>(null) }
    if (open != null) shown = open
    var progress by remember { mutableFloatStateOf(0f) }
    LaunchedEffect(open) { if (open != null) progress = 0f }

    PredictiveBackHandler(enabled = open != null) { events ->
        try {
            events.collect { progress = it.progress }
            ui.openChat = null
        } catch (e: CancellationException) {
            val start = progress
            Animatable(start).animateTo(0f, snappy()) { progress = value }
            throw e
        }
    }

    AnimatedVisibility(
        visible = open != null,
        enter = slideInHorizontally(bouncy()) { it } + fadeIn(tween(150)),
        exit = slideOutHorizontally(tween(260)) { it } + fadeOut(tween(260)),
    ) {
        val id = shown ?: return@AnimatedVisibility
        Box(
            Modifier
                .fillMaxSize()
                .graphicsLayer {
                    val p = progress
                    translationX = p * size.width * 0.18f
                    scaleX = 1f - 0.08f * p
                    scaleY = 1f - 0.08f * p
                    shape = RoundedCornerShape((p * 32).dp)
                    clip = p > 0f
                },
        ) {
            ChatScreen(model, id, activity, onBack = { ui.openChat = null })
        }
    }
}

// MARK: - First launch

@Composable
private fun Onboarding(model: AppModel, activity: MainActivity) {
    var name by remember { mutableStateOf("") }
    val focus = remember { FocusRequester() }
    val logo = remember { Animatable(0.4f) }
    val tilt = remember { Animatable(-18f) }
    LaunchedEffect(Unit) {
        logo.animateTo(1f, bouncy())
    }
    LaunchedEffect(Unit) {
        tilt.animateTo(0f, androidx.compose.animation.core.spring(dampingRatio = 0.35f, stiffness = 120f))
        delay(150)
        io.github.priyanshu643.sandesh.quietly { focus.requestFocus() }
    }
    fun done() {
        model.setName(name)
    }
    Box(Modifier.fillMaxSize()) {
        Backdrop()
        Column(
            Modifier
                .fillMaxSize()
                .safeDrawingPadding()
                .imePadding()
                .padding(28.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
            verticalArrangement = Arrangement.Center,
        ) {
            Box(
                Modifier
                    .size(124.dp)
                    .graphicsLayer {
                        scaleX = logo.value
                        scaleY = logo.value
                        rotationZ = tilt.value
                    }
                    .clip(RoundedCornerShape(34.dp))
                    .background(Sandesh),
                contentAlignment = Alignment.Center,
            ) {
                Image(painterResource(R.drawable.ic_launcher_foreground), null, Modifier.size(170.dp))
            }
            Spacer(Modifier.height(28.dp))
            Text("Sandesh", style = MaterialTheme.typography.headlineLarge)
            Spacer(Modifier.height(8.dp))
            Text(
                "Chat, call and send files to people on the same Wi-Fi. No internet, no account.",
                textAlign = TextAlign.Center,
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                style = MaterialTheme.typography.bodyLarge,
            )
            Spacer(Modifier.height(32.dp))
            OutlinedTextField(
                value = name,
                onValueChange = { name = it.take(40) },
                placeholder = { Text("What should friends call you?") },
                singleLine = true,
                shape = RoundedCornerShape(50),
                keyboardOptions = KeyboardOptions(capitalization = KeyboardCapitalization.Words, imeAction = ImeAction.Go),
                keyboardActions = KeyboardActions(onGo = { done() }),
                colors = OutlinedTextFieldDefaults.colors(
                    focusedContainerColor = MaterialTheme.colorScheme.surfaceContainerLowest.copy(alpha = 0.7f),
                    unfocusedContainerColor = MaterialTheme.colorScheme.surfaceContainerLowest.copy(alpha = 0.5f),
                    focusedBorderColor = Sandesh,
                ),
                modifier = Modifier.fillMaxWidth().focusRequester(focus),
            )
            Spacer(Modifier.height(14.dp))
            Button(
                onClick = { done() },
                enabled = Wire.cleanName(name).isNotEmpty(),
                colors = ButtonDefaults.buttonColors(containerColor = Sandesh, contentColor = Ink),
                modifier = Modifier.fillMaxWidth().height(54.dp),
            ) {
                Text("Continue", fontWeight = FontWeight.Bold, style = MaterialTheme.typography.titleMedium)
            }
        }
    }
}
