package io.github.priyanshu643.sandesh.ui

import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.Animatable
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.animateColorAsState
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.scaleIn
import androidx.compose.animation.scaleOut
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.rounded.VolumeUp
import androidx.compose.material.icons.rounded.Call
import androidx.compose.material.icons.rounded.CallEnd
import androidx.compose.material.icons.rounded.Cameraswitch
import androidx.compose.material.icons.rounded.KeyboardArrowDown
import androidx.compose.material.icons.rounded.Mic
import androidx.compose.material.icons.rounded.MicOff
import androidx.compose.material.icons.rounded.Videocam
import androidx.compose.material.icons.rounded.VideocamOff
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.IntOffset
import androidx.compose.ui.unit.dp
import io.github.priyanshu643.sandesh.AppModel
import io.github.priyanshu643.sandesh.MainActivity
import io.github.priyanshu643.sandesh.Peer
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlin.math.roundToInt

@Composable
fun CallScreen(model: AppModel, activity: MainActivity) {
    val call = model.call
    val peer = model.peers[call.peer] ?: Peer(id = call.peer.ifEmpty { "x" }, name = call.peerName)
    val (top, bottom) = hueFor(peer.id)
    val showVideo = call.video && call.remoteImage != null
    Box(
        Modifier
            .fillMaxSize()
            .background(Brush.verticalGradient(listOf(top.copy(alpha = 0.55f).compositeOver(Ink), Ink, Color.Black)))
            .clickable(interactionSource = remember { MutableInteractionSource() }, indication = null) { },
    ) {
        // Their picture fills the screen once it arrives.
        AnimatedVisibility(showVideo, enter = fadeIn(tween(400)), exit = fadeOut()) {
            call.remoteImage?.let { Image(it, null, contentScale = ContentScale.Crop, modifier = Modifier.fillMaxSize()) }
        }

        Column(
            Modifier.fillMaxSize().safeDrawingPadding().padding(horizontal = 24.dp, vertical = 16.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                if (call.state != "ringing") {
                    RoundButton(Icons.Rounded.KeyboardArrowDown, "Minimize", Color.White.copy(alpha = 0.16f), size = 44) { call.minimized = true }
                }
            }
            if (!showVideo) {
                Spacer(Modifier.weight(0.6f))
                val ringing = call.state == "calling" || call.state == "ringing"
                Box(Modifier.size(260.dp), contentAlignment = Alignment.Center) {
                    if (ringing) Ripples(Modifier.size(260.dp), color = top, rings = 3, period = 2200)
                    Avatar(peer, size = 128.dp)
                }
                Spacer(Modifier.height(8.dp))
            } else {
                Spacer(Modifier.weight(1f))
            }
            Text(
                peer.name,
                style = MaterialTheme.typography.headlineMedium,
                color = Color.White,
            )
            Spacer(Modifier.height(6.dp))
            CallStatus(model)
            Spacer(Modifier.weight(1f))
            Controls(model, activity)
        }

        // Your own camera, in a corner.
        AnimatedVisibility(
            visible = call.video && call.cameraOn && call.localImage != null,
            enter = scaleIn(bouncy()) + fadeIn(),
            exit = scaleOut() + fadeOut(),
            modifier = Modifier.align(Alignment.TopEnd).statusBarsPadding().padding(top = 64.dp, end = 16.dp),
        ) {
            call.localImage?.let {
                Image(
                    it, "You", contentScale = ContentScale.Crop,
                    modifier = Modifier.width(108.dp).height(150.dp).shadow(12.dp, RoundedCornerShape(18.dp)).clip(RoundedCornerShape(18.dp)),
                )
            }
        }
    }
}

private fun Color.compositeOver(background: Color): Color {
    val a = alpha
    return Color(red * a + background.red * (1 - a), green * a + background.green * (1 - a), blue * a + background.blue * (1 - a))
}

@Composable
private fun CallStatus(model: AppModel) {
    val call = model.call
    var now by remember { mutableLongStateOf(android.os.SystemClock.elapsedRealtime()) }
    LaunchedEffect(call.state) {
        while (call.state == "live") {
            now = android.os.SystemClock.elapsedRealtime()
            delay(500)
        }
    }
    val text = when (call.state) {
        "calling" -> if (call.video) "Video calling…" else "Calling…"
        "ringing" -> if (call.video) "Wants to video call" else "Calling you"
        "connecting" -> "Connecting…"
        "live" -> clock(((now - (call.startedAt ?: now)) / 1000).coerceAtLeast(0))
        else -> ""
    }
    AnimatedContent(targetState = text, transitionSpec = { fadeIn() togetherWith fadeOut() }, label = "status") {
        Text(it, color = Color.White.copy(alpha = 0.75f), style = MaterialTheme.typography.titleMedium)
    }
}

@Composable
private fun Controls(model: AppModel, activity: MainActivity) {
    val call = model.call
    AnimatedContent(
        targetState = call.state == "ringing",
        transitionSpec = { (fadeIn() + scaleIn(initialScale = 0.9f)) togetherWith fadeOut() },
        label = "controls",
    ) { ringing ->
        if (ringing) {
            Row(Modifier.fillMaxWidth().padding(bottom = 24.dp), horizontalArrangement = Arrangement.SpaceEvenly) {
                Labeled("Decline") { RoundButton(Icons.Rounded.CallEnd, "Decline", Danger, size = 72) { call.hangUp() } }
                // The answer button nudges you, like a phone ringing.
                val transition = rememberInfiniteTransition(label = "answer")
                val lift by transition.animateFloat(0f, -10f, infiniteRepeatable(tween(500), RepeatMode.Reverse), label = "lift")
                Labeled("Answer") {
                    Box(Modifier.graphicsLayer { translationY = lift * density }) {
                        RoundButton(if (call.video) Icons.Rounded.Videocam else Icons.Rounded.Call, "Answer", Online, size = 72) {
                            activity.withPermissions(activity.callPermissions(call.video)) { call.accept() }
                        }
                    }
                }
            }
        } else {
            Surface(
                shape = RoundedCornerShape(36.dp),
                color = Color.White.copy(alpha = 0.12f),
                modifier = Modifier.padding(bottom = 12.dp),
            ) {
                Row(Modifier.padding(12.dp), horizontalArrangement = Arrangement.spacedBy(14.dp), verticalAlignment = Alignment.CenterVertically) {
                    Toggle(if (call.muted) Icons.Rounded.MicOff else Icons.Rounded.Mic, if (call.muted) "Unmute" else "Mute", call.muted) { call.toggleMute() }
                    Toggle(Icons.AutoMirrored.Rounded.VolumeUp, "Speaker", call.speaker) { call.toggleSpeaker() }
                    if (call.video) {
                        Toggle(if (call.cameraOn) Icons.Rounded.Videocam else Icons.Rounded.VideocamOff, "Camera", !call.cameraOn) { call.toggleCamera() }
                        Toggle(Icons.Rounded.Cameraswitch, "Switch camera", false) { call.flipCamera() }
                    }
                    RoundButton(Icons.Rounded.CallEnd, "Hang up", Danger, size = 60) { call.hangUp() }
                }
            }
        }
    }
}

@Composable
private fun Labeled(label: String, content: @Composable () -> Unit) {
    Column(horizontalAlignment = Alignment.CenterHorizontally) {
        content()
        Spacer(Modifier.height(8.dp))
        Text(label, color = Color.White, style = MaterialTheme.typography.labelLarge)
    }
}

@Composable
private fun Toggle(icon: ImageVector, label: String, on: Boolean, onClick: () -> Unit) {
    val background by animateColorAsState(if (on) Color.White else Color.White.copy(alpha = 0.14f), label = "toggle")
    val tint by animateColorAsState(if (on) Ink else Color.White, label = "tint")
    RoundButton(icon, label, background, tint = tint, size = 56, onClick = onClick)
}

@Composable
fun RoundButton(icon: ImageVector, label: String, color: Color, tint: Color = Color.White, size: Int = 56, onClick: () -> Unit) {
    val press = remember { MutableInteractionSource() }
    Box(
        Modifier
            .size(size.dp)
            .pressScale(press, 0.86f)
            .clip(CircleShape)
            .background(color)
            .clickable(interactionSource = press, indication = null, onClick = onClick),
        contentAlignment = Alignment.Center,
    ) {
        Icon(icon, label, tint = tint, modifier = Modifier.size((size * 0.45f).dp))
    }
}

// The call, shrunk to a small card you can drag anywhere. It springs to
// the nearest side when you let go. Tap it to go back to the call.
@Composable
fun MiniCall(model: AppModel) {
    val call = model.call
    val density = LocalDensity.current
    val scope = rememberCoroutineScope()
    BoxWithConstraints(Modifier.fillMaxSize().safeDrawingPadding().padding(12.dp)) {
        val cardWidth = with(density) { 220.dp.toPx() }
        val cardHeight = with(density) { (if (call.video && call.remoteImage != null) 180.dp else 64.dp).toPx() }
        val maxX = constraints.maxWidth - cardWidth
        val maxY = constraints.maxHeight - cardHeight
        val x = remember { Animatable(maxX.coerceAtLeast(0f)) }
        val y = remember { Animatable(with(density) { 48.dp.toPx() }) }
        LaunchedEffect(maxX, maxY) {
            x.snapTo(x.value.coerceIn(0f, maxX.coerceAtLeast(0f)))
            y.snapTo(y.value.coerceIn(0f, maxY.coerceAtLeast(0f)))
        }
        Surface(
            shape = RoundedCornerShape(22.dp),
            color = MaterialTheme.colorScheme.inverseSurface,
            shadowElevation = 12.dp,
            modifier = Modifier
                .offset { IntOffset(x.value.roundToInt(), y.value.roundToInt()) }
                .width(220.dp)
                .pointerInput(maxX, maxY) {
                    detectDragGestures(
                        onDrag = { change, drag ->
                            change.consume()
                            scope.launch {
                                x.snapTo((x.value + drag.x).coerceIn(0f, maxX))
                                y.snapTo((y.value + drag.y).coerceIn(0f, maxY))
                            }
                        },
                        onDragEnd = {
                            scope.launch { x.animateTo(if (x.value + cardWidth / 2 < constraints.maxWidth / 2) 0f else maxX, bouncy()) }
                        },
                    )
                }
                .clickable { call.minimized = false },
        ) {
            Column {
                if (call.video && call.remoteImage != null) {
                    call.remoteImage?.let {
                        Image(it, null, contentScale = ContentScale.Crop, modifier = Modifier.fillMaxWidth().height(116.dp))
                    }
                }
                Row(Modifier.padding(horizontal = 10.dp, vertical = 8.dp), verticalAlignment = Alignment.CenterVertically) {
                    val transition = rememberInfiniteTransition(label = "mini")
                    val glow by transition.animateFloat(0.4f, 1f, infiniteRepeatable(tween(900), RepeatMode.Reverse), label = "glow")
                    Box(Modifier.size(8.dp).graphicsLayer { alpha = glow }.clip(CircleShape).background(Online))
                    Spacer(Modifier.width(8.dp))
                    Column(Modifier.weight(1f)) {
                        Text(
                            call.peerName, color = MaterialTheme.colorScheme.inverseOnSurface,
                            fontWeight = FontWeight.SemiBold, maxLines = 1,
                        )
                        MiniClock(model)
                    }
                    IconButton(onClick = { call.toggleMute() }, modifier = Modifier.size(36.dp)) {
                        Icon(if (call.muted) Icons.Rounded.MicOff else Icons.Rounded.Mic, "Mute", tint = MaterialTheme.colorScheme.inverseOnSurface)
                    }
                    Box(
                        Modifier.size(36.dp).clip(CircleShape).background(Danger).clickable { call.hangUp() },
                        contentAlignment = Alignment.Center,
                    ) { Icon(Icons.Rounded.CallEnd, "Hang up", tint = Color.White, modifier = Modifier.size(20.dp)) }
                }
            }
        }
    }
}

@Composable
private fun MiniClock(model: AppModel) {
    val call = model.call
    var now by remember { mutableLongStateOf(android.os.SystemClock.elapsedRealtime()) }
    LaunchedEffect(Unit) {
        while (true) {
            now = android.os.SystemClock.elapsedRealtime()
            delay(1000)
        }
    }
    val text = if (call.state == "live") clock(((now - (call.startedAt ?: now)) / 1000).coerceAtLeast(0)) else "Connecting…"
    Text(text, color = MaterialTheme.colorScheme.inverseOnSurface.copy(alpha = 0.7f), style = MaterialTheme.typography.labelMedium)
}
