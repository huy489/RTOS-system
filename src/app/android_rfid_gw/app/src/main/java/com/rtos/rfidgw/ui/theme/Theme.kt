package com.rtos.rfidgw.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

val BgLight = Color(0xFFFAFAFA)
val SurfaceWhite = Color(0xFFFFFFFF)
val TextPrimary = Color(0xFF111827)
val TextSecondary = Color(0xFF6B7280)
val BrandBlue = Color(0xFF2563EB)
val BorderGray = Color(0xFFE5E7EB)
val OnlineGreen = Color(0xFF16A34A)
val OfflineRed = Color(0xFFDC2626)

private val LightColors = lightColorScheme(
    primary = BrandBlue,
    onPrimary = Color.White,
    background = BgLight,
    onBackground = TextPrimary,
    surface = SurfaceWhite,
    onSurface = TextPrimary,
    surfaceVariant = Color(0xFFF3F4F6),
    onSurfaceVariant = TextSecondary,
    outline = BorderGray,
    error = OfflineRed,
)

@Composable
fun RtosRfidTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = LightColors,
        content = content
    )
}
