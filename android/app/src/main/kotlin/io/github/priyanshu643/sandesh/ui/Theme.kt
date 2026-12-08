package io.github.priyanshu643.sandesh.ui

import androidx.compose.animation.core.Spring
import androidx.compose.animation.core.spring
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

val Sandesh = Color(0xFFFFD60A)   // the icon's yellow
val Ink = Color(0xFF1A1B26)
val Online = Color(0xFF34C759)
val Danger = Color(0xFFFF453A)
val LiveRed = Color(0xFFFF3B30)

private val Dark = darkColorScheme(
    primary = Sandesh,
    onPrimary = Ink,
    primaryContainer = Color(0xFF3B3415),
    onPrimaryContainer = Color(0xFFFFE680),
    secondary = Color(0xFFFFC94D),
    onSecondary = Ink,
    secondaryContainer = Color(0xFF3B3415),
    onSecondaryContainer = Color(0xFFFFE680),
    tertiary = Color(0xFF8AB4FF),
    background = Color(0xFF111218),
    onBackground = Color(0xFFE7E7EC),
    surface = Color(0xFF111218),
    onSurface = Color(0xFFE7E7EC),
    surfaceVariant = Color(0xFF262836),
    onSurfaceVariant = Color(0xFFA6A8B6),
    surfaceContainerLowest = Color(0xFF0B0C10),
    surfaceContainerLow = Color(0xFF15161D),
    surfaceContainer = Color(0xFF1A1B24),
    surfaceContainerHigh = Color(0xFF22242F),
    surfaceContainerHighest = Color(0xFF2B2D3A),
    outline = Color(0xFF3D3F4F),
    outlineVariant = Color(0xFF2A2C38),
    error = Danger,
    onError = Color.White,
)

// On light backgrounds yellow text is hard to read, so plain text buttons
// and checkboxes use a deep gold; the yellow fills are set where they're used.
private val Light = lightColorScheme(
    primary = Color(0xFF7A5F00),
    onPrimary = Color.White,
    primaryContainer = Color(0xFFFFF1A6),
    onPrimaryContainer = Color(0xFF3A3000),
    secondary = Color(0xFF8A6D00),
    onSecondary = Color.White,
    secondaryContainer = Color(0xFFFFEB8A),
    onSecondaryContainer = Color(0xFF2A2300),
    tertiary = Color(0xFF2F5BD3),
    background = Color(0xFFFAF9F4),
    onBackground = Ink,
    surface = Color(0xFFFAF9F4),
    onSurface = Ink,
    surfaceVariant = Color(0xFFEDEBE2),
    onSurfaceVariant = Color(0xFF5D5F6C),
    surfaceContainerLowest = Color.White,
    surfaceContainerLow = Color(0xFFF5F4EE),
    surfaceContainer = Color(0xFFF0EEE6),
    surfaceContainerHigh = Color(0xFFEAE8DF),
    surfaceContainerHighest = Color(0xFFE3E1D7),
    outline = Color(0xFFC9C7BC),
    outlineVariant = Color(0xFFE0DED4),
    error = Color(0xFFD70015),
    onError = Color.White,
)

private val Type = Typography().let { t ->
    t.copy(
        headlineLarge = t.headlineLarge.copy(fontWeight = FontWeight.Bold, letterSpacing = (-0.5).sp),
        headlineMedium = t.headlineMedium.copy(fontWeight = FontWeight.Bold, letterSpacing = (-0.3).sp),
        titleLarge = t.titleLarge.copy(fontWeight = FontWeight.Bold),
        titleMedium = t.titleMedium.copy(fontWeight = FontWeight.SemiBold),
        labelLarge = t.labelLarge.copy(fontWeight = FontWeight.SemiBold),
    )
}

private val Corners = Shapes(
    extraSmall = RoundedCornerShape(8.dp),
    small = RoundedCornerShape(12.dp),
    medium = RoundedCornerShape(18.dp),
    large = RoundedCornerShape(24.dp),
    extraLarge = RoundedCornerShape(32.dp),
)

// One spring for everything that moves, so the whole app feels the same.
fun <T> bouncy() = spring<T>(dampingRatio = 0.72f, stiffness = Spring.StiffnessMediumLow)
fun <T> snappy() = spring<T>(dampingRatio = Spring.DampingRatioNoBouncy, stiffness = Spring.StiffnessMedium)

val Mono = TextStyle(fontFamily = androidx.compose.ui.text.font.FontFamily.Monospace)

@Composable
fun SandeshTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = if (isSystemInDarkTheme()) Dark else Light,
        typography = Type,
        shapes = Corners,
        content = content,
    )
}
