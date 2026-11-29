package com.burhan.engine.editor

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp

/** Editor palette: near-black chrome so the viewport and colours stay readable. */
val BurhanBackground = Color(0xFF0B0D11)
val BurhanPanel = Color(0xFF151922)
val BurhanPanelAlt = Color(0xFF1C212C)
val BurhanAccent = Color(0xFF4C8DFF)
val BurhanText = Color(0xFFE6EAF2)
val BurhanTextDim = Color(0xFF8B93A7)
val BurhanDivider = Color(0xFF262C38)
val BurhanWarning = Color(0xFFFFB74D)
val BurhanError = Color(0xFFEF5350)
val BurhanSuccess = Color(0xFF66BB6A)

private val EditorColors = darkColorScheme(
    primary = BurhanAccent,
    onPrimary = Color.White,
    secondary = BurhanAccent,
    background = BurhanBackground,
    onBackground = BurhanText,
    surface = BurhanPanel,
    onSurface = BurhanText,
    surfaceVariant = BurhanPanelAlt,
    onSurfaceVariant = BurhanTextDim,
    error = BurhanError
)

private val EditorTypography = Typography(
    bodyLarge = TextStyle(fontFamily = FontFamily.Default, fontSize = 14.sp, color = BurhanText),
    bodyMedium = TextStyle(fontFamily = FontFamily.Default, fontSize = 13.sp, color = BurhanText),
    bodySmall = TextStyle(fontFamily = FontFamily.Monospace, fontSize = 11.sp, color = BurhanTextDim),
    labelSmall = TextStyle(fontFamily = FontFamily.Default, fontSize = 10.sp, letterSpacing = 0.6.sp),
    titleSmall = TextStyle(fontFamily = FontFamily.Default, fontSize = 12.sp, fontWeight = FontWeight.Medium)
)

@Composable
fun BurhanTheme(content: @Composable () -> Unit) {
    // The editor is always dark, regardless of the system setting.
    @Suppress("UNUSED_EXPRESSION")
    isSystemInDarkTheme()
    MaterialTheme(colorScheme = EditorColors, typography = EditorTypography, content = content)
}
