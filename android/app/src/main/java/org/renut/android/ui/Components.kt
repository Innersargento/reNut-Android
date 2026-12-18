package org.renut.android.ui

import android.content.Context
import android.graphics.BitmapFactory
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.ArrowDropDown
import androidx.compose.material.icons.filled.Gamepad
import androidx.compose.material.icons.filled.Keyboard
import androidx.compose.material.icons.filled.Language as LanguageIcon
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.ColorMatrix
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import kotlinx.coroutines.delay
import org.renut.android.R
import org.renut.android.game.Achievements
import org.renut.android.input.ExternalController
import org.renut.android.runtime.RuntimeOptions
import java.io.IOException
import java.text.DateFormat
import java.util.Date

/** The language button: shows the current language and lists the others, each in its own language. */
@Composable internal fun LanguageMenu(modifier: Modifier = Modifier) {
    val context = LocalContext.current
    var open by remember { mutableStateOf(false) }
    val current = Language.OPTIONS.firstOrNull { it.code == Language.code } ?: Language.OPTIONS[0]
    Box(modifier) {
        TextButton(onClick = { open = true }, contentPadding = PaddingValues(horizontal = 10.dp, vertical = 0.dp)) {
            Icon(Icons.Default.LanguageIcon, stringResource(R.string.language_label), tint = Accent, modifier = Modifier.size(20.dp))
            Spacer(Modifier.width(6.dp))
            Text(current.name, color = Text, fontSize = 14.sp)
        }
        DropdownMenu(expanded = open, onDismissRequest = { open = false }) {
            Language.OPTIONS.forEach { option ->
                DropdownMenuItem(
                    text = { Text(option.name) },
                    leadingIcon = { RadioButton(selected = option.code == current.code, onClick = null) },
                    onClick = { open = false; Language.set(context, option.code) })
            }
        }
    }
}

@Composable internal fun Header(eyebrow: String, title: String, subtitle: String) {
    Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
        Text(eyebrow, color = Accent, fontWeight = FontWeight.Bold, fontSize = 12.sp, letterSpacing = 1.sp)
        if (title.isNotEmpty()) Text(title, color = Text, fontWeight = FontWeight.Bold, fontSize = 32.sp)
        Text(subtitle, color = Muted, fontSize = 14.sp)
    }
}

@Composable internal fun SectionTitle(title: String) {
    Text(title, color = Accent, fontWeight = FontWeight.Bold, fontSize = 17.sp)
}

@Composable internal fun Panel(title: String?, content: @Composable ColumnScope.() -> Unit) {
    Card(colors = CardDefaults.cardColors(containerColor = Surface), shape = RoundedCornerShape(20.dp), modifier = Modifier.fillMaxWidth()) {
        Column(Modifier.padding(18.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            if (title != null) Text(title, color = Text, fontWeight = FontWeight.Bold, fontSize = 19.sp)
            content()
        }
    }
}

@Composable internal fun InfoRow(label: String, value: String) {
    Column(verticalArrangement = Arrangement.spacedBy(2.dp)) {
        Text(label, color = Accent, fontSize = 12.sp, fontWeight = FontWeight.Bold)
        Text(value, color = Text, fontSize = 14.sp)
    }
}

@Composable internal fun ToggleRow(label: String, checked: Boolean, enabled: Boolean, onCheckedChange: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
        Text(label, color = Text, modifier = Modifier.weight(1f))
        Switch(checked = checked, enabled = enabled, onCheckedChange = onCheckedChange)
    }
}

@Composable internal fun fpsLabel(fps: Int): String = when (fps) {
    RuntimeOptions.FPS_UNLIMITED -> stringResource(R.string.settings_fps_unlimited)
    RuntimeOptions.FPS_ORIGINAL -> stringResource(R.string.settings_fps_original, fps)
    else -> stringResource(R.string.settings_fps_value, fps)
}

/**
 * The frame-rate bar: 30 (the game's own) up to 240 in steps of 5, and "unlimited" at its end.
 * [onLive] runs on every step while the thumb moves; [onCommit] once, when it lets go.
 */
@Composable internal fun FpsTargetSlider(initial: Int, enabled: Boolean, onLive: (Int) -> Unit, onCommit: (Int) -> Unit) {
    var position by remember { mutableFloatStateOf(RuntimeOptions.sliderFromFps(initial).toFloat()) }
    val fps = RuntimeOptions.fpsFromSlider(Math.round(position))
    Column {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(stringResource(R.string.settings_fps_target), color = Text, modifier = Modifier.weight(1f))
            Text(fpsLabel(fps), color = Accent, fontWeight = FontWeight.Bold)
        }
        Slider(
            value = position,
            onValueChange = { position = it; onLive(RuntimeOptions.fpsFromSlider(Math.round(it))) },
            enabled = enabled,
            valueRange = 0f..RuntimeOptions.SLIDER_UNLIMITED.toFloat(),
            steps = RuntimeOptions.SLIDER_UNLIMITED - 1,
            onValueChangeFinished = { onCommit(RuntimeOptions.fpsFromSlider(Math.round(position))) })
    }
}

/** A dropdown's closed face: small label over the current value, with a caret, in a recessed field. */
@Composable internal fun DropdownField(label: String, value: String, enabled: Boolean, onClick: () -> Unit) {
    Row(
        Modifier.fillMaxWidth()
            .clip(RoundedCornerShape(10.dp))
            .background(Color(0xFF120B06))
            .border(1.dp, Color(0xFF40301F), RoundedCornerShape(10.dp))
            .alpha(if (enabled) 1f else 0.5f)
            .clickable(enabled = enabled, onClick = onClick)
            .padding(start = 14.dp, end = 8.dp, top = 8.dp, bottom = 8.dp),
        verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(label, color = Muted, fontSize = 12.sp)
            Text(value, color = Text, fontSize = 15.sp)
        }
        Icon(Icons.Default.ArrowDropDown, null, tint = Muted, modifier = Modifier.size(28.dp))
    }
}

@Composable internal fun MultiModeSelector(label: String, selected: String, choices: List<String>, onSelect: (String) -> Unit) {
    var expanded by remember { mutableStateOf(false) }
    var local by remember { mutableStateOf(selected) }
    Box {
        DropdownField(label, (if (expanded) local else selected).ifEmpty { stringResource(R.string.common_disabled) }.replace(",", ", "), true) {
            local = selected; expanded = true
        }
        DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
            DropdownMenuItem(text = { Text(stringResource(R.string.common_disabled)) }, leadingIcon = {
                Checkbox(checked = local.isEmpty(), onCheckedChange = null)
            }, onClick = { local = ""; onSelect("") })
            choices.forEach { choice ->
                DropdownMenuItem(text = { Text(choice) }, leadingIcon = {
                    Checkbox(checked = choice in local.split(',').filter { it.isNotEmpty() }, onCheckedChange = null)
                }, onClick = {
                    val values = local.split(',').filter { it.isNotEmpty() }.toMutableSet()
                    if (!values.add(choice)) values.remove(choice)
                    val updated = choices.filter { it in values }.joinToString(",")
                    local = updated
                    onSelect(updated)
                })
            }
        }
    }
}

@Composable internal fun SingleChoiceSelector(label: String, selected: String, choices: List<String>, enabled: Boolean = true, modifier: Modifier = Modifier, onSelect: (String) -> Unit) {
    var expanded by remember { mutableStateOf(false) }
    Box(modifier) {
        DropdownField(label, selected, enabled) { expanded = true }
        DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
            choices.forEach { choice ->
                DropdownMenuItem(text = { Text(choice) }, onClick = { expanded = false; onSelect(choice) })
            }
        }
    }
}

@Composable internal fun GameLanguageSelector(activity: ComponentActivity, enabled: Boolean = true) {
    val context = LocalContext.current
    var available by remember(activity) { mutableStateOf(RuntimeOptions.availableGameLanguages(activity)) }
    val languages = remember(available) { available.associateBy { it.label } }
    var selected by remember(activity) { mutableStateOf(RuntimeOptions.gameLanguage(activity)) }
    // Refresh on resume in case a different ROM was imported.
    DisposableEffect(activity) {
        val observer = LifecycleEventObserver { _, event ->
            if (event == Lifecycle.Event.ON_RESUME) {
                available = RuntimeOptions.availableGameLanguages(activity)
                selected = RuntimeOptions.gameLanguage(activity)
            }
        }
        activity.lifecycle.addObserver(observer)
        onDispose { activity.lifecycle.removeObserver(observer) }
    }
    val label = stringResource(R.string.game_language_label)
    SingleChoiceSelector(label, selected.label, languages.keys.toList(), enabled) { choice ->
        val language = languages.getValue(choice)
        try {
            RuntimeOptions.setGameLanguage(activity, language)
            selected = language
        } catch (e: IOException) {
            Toast.makeText(context, context.getString(R.string.toml_save_failed, e.message), Toast.LENGTH_SHORT).show()
        }
    }
    Text(stringResource(R.string.game_language_hint), color = Muted, fontSize = 12.sp)
}

@Composable internal fun ActionButton(label: String, enabled: Boolean, outlined: Boolean = false, onClick: () -> Unit) {
    if (outlined) OutlinedButton(onClick, Modifier.fillMaxWidth(), enabled = enabled, shape = RoundedCornerShape(12.dp)) { Text(label) }
    else Button(onClick, Modifier.fillMaxWidth(), enabled = enabled, shape = RoundedCornerShape(12.dp)) { Text(label) }
}

@Composable internal fun AchievementRow(item: Achievements.Item, compact: Boolean = false) {
    val unlocked = item.unlocked()
    val icon = remember(item.icon) { item.icon?.let { runCatching { BitmapFactory.decodeFile(it.path)?.asImageBitmap() }.getOrNull() } }
    val gray = remember { ColorFilter.colorMatrix(ColorMatrix().apply { setToSaturation(0f) }) }
    val pad = if (compact) 10.dp else 14.dp
    Card(colors = CardDefaults.cardColors(containerColor = if (compact) Color(0xFF2A1C11) else Surface),
        shape = RoundedCornerShape(if (compact) 12.dp else 16.dp), modifier = Modifier.fillMaxWidth()) {
        Row(Modifier.padding(pad), horizontalArrangement = Arrangement.spacedBy(pad), verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.size(if (compact) 42.dp else 56.dp).clip(RoundedCornerShape(if (compact) 9.dp else 12.dp))
                .background(Color(0xFF38271A)).alpha(if (unlocked) 1f else 0.45f)) {
                if (icon != null) Image(icon, null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop, colorFilter = if (unlocked) null else gray)
            }
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
                Text(item.label, color = if (unlocked) Text else Muted, fontWeight = FontWeight.Bold, fontSize = if (compact) 14.sp else 16.sp)
                Text(item.shownDescription(), color = Muted, fontSize = if (compact) 12.sp else 13.sp)
                if (unlocked) Text(
                    stringResource(R.string.ach_unlocked_on, DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT,
                        Language.locale(LocalContext.current)).format(Date(item.unlockedAt))),
                    color = Accent, fontSize = if (compact) 11.sp else 12.sp)
            }
            if (item.gamerscore > 0) Text("${item.gamerscore} G", color = if (unlocked) Accent else Muted,
                fontWeight = FontWeight.Bold, fontSize = if (compact) 13.sp else 14.sp)
        }
    }
}

/**
 * The connected gamepads, each with the player it plays as. Shared by the controller screen and the
 * game's sidebar; [onChanged] runs after a choice has been saved so a running game picks it up now.
 * The touch screen is not listed: it always belongs to the first player.
 */
@Composable internal fun PlayersPanel(context: Context, onChanged: () -> Unit) {
    var tick by remember { mutableIntStateOf(0) }
    // Plugging a pad in or out is not announced to Compose; look again every now and then.
    LaunchedEffect(Unit) { while (true) { delay(700); tick++ } }
    val pads = remember(tick) { ExternalController.pads(context) }
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        if (pads.isEmpty()) Text(stringResource(R.string.ctrl_players_none), color = Muted, fontSize = 13.sp)
        pads.forEach { pad ->
            PadRow(pad) { role ->
                ExternalController.setRole(context, pad.key, role)
                tick++
                onChanged()
            }
        }
        var rumble by remember { mutableStateOf(ExternalController.rumbleEnabled(context)) }
        ToggleRow(stringResource(R.string.ctrl_rumble), rumble, true) {
            rumble = it
            ExternalController.setRumbleEnabled(context, it)
            onChanged()
        }
        Text(stringResource(R.string.ctrl_rumble_note), color = Muted, fontSize = 12.sp)
        val twoPlayers = pads.any { it.role == ExternalController.PLAYER_TWO }
        if (twoPlayers) Text(stringResource(R.string.ctrl_players_two_active), color = Accent, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
        else if (pads.isNotEmpty()) Text(stringResource(R.string.ctrl_players_hint_one), color = Muted, fontSize = 13.sp)
        Text(stringResource(R.string.ctrl_players_touch), color = Muted, fontSize = 12.sp)
    }
}

@Composable private fun PadRow(pad: ExternalController.Pad, onRole: (Int) -> Unit) {
    Column(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp)).background(Color(0xFF2A1C11)).padding(12.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        Row(horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(if (pad.keyboardMouse()) Icons.Default.Keyboard else Icons.Default.Gamepad, null,
                tint = if (pad.role >= 0) Accent else Muted, modifier = Modifier.size(24.dp))
            Column(Modifier.weight(1f)) {
                Text(pad.name, color = Text, fontWeight = FontWeight.SemiBold, fontSize = 15.sp,
                    maxLines = 1, overflow = TextOverflow.Ellipsis)
                if (pad.detail.isNotEmpty()) Text(pad.detail, color = Muted, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
            }
        }
        if (pad.keyboardMouse() && pad.role >= 0) Text(stringResource(R.string.kbm_capture_hint), color = Muted, fontSize = 12.sp)
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            listOf(
                ExternalController.PLAYER_ONE to R.string.ctrl_player_one,
                ExternalController.PLAYER_TWO to R.string.ctrl_player_two,
                ExternalController.NOT_USED to R.string.ctrl_player_off
            ).forEach { (role, label) ->
                FilterChip(selected = pad.role == role, onClick = { onRole(role) }, label = { Text(stringResource(label), fontSize = 13.sp) })
            }
        }
    }
}
