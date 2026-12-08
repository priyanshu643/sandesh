package io.github.priyanshu643.sandesh.ui

import androidx.activity.compose.BackHandler
import androidx.activity.compose.LocalActivity
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.animation.expandVertically
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.shrinkVertically
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.calculatePan
import androidx.compose.foundation.gestures.calculateZoom
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.horizontalScroll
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
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Close
import androidx.compose.material.icons.rounded.Keyboard
import androidx.compose.material.icons.rounded.MusicNote
import androidx.compose.material.icons.rounded.Tv
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableFloatStateOf
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Rect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalSoftwareKeyboardController
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import io.github.priyanshu643.sandesh.AppModel
import kotlinx.coroutines.delay
import kotlin.math.abs
import kotlin.math.min

// Hides the status and navigation bars while something fills the screen.
@Composable
private fun Immersive() {
    val activity = LocalActivity.current ?: return
    DisposableEffect(Unit) {
        val controller = WindowCompat.getInsetsController(activity.window, activity.window.decorView)
        controller.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        controller.hide(WindowInsetsCompat.Type.systemBars())
        onDispose { controller.show(WindowInsetsCompat.Type.systemBars()) }
    }
}

// Watching a stream: their picture fills the screen (turn the phone for a
// movie); tap to show or hide the controls.
@Composable
fun LiveScreen(model: AppModel) {
    val live = model.live
    val watching = live.watching
    var controls by remember { mutableStateOf(true) }
    var touched by remember { mutableIntStateOf(0) }
    LaunchedEffect(touched, controls) {
        if (controls) {
            delay(3500)
            controls = false
        }
    }
    BackHandler { live.leave() }
    Immersive()
    Box(
        Modifier
            .fillMaxSize()
            .background(Color.Black)
            .clickable(interactionSource = remember { MutableInteractionSource() }, indication = null) {
                controls = !controls
                touched++
            },
    ) {
        val image = live.image
        AnimatedContent(
            targetState = image != null && watching?.kind != "music",
            transitionSpec = { fadeIn(tween(400)) togetherWith fadeOut(tween(200)) },
            label = "picture",
            modifier = Modifier.fillMaxSize(),
        ) { showing ->
            if (showing && image != null) {
                Image(image, null, contentScale = ContentScale.Fit, modifier = Modifier.fillMaxSize())
            } else {
                Column(Modifier.fillMaxSize(), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.Center) {
                    val transition = rememberInfiniteTransition(label = "waiting")
                    val pulse by transition.animateFloat(0.92f, 1.08f, infiniteRepeatable(tween(900), RepeatMode.Reverse), label = "pulse")
                    Icon(
                        if (watching?.kind == "music") Icons.Rounded.MusicNote else Icons.Rounded.Tv, null,
                        tint = Sandesh,
                        modifier = Modifier.size(72.dp).graphicsLayer { scaleX = pulse; scaleY = pulse },
                    )
                    Spacer(Modifier.height(14.dp))
                    Text(watching?.title ?: "", style = MaterialTheme.typography.titleLarge, color = Color.White, textAlign = TextAlign.Center)
                    Text(
                        if (image == null && watching?.kind != "music") "Connecting…" else model.nameOf(watching?.host ?: ""),
                        color = Color.White.copy(alpha = 0.6f),
                    )
                }
            }
        }
        AnimatedVisibility(
            visible = controls,
            enter = fadeIn() + slideInVertically { -it },
            exit = fadeOut() + slideOutVertically { -it },
            modifier = Modifier.align(Alignment.TopCenter),
        ) {
            Row(
                Modifier
                    .fillMaxWidth()
                    .background(androidx.compose.ui.graphics.Brush.verticalGradient(listOf(Color.Black.copy(alpha = 0.7f), Color.Transparent)))
                    .safeDrawingPadding()
                    .padding(horizontal = 16.dp, vertical = 10.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                LivePill(big = true)
                Spacer(Modifier.width(12.dp))
                Text(
                    "${watching?.title ?: ""} · ${model.nameOf(watching?.host ?: "")}",
                    color = Color.White,
                    fontWeight = FontWeight.SemiBold,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f),
                )
                RoundButton(Icons.Rounded.Close, "Stop watching", Color.White.copy(alpha = 0.18f), size = 44) { live.leave() }
            }
        }
    }
}

// Their computer's screen, after they pressed Allow. With control, a tap
// clicks there, a long press right-clicks, and dragging drags. Pinch to
// zoom in; with two fingers, move around (or scroll, when not zoomed).
@Composable
fun RemoteScreen(model: AppModel) {
    val remote = model.remote
    BackHandler { remote.end() }
    if (remote.state == "asking") {
        Box(Modifier.fillMaxSize().background(Color.Black.copy(alpha = 0.6f)).clickable(enabled = false) {}, contentAlignment = Alignment.Center) {
            Surface(shape = MaterialTheme.shapes.extraLarge, color = MaterialTheme.colorScheme.surfaceContainerHigh, modifier = Modifier.padding(32.dp)) {
                Column(Modifier.padding(24.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                    Ripples(Modifier.size(140.dp)) {
                        Box(Modifier.size(56.dp).clip(CircleShape).background(Sandesh), contentAlignment = Alignment.Center) {
                            Icon(Icons.Rounded.Tv, null, tint = Ink)
                        }
                    }
                    Text(
                        "Asking ${remote.peerName}…",
                        style = MaterialTheme.typography.titleLarge,
                    )
                    Spacer(Modifier.height(6.dp))
                    Text(
                        "They need to press Allow on their computer to let you ${if (remote.control) "control" else "see"} their screen.",
                        textAlign = TextAlign.Center,
                        color = MaterialTheme.colorScheme.onSurfaceVariant,
                    )
                    Spacer(Modifier.height(16.dp))
                    TextButton(onClick = { remote.end() }) { Text("Cancel") }
                }
            }
        }
        return
    }
    Immersive()
    var keyboard by remember { mutableStateOf(false) }
    Box(Modifier.fillMaxSize().background(Color.Black)) {
        Column(Modifier.fillMaxSize()) {
            Row(
                Modifier.fillMaxWidth().background(Color(0xFF15161D)).statusBarsPadding().padding(horizontal = 12.dp, vertical = 6.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Icon(Icons.Rounded.Tv, null, tint = Sandesh)
                Spacer(Modifier.width(10.dp))
                Text(
                    if (remote.control) "Controlling ${remote.peerName}'s screen" else "Seeing ${remote.peerName}'s screen",
                    color = Color.White, fontWeight = FontWeight.SemiBold, maxLines = 1, overflow = TextOverflow.Ellipsis,
                    modifier = Modifier.weight(1f),
                )
                if (remote.control) {
                    RoundButton(Icons.Rounded.Keyboard, "Keyboard", if (keyboard) Sandesh else Color.White.copy(alpha = 0.14f), tint = if (keyboard) Ink else Color.White, size = 40) {
                        keyboard = !keyboard
                    }
                    Spacer(Modifier.width(8.dp))
                }
                Button(onClick = { remote.end() }, colors = ButtonDefaults.buttonColors(containerColor = Danger, contentColor = Color.White)) { Text("End") }
            }
            Screen(model, Modifier.weight(1f).fillMaxWidth())
            AnimatedVisibility(keyboard && remote.control, enter = expandVertically() + fadeIn(), exit = shrinkVertically() + fadeOut()) {
                Keys(model)
            }
        }
    }
}

@Composable
private fun Screen(model: AppModel, modifier: Modifier) {
    val remote = model.remote
    val picture = remote.picture
    var scale by remember { mutableFloatStateOf(1f) }
    var offset by remember { mutableStateOf(Offset.Zero) }
    BoxWithConstraints(modifier.clip(RoundedCornerShape(0.dp)), contentAlignment = Alignment.Center) {
        val box = androidx.compose.ui.geometry.Size(constraints.maxWidth.toFloat(), constraints.maxHeight.toFloat())
        if (picture == null) {
            Column(horizontalAlignment = Alignment.CenterHorizontally) {
                Ripples(Modifier.size(120.dp), color = Sandesh)
                Text("Connecting to ${remote.peerName}'s screen…", color = Color.White)
            }
            return@BoxWithConstraints
        }
        // Where the picture sits in the box before zooming (it keeps its shape).
        val fit = min(box.width / picture.width, box.height / picture.height)
        val shown = Rect(
            Offset((box.width - picture.width * fit) / 2, (box.height - picture.height * fit) / 2),
            androidx.compose.ui.geometry.Size(picture.width * fit, picture.height * fit),
        )
        fun clampOffset(o: Offset, s: Float): Offset {
            val maxX = (shown.width * s - box.width).coerceAtLeast(0f) / 2 + (box.width - shown.width) / 2 * (s - 1)
            val maxY = (shown.height * s - box.height).coerceAtLeast(0f) / 2 + (box.height - shown.height) / 2 * (s - 1)
            return Offset(o.x.coerceIn(-maxX, maxX), o.y.coerceIn(-maxY, maxY))
        }
        // From a touch to 0..1 across their screen.
        fun toScreen(p: Offset): Offset {
            val center = Offset(box.width / 2, box.height / 2)
            val q = (p - center - offset) / scale + center
            return Offset((q.x - shown.left) / shown.width, (q.y - shown.top) / shown.height)
        }
        Image(
            picture, null,
            contentScale = ContentScale.Fit,
            modifier = Modifier
                .fillMaxSize()
                .graphicsLayer {
                    scaleX = scale
                    scaleY = scale
                    translationX = offset.x
                    translationY = offset.y
                }
                .pointerInput(remote.control, box) {
                    awaitEachGesture {
                        val down = awaitFirstDown(requireUnconsumed = false)
                        var dragging = false
                        var multi = false
                        var scrolled = 0f
                        while (true) {
                            val event = awaitPointerEvent()
                            val pressed = event.changes.filter { it.pressed }
                            if (pressed.isEmpty()) break
                            if (pressed.size >= 2) {
                                multi = true
                                if (dragging) {
                                    remote.button(1, false)
                                    dragging = false
                                }
                                val zoom = event.calculateZoom()
                                val pan = event.calculatePan()
                                val next = (scale * zoom).coerceIn(1f, 5f)
                                if (next > 1.01f || scale > 1.01f) {
                                    scale = next
                                    offset = clampOffset(offset + pan, scale)
                                } else if (remote.control) {
                                    scrolled += pan.y
                                    val step = 36.dp.toPx()
                                    while (abs(scrolled) >= step) {
                                        remote.scroll(if (scrolled > 0) -1f else 1f)
                                        scrolled -= if (scrolled > 0) step else -step
                                    }
                                }
                                event.changes.forEach { it.consume() }
                            } else if (!multi) {
                                val change = pressed[0]
                                val moved = (change.position - down.position).getDistance() > viewConfiguration.touchSlop
                                if (remote.control) {
                                    if (!dragging && moved) {
                                        dragging = true
                                        val start = toScreen(down.position)
                                        remote.move(start.x, start.y, force = true)
                                        remote.button(1, true)
                                    }
                                    if (dragging) {
                                        val p = toScreen(change.position)
                                        remote.move(p.x, p.y)
                                        change.consume()
                                    }
                                } else if (moved && scale > 1.01f) {
                                    offset = clampOffset(offset + (change.position - change.previousPosition), scale)
                                    change.consume()
                                }
                            }
                        }
                        if (dragging) remote.button(1, false)
                    }
                }
                .pointerInput(remote.control, box) {
                    detectTapGestures(
                        onTap = { p ->
                            if (remote.control) {
                                val s = toScreen(p)
                                if (s.x in 0f..1f && s.y in 0f..1f) remote.click(s.x, s.y)
                            }
                        },
                        onLongPress = { p ->
                            if (remote.control) {
                                val s = toScreen(p)
                                if (s.x in 0f..1f && s.y in 0f..1f) remote.click(s.x, s.y, which = 2)
                            }
                        },
                    )
                },
        )
    }
}

// Typing on their computer: whatever you type goes there, plus keys a
// phone keyboard doesn't have.
@Composable
private fun Keys(model: AppModel) {
    val remote = model.remote
    val sentinel = "  "
    var value by remember { mutableStateOf(TextFieldValue(sentinel, TextRange(sentinel.length))) }
    var ctrl by remember { mutableStateOf(false) }
    var alt by remember { mutableStateOf(false) }
    val focus = remember { FocusRequester() }
    val keyboard = LocalSoftwareKeyboardController.current
    LaunchedEffect(Unit) {
        io.github.priyanshu643.sandesh.quietly { focus.requestFocus() }
        keyboard?.show()
    }
    fun mods() = buildList {
        if (ctrl) add("ctrl")
        if (alt) add("alt")
    }
    fun send(text: String) {
        if (ctrl || alt) {
            for (c in text) {
                if (c.isLetterOrDigit()) remote.key(c.lowercase(), mods()) else remote.text(c.toString())
            }
            ctrl = false
            alt = false
        } else {
            remote.text(text)
        }
    }
    Column(Modifier.fillMaxWidth().background(Color(0xFF15161D)).navigationBarsPadding().imePadding()) {
        Row(
            Modifier.horizontalScroll(rememberScrollState()).padding(horizontal = 8.dp, vertical = 6.dp),
            horizontalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            @Composable
            fun key(label: String, on: Boolean = false, action: () -> Unit) {
                Surface(
                    onClick = action,
                    shape = RoundedCornerShape(10.dp),
                    color = if (on) Sandesh else Color.White.copy(alpha = 0.12f),
                ) {
                    Text(
                        label, color = if (on) Ink else Color.White, fontWeight = FontWeight.SemiBold,
                        modifier = Modifier.padding(horizontal = 12.dp, vertical = 8.dp),
                    )
                }
            }
            key("Ctrl", ctrl) { ctrl = !ctrl }
            key("Alt", alt) { alt = !alt }
            key("Esc") { remote.key("Escape", mods()) }
            key("Tab") { remote.key("Tab", mods()) }
            key("←") { remote.key("Left", mods()) }
            key("↑") { remote.key("Up", mods()) }
            key("↓") { remote.key("Down", mods()) }
            key("→") { remote.key("Right", mods()) }
            key("Enter") { remote.key("Return", mods()) }
            key("⌫") { remote.key("BackSpace", mods()) }
            key("Del") { remote.key("Delete", mods()) }
            key("Home") { remote.key("Home", mods()) }
            key("End") { remote.key("End", mods()) }
        }
        // An invisible field that catches the phone keyboard.
        BasicTextField(
            value = value,
            onValueChange = { next ->
                val old = value.text
                val now = next.text
                when {
                    now.length < old.length -> repeat(old.length - now.length) { remote.key("BackSpace") }
                    now.startsWith(old) && now.length > old.length -> send(now.substring(old.length))
                    now != old -> send(now.trim())
                }
                value = TextFieldValue(sentinel, TextRange(sentinel.length))
            },
            keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Ascii, imeAction = ImeAction.Send, autoCorrectEnabled = false),
            keyboardActions = KeyboardActions(onSend = { remote.key("Return") }),
            modifier = Modifier.size(1.dp).focusRequester(focus).graphicsLayer { alpha = 0f },
        )
    }
}
