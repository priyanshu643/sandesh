package io.github.priyanshu643.sandesh.ui

import android.text.format.DateFormat
import android.text.format.DateUtils
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.core.LinearEasing
import androidx.compose.animation.core.RepeatMode
import androidx.compose.animation.core.animateFloat
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.infiniteRepeatable
import androidx.compose.animation.core.rememberInfiniteTransition
import androidx.compose.animation.core.tween
import androidx.compose.animation.scaleIn
import androidx.compose.animation.scaleOut
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.rounded.Groups
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.drawBehind
import androidx.compose.ui.draw.scale
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import io.github.priyanshu643.sandesh.Peer
import java.util.Date
import kotlin.math.cos
import kotlin.math.sin

private val hues = listOf(
    Color(0xFFFF9F0A) to Color(0xFFFF6B00),
    Color(0xFFFF375F) to Color(0xFFD70060),
    Color(0xFFBF5AF2) to Color(0xFF8E3BD6),
    Color(0xFF0A84FF) to Color(0xFF0057D9),
    Color(0xFF40C8E0) to Color(0xFF0098B8),
    Color(0xFF30D158) to Color(0xFF14A13C),
    Color(0xFF5E5CE6) to Color(0xFF3A38C4),
    Color(0xFF66D4CF) to Color(0xFF2BA8A2),
    Color(0xFFFF453A) to Color(0xFFC9261D),
    Color(0xFF64D2FF) to Color(0xFF1C9AD6),
)

fun hueFor(id: String): Pair<Color, Color> = hues[id.take(8).sumOf { it.code } % hues.size]

fun initials(name: String): String {
    val letters = name.split(" ").filter { it.isNotEmpty() }.take(2).map { it.first().uppercaseChar() }
    return if (letters.isEmpty()) "?" else letters.joinToString("")
}

// A colored circle with their initials (a rounded square for a group), and
// a green dot when they're nearby.
@Composable
fun Avatar(peer: Peer, online: Boolean = false, size: Dp = 48.dp) {
    val (top, bottom) = hueFor(peer.id)
    val shape = if (peer.isGroup) RoundedCornerShape(size * 0.3f) else CircleShape
    Box(Modifier.size(size)) {
        Box(
            Modifier
                .matchParentSize()
                .clip(shape)
                .background(Brush.linearGradient(listOf(top, bottom))),
            contentAlignment = Alignment.Center,
        ) {
            if (peer.isGroup) {
                Icon(Icons.Rounded.Groups, null, tint = Color.White, modifier = Modifier.size(size * 0.5f))
            } else {
                Text(initials(peer.name), color = Color.White, fontWeight = FontWeight.SemiBold, fontSize = (size.value * 0.38f).sp)
            }
        }
        AnimatedVisibility(
            visible = online && !peer.isGroup,
            enter = scaleIn(bouncy()),
            exit = scaleOut(),
            modifier = Modifier.align(Alignment.BottomEnd),
        ) {
            Box(
                Modifier
                    .size(size * 0.3f)
                    .clip(CircleShape)
                    .background(Online)
                    .border(2.5.dp, MaterialTheme.colorScheme.background, CircleShape),
            )
        }
    }
}

// Shrinks a little while pressed, then springs back.
@Composable
fun Modifier.pressScale(source: MutableInteractionSource, pressed: Float = 0.92f): Modifier {
    val isPressed by source.collectIsPressedAsState()
    val scale by animateFloatAsState(if (isPressed) pressed else 1f, bouncy(), label = "press")
    return this.scale(scale)
}

// A soft, slowly drifting wash of the app's colors.
@Composable
fun Backdrop(modifier: Modifier = Modifier) {
    val transition = rememberInfiniteTransition(label = "backdrop")
    val t by transition.animateFloat(0f, (2 * Math.PI).toFloat(), infiniteRepeatable(tween(24_000, easing = LinearEasing)), label = "t")
    val base = MaterialTheme.colorScheme.background
    Canvas(modifier.fillMaxSize()) {
        drawRect(base)
        val w = size.width
        val h = size.height
        fun blob(cx: Float, cy: Float, r: Float, color: Color) {
            drawCircle(Brush.radialGradient(listOf(color, Color.Transparent), Offset(cx, cy), r), r, Offset(cx, cy))
        }
        blob(w * (0.2f + 0.12f * sin(t)), h * (0.18f + 0.06f * cos(t)), w * 0.9f, Sandesh.copy(alpha = 0.32f))
        blob(w * (0.9f + 0.1f * cos(t * 2)), h * (0.45f + 0.08f * sin(t)), w * 0.75f, Color(0xFFFF9F0A).copy(alpha = 0.18f))
        blob(w * (0.3f + 0.15f * cos(t)), h * (0.95f + 0.05f * sin(t * 2)), w * 0.8f, Sandesh.copy(alpha = 0.16f))
    }
}

// Rings spreading out from the middle, like a radar looking for people.
@Composable
fun Ripples(modifier: Modifier = Modifier, color: Color = Sandesh, rings: Int = 3, period: Int = 2400, content: @Composable BoxScope.() -> Unit = {}) {
    val transition = rememberInfiniteTransition(label = "ripples")
    val phase by transition.animateFloat(0f, 1f, infiniteRepeatable(tween(period, easing = LinearEasing)), label = "phase")
    Box(
        modifier.drawBehind {
            val maxRadius = size.minDimension / 2
            for (i in 0 until rings) {
                val p = (phase + i.toFloat() / rings) % 1f
                drawCircle(color.copy(alpha = (1f - p) * 0.35f), radius = maxRadius * (0.35f + 0.65f * p))
            }
        },
        contentAlignment = Alignment.Center,
        content = content,
    )
}

// "LIVE" with a breathing dot.
@Composable
fun LivePill(modifier: Modifier = Modifier, big: Boolean = false) {
    val transition = rememberInfiniteTransition(label = "live")
    val alpha by transition.animateFloat(1f, 0.25f, infiniteRepeatable(tween(800), RepeatMode.Reverse), label = "dot")
    Row(
        modifier
            .clip(RoundedCornerShape(6.dp))
            .background(LiveRed)
            .padding(horizontal = if (big) 9.dp else 6.dp, vertical = if (big) 4.dp else 2.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(
            Modifier
                .size(if (big) 7.dp else 6.dp)
                .graphicsLayer { this.alpha = alpha }
                .clip(CircleShape)
                .background(Color.White),
        )
        Spacer(Modifier.width(5.dp))
        Text("LIVE", color = Color.White, fontWeight = FontWeight.Bold, fontSize = if (big) 13.sp else 11.sp, letterSpacing = 0.5.sp)
    }
}

// A count in a yellow capsule that pops when it changes.
@Composable
fun CountBadge(count: Int, modifier: Modifier = Modifier) {
    AnimatedVisibility(count > 0, modifier = modifier, enter = scaleIn(bouncy()), exit = scaleOut()) {
        val scale by animateFloatAsState(1f, bouncy(), label = "badge")
        Box(
            Modifier
                .scale(scale)
                .clip(CircleShape)
                .background(Sandesh)
                .padding(horizontal = 7.dp, vertical = 2.dp),
            contentAlignment = Alignment.Center,
        ) {
            Text(if (count > 99) "99+" else count.toString(), color = Ink, fontWeight = FontWeight.Bold, fontSize = 12.sp)
        }
    }
}

@Composable
fun timeText(ms: Long): String {
    val context = LocalContext.current
    return remember(ms) {
        if (DateUtils.isToday(ms)) DateFormat.getTimeFormat(context).format(Date(ms))
        else DateUtils.formatDateTime(context, ms, DateUtils.FORMAT_SHOW_DATE or DateUtils.FORMAT_ABBREV_MONTH or DateUtils.FORMAT_NO_YEAR)
    }
}

fun clock(seconds: Long): String {
    val h = seconds / 3600
    val m = seconds % 3600 / 60
    val s = seconds % 60
    return if (h > 0) "%d:%02d:%02d".format(h, m, s) else "%d:%02d".format(m, s)
}
