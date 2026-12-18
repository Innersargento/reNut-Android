package org.renut.android.ui

import androidx.compose.animation.ContentTransform
import androidx.compose.animation.core.tween
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.animation.togetherWith
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.remember
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext

internal val Background = Color(0xFF100A06)
internal val Surface = Color(0xFF1E140C)
internal val Accent = Color(0xFFFF9B45)
internal val Text = Color(0xFFF4F0EB)
internal val Muted = Color(0xFFA8A29C)

/**
 * The move between two pages of one screen: the new page slides in a short way from the side it
 * is "ahead" in (forward = from the right) while the old one slides off and fades.
 */
internal fun pageTransition(forward: Boolean): ContentTransform {
    val travel: (Int) -> Int = { width -> if (forward) width / 5 else -width / 5 }
    return (slideInHorizontally(tween(300)) { travel(it) } + fadeIn(tween(300))) togetherWith
        (slideOutHorizontally(tween(300)) { -travel(it) } + fadeOut(tween(160)))
}

@Composable internal fun RenutTheme(content: @Composable () -> Unit) {
    // Every stringResource below reads this context, so choosing another language re-renders in place.
    val host = LocalContext.current
    val live = LocalConfiguration.current  // read before it is replaced below: this one follows rotation
    val language = Language.code.ifEmpty { Language.OPTIONS[0].code }
    // The context only has to carry the locale for stringResource; it is not rebuilt on rotation.
    val localized = remember(host, language) { Language.derive(host, live, language) }
    // The configuration screens read (orientation, size) is copied fresh from the live one.
    val configuration = Language.configuration(live, language)
    CompositionLocalProvider(
        LocalContext provides localized,
        LocalConfiguration provides configuration
    ) { RenutMaterial(content) }
}

@Composable private fun RenutMaterial(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = darkColorScheme(
            primary = Accent, onPrimary = Background, background = Background,
            surface = Surface, onSurface = Text, onBackground = Text,
            secondary = Accent, secondaryContainer = Color(0xFF4B301F),
            onSecondaryContainer = Accent, surfaceVariant = Surface,
            onSurfaceVariant = Muted, outline = Color(0xFF3E2C1F)
        ), content = content
    )
}
