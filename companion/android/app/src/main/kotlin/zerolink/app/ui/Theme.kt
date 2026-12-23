package zerolink.app.ui

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.Immutable
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp
import zerolink.app.Look
import zerolink.app.R

@Immutable
data class Palette(
    val dark: Boolean, val back: Color, val card: Color, val raised: Color, val line: Color, val text: Color, val dim: Color, val faint: Color,
    val green: Color, val onGreen: Color, val tint: Color, val tintLine: Color,
    val amber: Color, val cyan: Color, val purple: Color, val red: Color, val blue: Color,
)

private val Dark = Palette(
    true, Color(0xFF080A0B), Color(0xFF17181B), Color(0xFF222427), Color(0xFF353A37), Color(0xFFF5F6F2), Color(0xFFA0A5A1), Color(0xFF858B86),
    Color(0xFF20E47C), Color(0xFF04130A), Color(0xFF122A1E), Color(0xFF1D5A38),
    Color(0xFFFFB547), Color(0xFF3FD5E8), Color(0xFFA78BFA), Color(0xFFFF6B6B), Color(0xFF6AA8FF),
)

private val Light = Palette(
    false, Color(0xFFF4F6F4), Color(0xFFFFFFFF), Color(0xFFE9EDEA), Color(0xFFDCE2DD), Color(0xFF101412), Color(0xFF58605A), Color(0xFF6A726C),
    Color(0xFF087A3D), Color(0xFFFFFFFF), Color(0xFFDDF5E7), Color(0xFFA5DDBD),
    Color(0xFF9A5B00), Color(0xFF00738A), Color(0xFF6A45D8), Color(0xFFC62F2F), Color(0xFF2563C9),
)

private val LocalPalette = staticCompositionLocalOf { Dark }

/** The colours in use. */
val c: Palette @Composable get() = LocalPalette.current

val Inter = FontFamily(
    Font(R.font.inter_regular, FontWeight.Normal),
    Font(R.font.inter_medium, FontWeight.Medium),
    Font(R.font.inter_semibold, FontWeight.SemiBold),
    Font(R.font.inter_bold, FontWeight.Bold),
)

@Composable
fun isDark(look: Look) = when (look) {
    Look.System -> isSystemInDarkTheme()
    Look.Dark -> true
    Look.Light -> false
}

@Composable
fun ZeroTheme(dark: Boolean, content: @Composable () -> Unit) {
    val p = if (dark) Dark else Light
    val colors = (if (dark) darkColorScheme() else lightColorScheme()).copy(
        primary = p.green, onPrimary = p.onGreen, background = p.back, onBackground = p.text, surface = p.card, onSurface = p.text,
        surfaceVariant = p.raised, onSurfaceVariant = p.dim, surfaceContainer = p.card, surfaceContainerHigh = p.card, surfaceContainerLow = p.card,
        surfaceContainerHighest = p.raised, outline = p.line, outlineVariant = p.line, error = p.red, secondaryContainer = p.tint, onSecondaryContainer = p.green,
    )
    val base = Typography()
    fun TextStyle.inter() = copy(fontFamily = Inter)
    CompositionLocalProvider(LocalPalette provides p) {
        MaterialTheme(
            colorScheme = colors,
            typography = base.copy(
                bodyLarge = base.bodyLarge.inter().copy(fontSize = 15.sp, letterSpacing = 0.sp),
                bodyMedium = base.bodyMedium.inter().copy(letterSpacing = 0.sp),
                bodySmall = base.bodySmall.inter(),
                titleLarge = base.titleLarge.inter(),
                titleMedium = base.titleMedium.inter(),
                headlineSmall = base.headlineSmall.inter().copy(fontWeight = FontWeight.Bold, fontSize = 20.sp),
                labelLarge = base.labelLarge.inter(),
                labelMedium = base.labelMedium.inter(),
            ),
            content = content,
        )
    }
}
