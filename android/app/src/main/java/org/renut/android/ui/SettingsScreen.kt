package org.renut.android.ui

import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Delete
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import org.renut.android.MainActivity
import org.renut.android.R
import org.renut.android.runtime.RuntimeOptions

@Composable internal fun SettingsScreen(activity: MainActivity, modifier: Modifier, tick: Int) {
    @Suppress("UNUSED_VARIABLE") val update = tick
    val driver = activity.uiDriverSelected()
    var confirmDeleteDriver by remember { mutableStateOf(false) }
    if (confirmDeleteDriver) AlertDialog(
        onDismissRequest = { confirmDeleteDriver = false },
        title = { Text(stringResource(R.string.driver_delete_title)) },
        text = { Text(stringResource(R.string.driver_delete_message, driver)) },
        confirmButton = { TextButton(onClick = { confirmDeleteDriver = false; activity.uiDeleteDriver() }) { Text(stringResource(R.string.common_delete)) } },
        dismissButton = { TextButton(onClick = { confirmDeleteDriver = false }) { Text(stringResource(R.string.common_cancel)) } })
    val busy = activity.uiBusy()
    val controlsEnabled = activity.uiShowControls()
    val oneUiEnabled = activity.uiOneUiEnabled()
    val tuMode = activity.uiTuMode()
    val ir3Mode = activity.uiIr3Mode()
    val turnip = remember(driver) { activity.uiDriverIsTurnip() }
    val sustained = activity.uiRuntimeOption("renut_adpf", "true") == "true"
    var noShadows by remember { mutableStateOf(activity.uiRuntimeOption("renut_plume_no_shadows", "false") == "true") }
    var noBloom by remember { mutableStateOf(activity.uiRuntimeOption(RuntimeOptions.NO_BLOOM, "false") == "true") }
    val vsyncOn = activity.uiRuntimeOption(RuntimeOptions.VSYNC, "true") == "true"
    val textureLevels = listOf(stringResource(R.string.texture_quality_full), stringResource(R.string.texture_quality_half),
        stringResource(R.string.texture_quality_quarter))
    var textureQuality by remember {
        mutableStateOf((activity.uiRuntimeOption(RuntimeOptions.TEXTURE_QUALITY, "0").toIntOrNull() ?: 0).coerceIn(0, 2))
    }
    val anisoLevels = listOf(R.string.aniso_off, R.string.aniso_2x, R.string.aniso_4x, R.string.aniso_8x, R.string.aniso_16x)
        .map { stringResource(it) }
    var aniso by remember {
        mutableStateOf(RuntimeOptions.anisoLevel(activity.uiRuntimeOption(RuntimeOptions.ANISO, "4")))
    }
    val shadowLevels = listOf(stringResource(R.string.shadow_quality_full), stringResource(R.string.shadow_quality_medium),
        stringResource(R.string.shadow_quality_low), stringResource(R.string.shadow_quality_none))
    var shadowQuality by remember {
        mutableStateOf((activity.uiRuntimeOption(RuntimeOptions.SHADOW_QUALITY, "0").toIntOrNull() ?: 0).coerceIn(0, 2))
    }
    val resolutionLevels = RuntimeOptions.RESOLUTION_LABELS.map { stringResource(it) }
    var internalResolution by remember {
        mutableStateOf(RuntimeOptions.resolutionIndex(activity.uiRuntimeOption(RuntimeOptions.INTERNAL_RESOLUTION, "0")))
    }
    val upscalerLevels = listOf(R.string.upscaler_off, R.string.upscaler_performance, R.string.upscaler_balanced,
        R.string.upscaler_quality).map { stringResource(it) }
    var upscaler by remember {
        mutableStateOf(RuntimeOptions.upscalerIndex(activity.uiRuntimeOption(RuntimeOptions.UPSCALER, "0")))
    }
    val msaaLevels = listOf(stringResource(R.string.msaa_off), stringResource(R.string.msaa_2x), stringResource(R.string.msaa_4x))
    var msaa by remember {
        mutableStateOf((activity.uiRuntimeOption(RuntimeOptions.MSAA, "0").toIntOrNull() ?: 0).coerceIn(0, 2))
    }
    // The values of RuntimeOptions.ASPECT_RATIOS, labelled: the first is the game's own, the last the device's.
    val aspectLabels = RuntimeOptions.ASPECT_RATIOS.map {
        when (it) {
            "16:9" -> stringResource(R.string.aspect_ratio_original)
            "device" -> stringResource(R.string.aspect_ratio_device, RuntimeOptions.deviceRatioLabel(activity))
            else -> it
        }
    }
    var aspect by remember {
        mutableStateOf(RuntimeOptions.ASPECT_RATIOS.indexOf(activity.uiRuntimeOption(RuntimeOptions.ASPECT_RATIO, "16:9")).coerceAtLeast(0))
    }
    val fovLabels = RuntimeOptions.FIELDS_OF_VIEW.map { RuntimeOptions.fieldOfViewLabel(activity, it) }
    var fov by remember {
        mutableStateOf(RuntimeOptions.FIELDS_OF_VIEW.indexOf(activity.uiRuntimeOption(RuntimeOptions.FIELD_OF_VIEW, "100")).coerceAtLeast(0))
    }
    val lodLabels = RuntimeOptions.LOD_DISTANCES.map { RuntimeOptions.distanceLabel(activity, it) }
    var lod by remember {
        mutableStateOf(RuntimeOptions.LOD_DISTANCES.indexOf(activity.uiRuntimeOption(RuntimeOptions.LOD_DISTANCE, "1x")).let { if (it < 0) 1 else it })
    }
    val grassLabels = RuntimeOptions.GRASS_DISTANCES.map { RuntimeOptions.distanceLabel(activity, it) }
    var grass by remember {
        mutableStateOf(RuntimeOptions.GRASS_DISTANCES.indexOf(activity.uiRuntimeOption(RuntimeOptions.GRASS_DISTANCE, "1x")).let { if (it < 0) 2 else it })
    }
    val reflectionLabels = RuntimeOptions.REFLECTION_LEVELS.map { RuntimeOptions.reflectionLabel(activity, it) }
    var reflections by remember {
        mutableStateOf(RuntimeOptions.REFLECTION_LEVELS.indexOf(activity.uiRuntimeOption(RuntimeOptions.REFLECTIONS, "Game")).let { if (it < 0) 2 else it })
    }
    LazyColumn(modifier.fillMaxSize(), contentPadding = PaddingValues(20.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
        item {
            Row(verticalAlignment = Alignment.Top) {
                Box(Modifier.weight(1f)) {
                    Header(stringResource(R.string.settings_eyebrow), stringResource(R.string.settings_title), stringResource(R.string.settings_subtitle))
                }
                LanguageMenu()
            }
        }
        item {
            Panel(stringResource(R.string.settings_game)) {
                Text(when (activity.uiGameState()) {
                    2 -> stringResource(R.string.settings_game_full)
                    1 -> stringResource(R.string.settings_game_xex)
                    else -> stringResource(R.string.settings_game_none)
                }, color = Muted, fontSize = 13.sp)
                GameLanguageSelector(activity, enabled = !busy)
                ActionButton(stringResource(R.string.settings_import_game), !busy, outlined = true) { activity.uiOpenGameImport() }
                Text(stringResource(R.string.settings_import_note), color = Muted, fontSize = 12.sp)
            }
        }
        item {
            Panel(stringResource(R.string.settings_display)) {
                FpsTargetSlider(RuntimeOptions.fpsTarget(activity), !busy, onLive = {}) {
                    activity.uiSetRuntimeOption(RuntimeOptions.FPS_TARGET, it.toString())
                }
                ToggleRow(stringResource(R.string.settings_vsync), vsyncOn, !busy) {
                    activity.uiSetRuntimeOption(RuntimeOptions.VSYNC, it.toString())
                }
            }
        }
        item {
            Panel(stringResource(R.string.settings_controls)) {
                ToggleRow(stringResource(R.string.settings_show_controls), controlsEnabled, !busy) { activity.uiSetShowControls(it) }
                ActionButton(stringResource(R.string.layouts_manage), !busy, outlined = true) { activity.uiOpenLayoutEditor() }
                ActionButton(stringResource(R.string.settings_external), !busy, outlined = true) { activity.uiOpenControllerSettings() }
            }
        }
        item {
            Panel(stringResource(R.string.settings_advanced)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    SingleChoiceSelector(stringResource(R.string.settings_driver), driver, activity.uiDriverChoices(), !busy, Modifier.weight(1f)) { activity.uiSelectDriver(it) }
                    // Only a driver the user imported can be removed; the bundled and system ones stay.
                    if (activity.uiDriverStored()) IconButton(onClick = { confirmDeleteDriver = true }, enabled = !busy) {
                        Icon(Icons.Default.Delete, stringResource(R.string.settings_driver_delete), tint = if (busy) Muted else Accent)
                    }
                }
                ActionButton(stringResource(R.string.settings_driver_import), !busy, outlined = true) { activity.uiPickDriver() }
                if (busy) Text(activity.uiStatus(), color = Muted, fontSize = 13.sp, maxLines = 3, overflow = TextOverflow.Ellipsis)
                if (turnip) {
                    ToggleRow("One UI fix", oneUiEnabled, !busy) { activity.uiSetOneUi(it) }
                    MultiModeSelector("TU_DEBUG", tuMode, listOf("perf", "sysmem", "gmem")) { activity.uiSetTuMode(it) }
                    MultiModeSelector("IR3_SHADER_DEBUG", ir3Mode, listOf("nopreamble", "noearlypreamble", "nouboopt", "nodescprefetch")) { activity.uiSetIr3Mode(it) }
                } else {
                    Text(stringResource(R.string.settings_turnip_note), color = Muted, fontSize = 12.sp)
                }
                ActionButton(stringResource(R.string.settings_clear_shaders), !busy, outlined = true) { activity.uiConfirmClearShaderCache() }
            }
        }
        item {
            Panel(stringResource(R.string.settings_runtime)) {
                Text(stringResource(R.string.settings_runtime_note), color = Muted, fontSize = 13.sp)
                SingleChoiceSelector(stringResource(R.string.settings_texture_quality), textureLevels[textureQuality],
                    textureLevels, !busy) { choice ->
                    val level = textureLevels.indexOf(choice).coerceAtLeast(0)
                    textureQuality = level
                    activity.uiSetRuntimeOption(RuntimeOptions.TEXTURE_QUALITY, level.toString())
                }
                SingleChoiceSelector(stringResource(R.string.settings_aniso), anisoLevels[aniso], anisoLevels, !busy) { choice ->
                    val level = anisoLevels.indexOf(choice).coerceAtLeast(0)
                    aniso = level
                    activity.uiSetRuntimeOption(RuntimeOptions.ANISO, RuntimeOptions.ANISO_VALUES[level].toString())
                }
                SingleChoiceSelector(stringResource(R.string.settings_internal_resolution), resolutionLevels[internalResolution],
                    resolutionLevels, !busy) { choice ->
                    val level = resolutionLevels.indexOf(choice).coerceAtLeast(0)
                    internalResolution = level
                    activity.uiSetRuntimeOption(RuntimeOptions.INTERNAL_RESOLUTION, RuntimeOptions.RESOLUTION_VALUES[level])
                }
                SingleChoiceSelector(stringResource(R.string.settings_upscaler), upscalerLevels[upscaler], upscalerLevels, !busy) { choice ->
                    val level = upscalerLevels.indexOf(choice).coerceAtLeast(0)
                    upscaler = level
                    activity.uiSetRuntimeOption(RuntimeOptions.UPSCALER, RuntimeOptions.UPSCALER_VALUES[level])
                }
                SingleChoiceSelector(stringResource(R.string.settings_aspect_ratio), aspectLabels[aspect], aspectLabels, !busy) { choice ->
                    val level = aspectLabels.indexOf(choice).coerceAtLeast(0)
                    aspect = level
                    activity.uiSetRuntimeOption(RuntimeOptions.ASPECT_RATIO, RuntimeOptions.ASPECT_RATIOS[level])
                }
                SingleChoiceSelector(stringResource(R.string.settings_field_of_view), fovLabels[fov], fovLabels, !busy) { choice ->
                    val level = fovLabels.indexOf(choice).coerceAtLeast(0)
                    fov = level
                    activity.uiSetRuntimeOption(RuntimeOptions.FIELD_OF_VIEW, RuntimeOptions.FIELDS_OF_VIEW[level])
                }
                SingleChoiceSelector(stringResource(R.string.settings_lod_distance), lodLabels[lod], lodLabels, !busy) { choice ->
                    val level = lodLabels.indexOf(choice).coerceAtLeast(0)
                    lod = level
                    activity.uiSetRuntimeOption(RuntimeOptions.LOD_DISTANCE, RuntimeOptions.LOD_DISTANCES[level])
                }
                SingleChoiceSelector(stringResource(R.string.settings_grass_distance), grassLabels[grass], grassLabels, !busy) { choice ->
                    val level = grassLabels.indexOf(choice).coerceAtLeast(0)
                    grass = level
                    activity.uiSetRuntimeOption(RuntimeOptions.GRASS_DISTANCE, RuntimeOptions.GRASS_DISTANCES[level])
                }
                SingleChoiceSelector(stringResource(R.string.settings_reflections), reflectionLabels[reflections], reflectionLabels, !busy) { choice ->
                    val level = reflectionLabels.indexOf(choice).coerceAtLeast(0)
                    reflections = level
                    activity.uiSetRuntimeOption(RuntimeOptions.REFLECTIONS, RuntimeOptions.REFLECTION_LEVELS[level])
                }
                SingleChoiceSelector(stringResource(R.string.settings_msaa), msaaLevels[msaa],
                    msaaLevels, !busy) { choice ->
                    val level = msaaLevels.indexOf(choice).coerceAtLeast(0)
                    msaa = level
                    activity.uiSetRuntimeOption(RuntimeOptions.MSAA, level.toString())
                }
                // The last level is "none": the no-shadows switch, so one list says it all.
                SingleChoiceSelector(stringResource(R.string.settings_shadow_quality),
                    shadowLevels[if (noShadows) 3 else shadowQuality], shadowLevels, !busy) { choice ->
                    val level = shadowLevels.indexOf(choice).coerceAtLeast(0)
                    noShadows = level == 3
                    activity.uiSetRuntimeOption("renut_plume_no_shadows", noShadows.toString())
                    if (level < 3) {
                        shadowQuality = level
                        activity.uiSetRuntimeOption(RuntimeOptions.SHADOW_QUALITY, level.toString())
                    }
                }
                ToggleRow(stringResource(R.string.settings_no_bloom), noBloom, !busy) {
                    noBloom = it
                    activity.uiSetRuntimeOption(RuntimeOptions.NO_BLOOM, it.toString())
                }
                ToggleRow(stringResource(R.string.settings_adpf), sustained, !busy) {
                    activity.uiSetRuntimeOption("renut_adpf", it.toString())
                }
            }
        }
        item { LogsSection(activity, tick) }
        item { Text(stringResource(R.string.settings_footer), color = Muted, fontSize = 12.sp) }
    }
}

/**
 * The logs section of the settings: the level, whether the runtime's log goes to a file of Documents/renut, and a
 * capture of logcat. The files need the "all files" access of the system settings to reach Documents; without it
 * they stay in the app's folders.
 */
@Composable private fun LogsSection(activity: MainActivity, tick: Int) {
    @Suppress("UNUSED_VARIABLE") val update = tick
    val busy = activity.uiBusy()
    val access = activity.uiFilesAccess()
    var logLevel by remember { mutableStateOf(activity.uiRuntimeOption("log_level", "info")) }
    var toFile by remember { mutableStateOf(activity.uiRuntimeOption(RuntimeOptions.LOG_TO_FILE, "false") == "true") }
    var logcat by remember { mutableStateOf(activity.uiRuntimeOption(RuntimeOptions.LOGCAT, "false") == "true") }
    Column(verticalArrangement = Arrangement.spacedBy(16.dp)) {
        Panel(stringResource(R.string.logs_storage)) {
            Text(stringResource(if (access) R.string.logs_access_on else R.string.logs_access_off), color = Muted, fontSize = 13.sp)
            if (!access) ActionButton(stringResource(R.string.logs_access_button), true, outlined = true) { activity.uiRequestFilesAccess() }
            InfoRow(stringResource(R.string.logs_config_file), activity.uiConfigPath())
            InfoRow(stringResource(R.string.logs_output_folder), activity.uiLogOutputDir())
        }
        Panel(stringResource(R.string.logs_runtime)) {
            SingleChoiceSelector(stringResource(R.string.settings_log_level), logLevel,
                listOf("trace", "debug", "info", "warn", "error", "critical", "off"), !busy) {
                logLevel = it
                activity.uiSetRuntimeOption("log_level", it)
            }
            ToggleRow(stringResource(R.string.logs_to_file), toFile, !busy) {
                toFile = it
                activity.uiSetRuntimeOption(RuntimeOptions.LOG_TO_FILE, it.toString())
            }
            ToggleRow(stringResource(R.string.logs_logcat), logcat, !busy) {
                logcat = it
                activity.uiSetRuntimeOption(RuntimeOptions.LOGCAT, it.toString())
            }
            Text(stringResource(R.string.logs_to_file_note), color = Muted, fontSize = 12.sp)
        }
    }
}
