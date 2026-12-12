package dev.vthreex.manta.ui

import android.os.Build
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.dynamicDarkColorScheme
import androidx.compose.material3.dynamicLightColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import dev.vthreex.manta.AppSettings
import dev.vthreex.manta.ThemeMode

// Fallback palette (no dynamic colour): the firmware's own menu blue and its lime highlight.
private val Light = lightColorScheme(
    primary = Color(0xFF00658E), onPrimary = Color.White, primaryContainer = Color(0xFFC7E7FF), onPrimaryContainer = Color(0xFF001E2E),
    secondary = Color(0xFF4F6354), secondaryContainer = Color(0xFFD1E8D5), tertiary = Color(0xFF5B6300), tertiaryContainer = Color(0xFFDFEA7A),
    background = Color(0xFFF7F9FC), surface = Color(0xFFF7F9FC), surfaceContainer = Color(0xFFEBEEF2), surfaceContainerHigh = Color(0xFFE5E8EC),
)
private val Dark = darkColorScheme(
    primary = Color(0xFF84CFFF), onPrimary = Color(0xFF00344C), primaryContainer = Color(0xFF004C6C), onPrimaryContainer = Color(0xFFC7E7FF),
    secondary = Color(0xFFB5CCB9), secondaryContainer = Color(0xFF374B3D), tertiary = Color(0xFFC3CE5F), tertiaryContainer = Color(0xFF444B00),
    background = Color(0xFF0F1417), surface = Color(0xFF0F1417), surfaceContainer = Color(0xFF1B2024), surfaceContainerHigh = Color(0xFF252B2E),
)

@Composable
fun MantaTheme(settings: AppSettings, content: @Composable () -> Unit) {
    val dark = when (settings.theme) { ThemeMode.SYSTEM -> isSystemInDarkTheme(); ThemeMode.LIGHT -> false; ThemeMode.DARK -> true }
    val ctx = LocalContext.current
    val scheme = when {
        settings.dynamicColor && Build.VERSION.SDK_INT >= Build.VERSION_CODES.S -> if (dark) dynamicDarkColorScheme(ctx) else dynamicLightColorScheme(ctx)
        dark -> Dark
        else -> Light
    }
    MaterialTheme(colorScheme = scheme, typography = Typography(), content = content)
}
