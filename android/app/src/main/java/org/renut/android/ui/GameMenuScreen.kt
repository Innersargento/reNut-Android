package org.renut.android.ui

import android.content.Context
import android.view.SurfaceView
import android.view.View
import androidx.compose.animation.AnimatedContent
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.automirrored.filled.ExitToApp
import androidx.compose.material.icons.automirrored.filled.KeyboardArrowRight
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.EmojiEvents
import androidx.compose.material.icons.filled.Gamepad
import androidx.compose.material.icons.filled.LightMode
import androidx.compose.material.icons.filled.Memory
import androidx.compose.material.icons.filled.Menu
import androidx.compose.material.icons.filled.Palette
import androidx.compose.material.icons.filled.Pause
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Speed
import androidx.compose.material.icons.filled.SportsEsports
import androidx.compose.material.icons.filled.Storage
import androidx.compose.material.icons.filled.Sync
import androidx.compose.material.icons.filled.Thermostat
import androidx.compose.material.icons.filled.Tune
import androidx.compose.material.icons.filled.Visibility
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.scale
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.withContext
import org.renut.android.R
import org.renut.android.RuntimeActivity
import org.renut.android.game.Achievements
import org.renut.android.input.ExternalController
import org.renut.android.runtime.RuntimeOptions

/**
 * The in-game sidebar. The view stays on screen for the whole game and only draws what is
 * open (the sidebar, or the paused chip), so touches elsewhere reach the game.
 * RuntimeActivity (Java) drives it; Compose observes the state below.
 */
class GameMenu internal constructor(private val activity: RuntimeActivity) {
    internal enum class Page { Main, Achievements, Controllers, Graphics, Hud }

    var isOpen by mutableStateOf(false); private set
    var isPaused by mutableStateOf(false); private set
    internal var page by mutableStateOf(Page.Main)

    val view: View = ComposeView(activity).apply {
        setContent { RenutTheme { GameMenuScreen(activity, this@GameMenu) } }
    }

    fun open() { page = Page.Main; isOpen = true }
    fun close() { isOpen = false }

    /** Back inside the sidebar: from a sub-page to the list, then closes. True if it was open. */
    fun back(): Boolean {
        if (!isOpen) return false
        if (page != Page.Main) page = Page.Main else close()
        return true
    }

    /** Asks the game to stop (or go on); the state only changes if the game took it. */
    fun requestPaused(paused: Boolean) {
        if (activity.uiSetGamePaused(paused)) isPaused = paused
    }
}

private val SidebarWidth = 360.dp

@Composable internal fun GameMenuScreen(activity: RuntimeActivity, menu: GameMenu) {
    val noRipple = remember { MutableInteractionSource() }
    Box(Modifier.fillMaxSize()) {
        // Closed: only the paused chip sits over the game when paused.
        if (!menu.isOpen && menu.isPaused) {
            PausedChip(menu, Modifier.align(Alignment.TopCenter))
        }
        AnimatedVisibility(visible = menu.isOpen, enter = fadeIn(), exit = fadeOut()) {
            Box(Modifier.fillMaxSize().background(Color(0x99000000))
                .clickable(interactionSource = noRipple, indication = null) { menu.close() })
        }
        AnimatedVisibility(
            visible = menu.isOpen, modifier = Modifier.align(Alignment.CenterStart),
            enter = slideInHorizontally { -it }, exit = slideOutHorizontally { -it }
        ) {
            // Flush with the left edge and as tall as the screen; the camera cutout only
            // pushes the content in, the panel itself still reaches the edge.
            Sidebar(activity, menu, Modifier.fillMaxHeight().width(SidebarWidth + cutoutStart())
                .background(Color(0xF21E140C))
                // The sidebar swallows taps on its empty areas so they do not reach the scrim.
                .clickable(interactionSource = noRipple, indication = null) { }
                .windowInsetsPadding(WindowInsets.displayCutout))
        }
    }
}

/** Width of the camera cutout on the left edge, so the panel keeps its width past it. */
@Composable private fun cutoutStart(): androidx.compose.ui.unit.Dp =
    WindowInsets.displayCutout.asPaddingValues().calculateLeftPadding(androidx.compose.ui.unit.LayoutDirection.Ltr)

@Composable private fun PausedChip(menu: GameMenu, modifier: Modifier) {
    Row(
        modifier.clip(RoundedCornerShape(bottomStart = 18.dp, bottomEnd = 18.dp)).background(Color(0xE61E140C))
            .padding(horizontal = 14.dp, vertical = 6.dp),
        horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically
    ) {
        Icon(Icons.Default.Pause, null, tint = Accent, modifier = Modifier.size(18.dp))
        Text(stringResource(R.string.menu_paused), color = Text, fontWeight = FontWeight.SemiBold, fontSize = 14.sp)
        Button(onClick = { menu.requestPaused(false) }, contentPadding = PaddingValues(horizontal = 12.dp, vertical = 0.dp),
            modifier = Modifier.height(32.dp), shape = RoundedCornerShape(10.dp)) {
            Icon(Icons.Default.PlayArrow, null, modifier = Modifier.size(18.dp))
            Spacer(Modifier.width(4.dp))
            Text(stringResource(R.string.menu_resume), fontSize = 13.sp)
        }
        IconButton(onClick = { menu.open() }, modifier = Modifier.size(32.dp)) {
            Icon(Icons.Default.Menu, stringResource(R.string.menu_open), tint = Muted, modifier = Modifier.size(20.dp))
        }
    }
}

@Composable private fun Sidebar(activity: RuntimeActivity, menu: GameMenu, modifier: Modifier) {
    Box(modifier.padding(horizontal = 14.dp, vertical = 8.dp)) {
        AnimatedContent(
            targetState = menu.page, label = "sidebar-page", modifier = Modifier.fillMaxSize(),
            transitionSpec = { pageTransition(targetState.ordinal > initialState.ordinal) }
        ) { shown ->
            Column(Modifier.fillMaxSize(), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                when (shown) {
                    GameMenu.Page.Main -> SidebarMain(activity, menu)
                    GameMenu.Page.Achievements -> SidebarAchievements(activity, menu)
                    GameMenu.Page.Controllers -> SidebarControllers(activity, menu)
                    GameMenu.Page.Graphics -> SidebarGraphics(activity, menu)
                    GameMenu.Page.Hud -> SidebarHud(activity, menu)
                }
            }
        }
    }
}

@Composable private fun ColumnScope.SidebarMain(activity: RuntimeActivity, menu: GameMenu) {
    // The summary line is read from the files the runtime keeps, off the main thread.
    val snapshot by produceState<Achievements.Snapshot?>(null) {
        value = withContext(Dispatchers.IO) { Achievements.load(activity.filesDir) }
    }
    val summary = snapshot?.let { stringResource(R.string.menu_ach_summary, it.unlocked.size, it.count(), it.earnedGamerscore) }
    var controlsVisible by remember { mutableStateOf(activity.uiGameControlsVisible()) }
    Row(verticalAlignment = Alignment.CenterVertically) {
        Column(Modifier.weight(1f)) {
            Text(stringResource(R.string.menu_eyebrow), color = Accent, fontWeight = FontWeight.Bold, fontSize = 11.sp, letterSpacing = 1.sp)
            Text(stringResource(R.string.menu_title), color = Text, fontWeight = FontWeight.Bold, fontSize = 20.sp)
        }
        IconButton(onClick = { menu.close() }, modifier = Modifier.size(40.dp)) { Icon(Icons.Default.Close, stringResource(R.string.menu_close), tint = Muted) }
    }
    Column(Modifier.weight(1f).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        SidebarItem(Icons.Default.PlayArrow, stringResource(R.string.menu_continue), highlighted = true) { menu.close() }
        if (menu.isPaused) SidebarItem(Icons.Default.PlayArrow, stringResource(R.string.menu_resume_game), stringResource(R.string.menu_paused_hint)) {
            menu.requestPaused(false); menu.close()
        } else SidebarItem(Icons.Default.Pause, stringResource(R.string.menu_pause_game), stringResource(R.string.menu_pause_hint)) {
            menu.requestPaused(true); menu.close()
        }
        SidebarItem(Icons.Default.EmojiEvents, stringResource(R.string.nav_achievements), summary ?: stringResource(R.string.menu_ach_hint), chevron = true) {
            menu.page = GameMenu.Page.Achievements
        }
        SidebarItem(Icons.Default.Gamepad, stringResource(R.string.menu_controllers), padSummary(activity), chevron = true) {
            menu.page = GameMenu.Page.Controllers
        }
        SidebarItem(Icons.Default.Palette, stringResource(R.string.menu_graphics), stringResource(R.string.menu_graphics_hint), chevron = true) {
            menu.page = GameMenu.Page.Graphics
        }
        SidebarToggle(Icons.Default.SportsEsports, stringResource(R.string.menu_onscreen_controls), controlsVisible) {
            controlsVisible = it
            activity.uiSetGameControlsVisible(it)
        }
        SidebarItem(Icons.Default.Visibility, stringResource(R.string.menu_hud), stringResource(R.string.menu_hud_hint), chevron = true) {
            menu.page = GameMenu.Page.Hud
        }
        SidebarFpsTarget(activity)
        SidebarItem(Icons.Default.Tune, stringResource(R.string.layouts_manage)) {
            menu.close()
            activity.uiOpenLayoutEditor()
        }
        SidebarItem(Icons.AutoMirrored.Filled.ExitToApp, stringResource(R.string.menu_exit)) { activity.finish() }
    }
}

@Composable private fun ColumnScope.SidebarAchievements(activity: RuntimeActivity, menu: GameMenu) {
    // The game keeps writing these while it runs; the stamp is cheap, the load only follows a change.
    var tick by remember { mutableIntStateOf(0) }
    LaunchedEffect(Unit) { while (true) { delay(1000); tick++ } }
    @Suppress("UNUSED_VARIABLE") val update = tick
    val stamp = Achievements.stamp(activity.filesDir)
    val loaded = remember { mutableStateOf(false) }
    val snapshot by produceState<Achievements.Snapshot?>(null, stamp) {
        value = withContext(Dispatchers.IO) { Achievements.load(activity.filesDir) }
        loaded.value = true
    }
    val data = snapshot
    Row(verticalAlignment = Alignment.CenterVertically) {
        IconButton(onClick = { menu.page = GameMenu.Page.Main }) {
            Icon(Icons.AutoMirrored.Filled.ArrowBack, stringResource(R.string.menu_back), tint = Text)
        }
        Text(stringResource(R.string.nav_achievements), Modifier.weight(1f), color = Text, fontWeight = FontWeight.Bold, fontSize = 22.sp)
        IconButton(onClick = { menu.close() }) { Icon(Icons.Default.Close, stringResource(R.string.menu_close), tint = Muted) }
    }
    if (data == null) {
        if (loaded.value) Text(
            stringResource(R.string.menu_ach_none),
            color = Muted, fontSize = 13.sp, modifier = Modifier.padding(horizontal = 4.dp))
        return
    }
    LazyColumn(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        item {
            Column(Modifier.padding(horizontal = 4.dp, vertical = 4.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                Row {
                    Text(stringResource(R.string.ach_unlocked_count, data.unlocked.size, data.count()), Modifier.weight(1f), color = Text,
                        fontWeight = FontWeight.SemiBold, fontSize = 14.sp)
                    Text(stringResource(R.string.ach_gamerscore, data.earnedGamerscore, data.gamerscore), color = Accent, fontWeight = FontWeight.Bold, fontSize = 13.sp)
                }
                LinearProgressIndicator(
                    progress = { if (data.count() == 0) 0f else data.unlocked.size / data.count().toFloat() },
                    modifier = Modifier.fillMaxWidth().height(6.dp).clip(RoundedCornerShape(3.dp)),
                    color = Accent, trackColor = Color(0xFF3E2C1F))
            }
        }
        if (data.unlocked.isNotEmpty()) {
            item { Text(stringResource(R.string.ach_section_unlocked), color = Accent, fontWeight = FontWeight.Bold, fontSize = 14.sp) }
            items(data.unlocked, key = { it.id }) { AchievementRow(it, compact = true) }
        }
        if (data.locked.isNotEmpty()) {
            item { Text(stringResource(R.string.ach_section_locked), color = Accent, fontWeight = FontWeight.Bold, fontSize = 14.sp) }
            items(data.locked, key = { it.id }) { AchievementRow(it, compact = true) }
        }
    }
}

/** The sidebar's page of connected controllers, one row each with the player it plays as. */
@Composable private fun ColumnScope.SidebarControllers(activity: RuntimeActivity, menu: GameMenu) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        IconButton(onClick = { menu.page = GameMenu.Page.Main }) {
            Icon(Icons.AutoMirrored.Filled.ArrowBack, stringResource(R.string.menu_back), tint = Text)
        }
        Text(stringResource(R.string.menu_controllers), Modifier.weight(1f), color = Text, fontWeight = FontWeight.Bold, fontSize = 22.sp)
        IconButton(onClick = { menu.close() }) { Icon(Icons.Default.Close, stringResource(R.string.menu_close), tint = Muted) }
    }
    Column(Modifier.weight(1f).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        PlayersPanel(activity) { activity.uiControllersChanged() }
    }
}

/** The HUD page lets the player toggle each overlay readout. */
@Composable private fun ColumnScope.SidebarHud(activity: RuntimeActivity, menu: GameMenu) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        IconButton(onClick = { menu.page = GameMenu.Page.Main }) {
            Icon(Icons.AutoMirrored.Filled.ArrowBack, stringResource(R.string.menu_back), tint = Text)
        }
        Text(stringResource(R.string.menu_hud), Modifier.weight(1f), color = Text, fontWeight = FontWeight.Bold, fontSize = 22.sp)
        IconButton(onClick = { menu.close() }) { Icon(Icons.Default.Close, stringResource(R.string.menu_close), tint = Muted) }
    }
    val flags = remember {
        mutableStateMapOf<String, Boolean>().apply {
            for (key in listOf("fps", "frametime", "driver", "memory", "temp")) put(key, activity.uiHudFlag(key))
        }
    }
    @Composable fun flag(key: String, icon: ImageVector, title: Int) {
        SidebarToggle(icon, stringResource(title), flags[key] == true) {
            flags[key] = it
            activity.uiSetHudFlag(key, it)
        }
    }
    Column(Modifier.weight(1f).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        flag("fps", Icons.Default.Visibility, R.string.settings_fps)
        flag("frametime", Icons.Default.Speed, R.string.hud_frametime)
        flag("driver", Icons.Default.Memory, R.string.hud_driver)
        flag("memory", Icons.Default.Storage, R.string.hud_memory)
        flag("temp", Icons.Default.Thermostat, R.string.settings_temp)
    }
}

@Composable private fun ColumnScope.SidebarGraphics(activity: RuntimeActivity, menu: GameMenu) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        IconButton(onClick = { menu.page = GameMenu.Page.Main }) {
            Icon(Icons.AutoMirrored.Filled.ArrowBack, stringResource(R.string.menu_back), tint = Text)
        }
        Text(stringResource(R.string.menu_graphics), Modifier.weight(1f), color = Text, fontWeight = FontWeight.Bold, fontSize = 22.sp)
        IconButton(onClick = { menu.close() }) { Icon(Icons.Default.Close, stringResource(R.string.menu_close), tint = Muted) }
    }
    fun level(key: String) = (activity.uiGraphicsOption(key, "0").toIntOrNull() ?: 0).coerceIn(0, 2)
    var vsyncOn by remember { mutableStateOf(activity.uiVsync()) }
    var noShadows by remember { mutableStateOf(activity.uiGraphicsOption("renut_plume_no_shadows", "false") == "true") }
    var noBloom by remember { mutableStateOf(activity.uiGraphicsOption(RuntimeOptions.NO_BLOOM, "false") == "true") }
    var textureQuality by remember { mutableStateOf(level(RuntimeOptions.TEXTURE_QUALITY)) }
    var resolution by remember {
        mutableStateOf(RuntimeOptions.resolutionIndex(activity.uiGraphicsOption(RuntimeOptions.INTERNAL_RESOLUTION, "0")))
    }
    var upscaler by remember {
        mutableStateOf(RuntimeOptions.upscalerIndex(activity.uiGraphicsOption(RuntimeOptions.UPSCALER, "0")))
    }
    var msaa by remember { mutableStateOf(level(RuntimeOptions.MSAA)) }
    var shadowQuality by remember { mutableStateOf(level(RuntimeOptions.SHADOW_QUALITY)) }
    var aniso by remember {
        mutableStateOf(RuntimeOptions.anisoLevel(activity.uiGraphicsOption(RuntimeOptions.ANISO, "4")))
    }
    var fov by remember {
        mutableStateOf(RuntimeOptions.FIELDS_OF_VIEW.indexOf(activity.uiGraphicsOption(RuntimeOptions.FIELD_OF_VIEW, "100")).coerceAtLeast(0))
    }
    var lod by remember {
        mutableStateOf(RuntimeOptions.LOD_DISTANCES.indexOf(activity.uiGraphicsOption(RuntimeOptions.LOD_DISTANCE, "1x")).let { if (it < 0) 1 else it })
    }
    var grass by remember {
        mutableStateOf(RuntimeOptions.GRASS_DISTANCES.indexOf(activity.uiGraphicsOption(RuntimeOptions.GRASS_DISTANCE, "1x")).let { if (it < 0) 2 else it })
    }
    var reflections by remember {
        mutableStateOf(RuntimeOptions.REFLECTION_LEVELS.indexOf(activity.uiGraphicsOption(RuntimeOptions.REFLECTIONS, "Game")).let { if (it < 0) 2 else it })
    }
    Column(Modifier.weight(1f).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        SidebarToggle(Icons.Default.Sync, stringResource(R.string.settings_vsync), vsyncOn) {
            vsyncOn = it
            activity.uiSetVsync(it)
        }
        SidebarChoiceText(stringResource(R.string.settings_field_of_view), fov,
            RuntimeOptions.FIELDS_OF_VIEW.map { RuntimeOptions.fieldOfViewLabel(activity, it) }) {
            fov = it
            activity.uiSetGraphicsOption(RuntimeOptions.FIELD_OF_VIEW, RuntimeOptions.FIELDS_OF_VIEW[it])
        }
        SidebarChoiceText(stringResource(R.string.settings_lod_distance), lod,
            RuntimeOptions.LOD_DISTANCES.map { RuntimeOptions.distanceLabel(activity, it) }) {
            lod = it
            activity.uiSetGraphicsOption(RuntimeOptions.LOD_DISTANCE, RuntimeOptions.LOD_DISTANCES[it])
        }
        SidebarChoiceText(stringResource(R.string.settings_grass_distance), grass,
            RuntimeOptions.GRASS_DISTANCES.map { RuntimeOptions.distanceLabel(activity, it) }) {
            grass = it
            activity.uiSetGraphicsOption(RuntimeOptions.GRASS_DISTANCE, RuntimeOptions.GRASS_DISTANCES[it])
        }
        SidebarChoiceText(stringResource(R.string.settings_reflections), reflections,
            RuntimeOptions.REFLECTION_LEVELS.map { RuntimeOptions.reflectionLabel(activity, it) }) {
            reflections = it
            activity.uiSetGraphicsOption(RuntimeOptions.REFLECTIONS, RuntimeOptions.REFLECTION_LEVELS[it])
        }
        SidebarChoice(stringResource(R.string.settings_internal_resolution), resolution,
            RuntimeOptions.RESOLUTION_LABELS.toList()) {
            resolution = it
            activity.uiSetGraphicsOption(RuntimeOptions.INTERNAL_RESOLUTION, RuntimeOptions.RESOLUTION_VALUES[it])
        }
        SidebarChoice(stringResource(R.string.settings_upscaler), upscaler,
            listOf(R.string.upscaler_off, R.string.upscaler_performance, R.string.upscaler_balanced, R.string.upscaler_quality)) {
            upscaler = it
            activity.uiSetGraphicsOption(RuntimeOptions.UPSCALER, RuntimeOptions.UPSCALER_VALUES[it])
        }
        SidebarChoice(stringResource(R.string.settings_msaa), msaa,
            listOf(R.string.msaa_off, R.string.msaa_2x, R.string.msaa_4x)) {
            msaa = it
            activity.uiSetGraphicsOption(RuntimeOptions.MSAA, it.toString())
        }
        SidebarChoice(stringResource(R.string.settings_texture_quality), textureQuality,
            listOf(R.string.texture_quality_full, R.string.texture_quality_half, R.string.texture_quality_quarter)) {
            textureQuality = it
            activity.uiSetGraphicsOption(RuntimeOptions.TEXTURE_QUALITY, it.toString())
        }
        SidebarChoice(stringResource(R.string.settings_aniso), aniso,
            listOf(R.string.aniso_off, R.string.aniso_2x, R.string.aniso_4x, R.string.aniso_8x, R.string.aniso_16x)) {
            aniso = it
            activity.uiSetGraphicsOption(RuntimeOptions.ANISO, RuntimeOptions.ANISO_VALUES[it].toString())
        }
        SidebarToggle(Icons.Default.LightMode, stringResource(R.string.settings_no_bloom), noBloom) {
            noBloom = it
            activity.uiSetGraphicsOption(RuntimeOptions.NO_BLOOM, it.toString())
        }
        SidebarChoice(stringResource(R.string.settings_shadow_quality), if (noShadows) 3 else shadowQuality,
            listOf(R.string.shadow_quality_full, R.string.shadow_quality_medium, R.string.shadow_quality_low,
                R.string.shadow_quality_none)) {
            noShadows = it == 3
            activity.uiSetGraphicsOption("renut_plume_no_shadows", noShadows.toString())
            if (it < 3) {
                shadowQuality = it
                activity.uiSetGraphicsOption(RuntimeOptions.SHADOW_QUALITY, it.toString())
            }
        }
    }
}

/** A titled row of chips for the sidebar: one of a few levels, applied as soon as it is picked. */
@Composable private fun SidebarChoice(title: String, selected: Int, labels: List<Int>, onSelect: (Int) -> Unit) {
    SidebarChoiceText(title, selected, labels.map { stringResource(it) }, onSelect)
}

/** SidebarChoice with labels that are already text. */
@Composable private fun SidebarChoiceText(title: String, selected: Int, labels: List<String>, onSelect: (Int) -> Unit) {
    Column(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp)).background(Color(0xFF2A1C11)).padding(12.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp)
    ) {
        Text(title, color = Text, fontWeight = FontWeight.SemiBold, fontSize = 15.sp)
        // Scrolls sideways, so a level past the edge (the last shadow level) can be reached.
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            labels.forEachIndexed { index, label ->
                FilterChip(selected = selected == index, onClick = { onSelect(index) },
                    label = { Text(label, fontSize = 12.sp, maxLines = 1, overflow = TextOverflow.Ellipsis) })
            }
        }
    }
}

/** The controllers as a line for the sidebar's list: how many are connected and whether two play. */
@Composable private fun padSummary(context: Context): String {
    var tick by remember { mutableIntStateOf(0) }
    LaunchedEffect(Unit) { while (true) { delay(700); tick++ } }
    val pads = remember(tick) { ExternalController.pads(context) }
    if (pads.isEmpty()) return stringResource(R.string.ctrl_none)
    val count = stringResource(R.string.menu_controllers_count, pads.size)
    return if (pads.count { it.role >= 0 } >= 2 || pads.any { it.role == ExternalController.PLAYER_TWO })
        count + " · " + stringResource(R.string.menu_controllers_two) else count
}

@Composable private fun SidebarItem(
    icon: ImageVector, title: String, subtitle: String? = null, highlighted: Boolean = false,
    chevron: Boolean = false, onClick: () -> Unit
) {
    Row(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp))
            .background(if (highlighted) Color(0xFF4B301F) else Color(0xFF2A1C11))
            .clickable(onClick = onClick).padding(horizontal = 12.dp, vertical = 8.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically
    ) {
        Icon(icon, null, tint = if (highlighted) Accent else Text, modifier = Modifier.size(24.dp))
        Column(Modifier.weight(1f)) {
            Text(title, color = if (highlighted) Accent else Text, fontWeight = FontWeight.SemiBold, fontSize = 15.sp)
            if (subtitle != null) Text(subtitle, color = Muted, fontSize = 11.sp, maxLines = 1, overflow = TextOverflow.Ellipsis)
        }
        if (chevron) Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, null, tint = Muted)
    }
}

/** The frame-rate bar in the sidebar: the game follows it as it moves, and the choice is kept when it lets go. */
@Composable private fun SidebarFpsTarget(activity: RuntimeActivity) {
    var position by remember { mutableFloatStateOf(RuntimeOptions.sliderFromFps(activity.uiFpsTarget()).toFloat()) }
    val fps = RuntimeOptions.fpsFromSlider(Math.round(position))
    Column(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp)).background(Color(0xFF2A1C11))
            .padding(start = 12.dp, end = 12.dp, top = 8.dp, bottom = 2.dp)
    ) {
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(Icons.Default.Speed, null, tint = Text, modifier = Modifier.size(24.dp))
            Text(stringResource(R.string.settings_fps_target), Modifier.weight(1f), color = Text, fontWeight = FontWeight.SemiBold, fontSize = 15.sp)
            Text(fpsLabel(fps), color = Accent, fontWeight = FontWeight.Bold, fontSize = 13.sp)
        }
        Slider(
            value = position,
            onValueChange = { position = it; activity.uiSetFpsTarget(RuntimeOptions.fpsFromSlider(Math.round(it))) },
            modifier = Modifier.fillMaxWidth().height(32.dp),
            valueRange = 0f..RuntimeOptions.SLIDER_UNLIMITED.toFloat(),
            steps = RuntimeOptions.SLIDER_UNLIMITED - 1,
            onValueChangeFinished = { activity.uiSaveFpsTarget(RuntimeOptions.fpsFromSlider(Math.round(position))) })
    }
}

@Composable private fun SidebarToggle(icon: ImageVector, title: String, checked: Boolean, onCheckedChange: (Boolean) -> Unit) {
    Row(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp)).background(Color(0xFF2A1C11))
            .clickable { onCheckedChange(!checked) }.padding(start = 12.dp, end = 8.dp),
        horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically
    ) {
        Icon(icon, null, tint = Text, modifier = Modifier.size(24.dp))
        Text(title, Modifier.weight(1f), color = Text, fontWeight = FontWeight.SemiBold, fontSize = 15.sp)
        Switch(checked = checked, onCheckedChange = null, modifier = Modifier.scale(0.8f))
    }
}

@Composable internal fun RuntimeScreen(activity: RuntimeActivity) {
    var tick by remember { mutableIntStateOf(0) }
    LaunchedEffect(Unit) { while (true) { delay(500); tick++ } }
    @Suppress("UNUSED_VARIABLE") val refresh = tick
    Column(Modifier.fillMaxSize().background(Background).padding(20.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
        Header(stringResource(R.string.runtime_eyebrow), if (activity.uiGraphics()) "RexGlue + Plume" else "Runtime ARM64", stringResource(R.string.runtime_subtitle))
        Panel(stringResource(R.string.result_panel)) { Text(activity.uiStatus(), color = Text, fontSize = 13.sp) }
        if (activity.uiGraphics()) AndroidView(factory = { SurfaceView(activity).also(activity::attachComposeSurface) }, modifier = Modifier.fillMaxWidth().weight(1f))
        else Spacer(Modifier.weight(1f))
        ActionButton(stringResource(R.string.common_back), true) { activity.finish() }
    }
}
