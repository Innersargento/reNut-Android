package org.renut.android.ui

import androidx.compose.animation.AnimatedContent
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.CheckCircle
import androidx.compose.material.icons.filled.Warning
import androidx.compose.material3.Icon
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.Text
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import org.renut.android.R
import org.renut.android.WelcomeActivity

/** What the first-run screens show; WelcomeActivity (Java) writes it, Compose observes it. */
class WelcomeModel {
    companion object {
        const val INTRO = 0
        const val NOTICE = 1
        const val INSTALL = 2
        const val DONE = 3
        const val FAILED = 4
    }
    var step by mutableIntStateOf(INTRO)
    var message by mutableStateOf("")
    /** 0..1 while installing; negative when the size is not known (indeterminate bar). */
    var fraction by mutableFloatStateOf(0f)
    var error by mutableStateOf("")
    /** True when the full ISO is being installed, false for the XEX alone. */
    var wholeDisc by mutableStateOf(true)
}

/** Content scrolls in the middle; the step's actions stay on the bottom edge of the screen. */
@Composable internal fun WelcomeScreen(activity: WelcomeActivity, model: WelcomeModel) {
    Box(Modifier.fillMaxSize().background(Background)) {
        AnimatedContent(
            targetState = model.step, label = "welcome-step",
            modifier = Modifier.fillMaxSize(),
            transitionSpec = { pageTransition(targetState > initialState) }
        ) { step ->
            // `step` (not model.step) so a leaving page keeps its own content and buttons while it fades out.
            Column(Modifier.fillMaxSize().systemBarsPadding()) {
                Box(Modifier.weight(1f).fillMaxWidth(), contentAlignment = Alignment.Center) {
                    Column(
                        Modifier.widthIn(max = 560.dp).verticalScroll(rememberScrollState()).padding(24.dp),
                        verticalArrangement = Arrangement.spacedBy(20.dp)
                    ) {
                        when (step) {
                            WelcomeModel.INTRO -> WelcomeIntro()
                            WelcomeModel.NOTICE -> WelcomeNotice()
                            WelcomeModel.INSTALL -> WelcomeInstall(model)
                            WelcomeModel.DONE -> WelcomeDone(model)
                            else -> WelcomeFailed(model)
                        }
                    }
                }
                Column(
                    Modifier.align(Alignment.CenterHorizontally).widthIn(max = 560.dp).fillMaxWidth()
                        .padding(start = 24.dp, end = 24.dp, bottom = 20.dp, top = 8.dp),
                    verticalArrangement = Arrangement.spacedBy(12.dp)
                ) { WelcomeActions(activity, step) }
            }
        }
        // Top right, above every step and outside the page animation.
        LanguageMenu(Modifier.align(Alignment.TopEnd).systemBarsPadding().padding(8.dp))
    }
}

@Composable private fun ColumnScope.WelcomeActions(activity: WelcomeActivity, step: Int) {
    when (step) {
        WelcomeModel.INTRO -> ActionButton(stringResource(R.string.welcome_continue), true) { activity.uiContinueFromIntro() }
        WelcomeModel.NOTICE -> {
            ActionButton(stringResource(R.string.btn_import_iso), true) { activity.uiPick(true) }
            ActionButton(stringResource(R.string.btn_import_xex), true, outlined = true) { activity.uiPick(false) }
        }
        WelcomeModel.INSTALL -> ActionButton(stringResource(R.string.common_cancel), true, outlined = true) { activity.uiCancelInstall() }
        WelcomeModel.DONE -> ActionButton(stringResource(R.string.btn_start), true) { activity.uiFinish() }
        else -> ActionButton(stringResource(R.string.btn_retry), true) { activity.uiBackToNotice() }
    }
}

@Composable private fun ColumnScope.WelcomeIntro() {
    Header(stringResource(R.string.welcome_intro_eyebrow), stringResource(R.string.welcome_intro_title), stringResource(R.string.welcome_intro_subtitle))
    Panel(null) {
        Text(stringResource(R.string.welcome_intro_body1),
            color = Text, fontSize = 15.sp)
        Text(stringResource(R.string.welcome_intro_body2),
            color = Muted, fontSize = 14.sp)
    }
}

@Composable private fun ColumnScope.WelcomeNotice() {
    Header(stringResource(R.string.notice_eyebrow), stringResource(R.string.notice_title), stringResource(R.string.notice_subtitle))
    Panel(null) {
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.Top) {
            Icon(Icons.Default.Warning, null, tint = Accent, modifier = Modifier.size(24.dp))
            Text(stringResource(R.string.notice_legal), color = Text, fontSize = 15.sp)
        }
        InfoRow(stringResource(R.string.notice_iso_title), stringResource(R.string.notice_iso_body))
        InfoRow(stringResource(R.string.notice_xex_title), stringResource(R.string.notice_xex_body))
        Text(stringResource(R.string.notice_time), color = Muted, fontSize = 13.sp)
    }
}

@Composable private fun ColumnScope.WelcomeInstall(model: WelcomeModel) {
    Header(stringResource(R.string.install_eyebrow), stringResource(R.string.install_title),
        if (model.wholeDisc) stringResource(R.string.install_sub_disc) else stringResource(R.string.install_sub_xex))
    Panel(null) {
        Text(model.message, color = Text, fontSize = 15.sp)
        if (model.fraction < 0f) LinearProgressIndicator(
            modifier = Modifier.fillMaxWidth().height(8.dp).clip(RoundedCornerShape(4.dp)),
            color = Accent, trackColor = Color(0xFF3E2C1F))
        else LinearProgressIndicator(
            progress = { model.fraction.coerceIn(0f, 1f) },
            modifier = Modifier.fillMaxWidth().height(8.dp).clip(RoundedCornerShape(4.dp)),
            color = Accent, trackColor = Color(0xFF3E2C1F))
        if (model.fraction >= 0f) Text("${(model.fraction.coerceIn(0f, 1f) * 100).toInt()}%", color = Accent, fontWeight = FontWeight.Bold)
        Text(stringResource(R.string.install_dont_close), color = Muted, fontSize = 13.sp)
    }
}

@Composable private fun ColumnScope.WelcomeDone(model: WelcomeModel) {
    Header(stringResource(R.string.done_eyebrow), stringResource(R.string.done_title), stringResource(R.string.done_subtitle))
    Panel(null) {
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(Icons.Default.CheckCircle, null, tint = Accent, modifier = Modifier.size(32.dp))
            Text(
                if (model.wholeDisc) stringResource(R.string.done_body_disc)
                else stringResource(R.string.done_body_xex),
                color = Text, fontSize = 15.sp)
        }
    }
}

@Composable private fun ColumnScope.WelcomeFailed(model: WelcomeModel) {
    Header(stringResource(R.string.fail_eyebrow), stringResource(R.string.fail_title), stringResource(R.string.fail_subtitle))
    Panel(null) {
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.Top) {
            Icon(Icons.Default.Warning, null, tint = Accent, modifier = Modifier.size(24.dp))
            Text(model.error.ifEmpty { stringResource(R.string.fail_unknown) }, color = Text, fontSize = 15.sp)
        }
    }
}
