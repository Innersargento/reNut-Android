package org.renut.android.ui

import android.graphics.BitmapFactory
import android.widget.Toast
import androidx.activity.compose.BackHandler
import androidx.compose.animation.AnimatedContent
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.itemsIndexed
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.pager.HorizontalPager
import androidx.compose.foundation.pager.rememberPagerState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.automirrored.filled.KeyboardArrowRight
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.EmojiEvents
import androidx.compose.material.icons.filled.Folder
import androidx.compose.material.icons.filled.PhotoLibrary
import androidx.compose.material.icons.filled.PlayArrow
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalUriHandler
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import org.renut.android.MainActivity
import org.renut.android.R
import org.renut.android.game.Achievements
import org.renut.android.game.GameCover
import org.renut.android.game.PhotoAlbum
import org.renut.android.runtime.RuntimeOptions
import java.text.DateFormat
import java.util.Date

private class NavEntry(val icon: ImageVector, val label: Int)

private val NAV_ENTRIES = listOf(
    NavEntry(Icons.Default.PlayArrow, R.string.nav_play),
    NavEntry(Icons.Default.EmojiEvents, R.string.nav_achievements),
    NavEntry(Icons.Default.Settings, R.string.nav_settings))

/**
 * The landscape navigation: one column on the left edge whose items share its whole height, so
 * each target is a large block (icon and label) rather than a small icon in the middle.
 */
@Composable private fun LauncherRail(selected: Int, onSelect: (Int) -> Unit) {
    Column(
        Modifier.fillMaxHeight().width(108.dp).background(Surface)
            .windowInsetsPadding(WindowInsets.systemBars.only(WindowInsetsSides.Vertical + WindowInsetsSides.Start))
            .padding(8.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        NAV_ENTRIES.forEachIndexed { index, entry ->
            val active = index == selected
            Column(
                Modifier.weight(1f).fillMaxWidth().clip(RoundedCornerShape(20.dp))
                    .background(if (active) Color(0xFF4B301F) else Color.Transparent)
                    .clickable { onSelect(index) },
                verticalArrangement = Arrangement.Center, horizontalAlignment = Alignment.CenterHorizontally
            ) {
                Icon(entry.icon, null, tint = if (active) Accent else Muted, modifier = Modifier.size(36.dp))
                Spacer(Modifier.height(6.dp))
                Text(
                    stringResource(entry.label), color = if (active) Text else Muted, fontSize = 12.sp,
                    fontWeight = if (active) FontWeight.SemiBold else FontWeight.Normal, maxLines = 1, softWrap = false)
            }
        }
    }
}

@Composable internal fun MainScreen(activity: MainActivity) {
    // Saved, so the page in focus survives a rotation or the system recreating the screen.
    var page by rememberSaveable { mutableIntStateOf(0) }
    // The photo album opens over the Play page and closes when another page is chosen.
    var photosOpen by rememberSaveable { mutableStateOf(false) }
    // Likewise the saves, reached from a card on the Play page.
    var savesOpen by rememberSaveable { mutableStateOf(false) }
    var tick by remember { mutableIntStateOf(0) }
    BackHandler(photosOpen || savesOpen) { photosOpen = false; savesOpen = false }
    LaunchedEffect(Unit) { while (true) { delay(700); tick++ } }

    @Composable fun Pages(modifier: Modifier) {
        if (photosOpen) {
            PhotosScreen(activity, modifier, tick) { photosOpen = false }
            return
        }
        if (savesOpen) {
            SaveScreen(activity, modifier, tick) { savesOpen = false }
            return
        }
        AnimatedContent(
            targetState = page, label = "launcher-page", modifier = modifier,
            transitionSpec = { pageTransition(targetState > initialState) }
        ) { shown ->
            when (shown) {
                0 -> PlayScreen(activity, Modifier, tick, { page = 1 }, { photosOpen = true }) { savesOpen = true }
                1 -> AchievementsScreen(activity, Modifier, tick)
                else -> SettingsScreen(activity, Modifier, tick)
            }
        }
    }

    // Decided by the size the screen really has, not by a configuration value: this activity is not
    // recreated on rotation, and the size is what the layout has to fit anyway.
    BoxWithConstraints(Modifier.fillMaxSize().background(Background)) {
        val landscape = maxWidth > maxHeight
        if (landscape) {
            // Wide and short: the icons stand in a column on the left, the page takes the rest.
            Row(Modifier.fillMaxSize().background(Background)) {
                LauncherRail(page) { photosOpen = false; savesOpen = false; page = it }
                // A page does not need the whole width of a landscape screen.
                // Scaffold keeps the page clear of the bars in portrait; here it is done by hand.
                Box(
                    Modifier.weight(1f).fillMaxHeight()
                        .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Vertical + WindowInsetsSides.End)),
                    contentAlignment = Alignment.TopCenter
                ) {
                    Pages(Modifier.widthIn(max = 840.dp).fillMaxSize())
                }
            }
        } else {
            Scaffold(
                containerColor = Background,
                bottomBar = {
                    NavigationBar(containerColor = Surface) {
                        NAV_ENTRIES.forEachIndexed { index, entry ->
                            NavigationBarItem(selected = page == index, onClick = { photosOpen = false; savesOpen = false; page = index },
                                icon = { Icon(entry.icon, null) }, label = { Text(stringResource(entry.label)) })
                        }
                    }
                }
            ) { padding -> Pages(Modifier.padding(padding).fillMaxSize()) }
        }
    }
}

/** The saved games: what the game keeps on this device, with export and import as a zip. */
@Composable private fun SaveScreen(activity: MainActivity, modifier: Modifier, tick: Int, onBack: () -> Unit) {
    @Suppress("UNUSED_VARIABLE") val update = tick
    val stamp = PhotoAlbum.stamp(activity.filesDir)
    // Listing looks inside the packages (to tell photos from saves), so it runs off the main thread.
    val saves by produceState(emptyList<String>(), stamp) {
        value = withContext(Dispatchers.IO) { runCatching { activity.uiSaves() }.getOrDefault(emptyList()) }
    }
    // The Headers and each package's __thumbnail.png are the game's own bookkeeping, not saves of their own.
    val visibleSaves = saves.filterNot { it.contains("/Headers/") || it.endsWith("/__thumbnail.png") }.ifEmpty { saves }
    LazyColumn(modifier.fillMaxSize(), contentPadding = PaddingValues(20.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
        item { BackLink(onBack) }
        item { Header(stringResource(R.string.saves_eyebrow), stringResource(R.string.saves_title), stringResource(R.string.saves_subtitle)) }
        item {
            Panel(stringResource(R.string.saves_panel_library)) {
                Text(if (visibleSaves.isEmpty()) stringResource(R.string.saves_none) else stringResource(R.string.saves_found, visibleSaves.size), color = Text, fontWeight = FontWeight.SemiBold)
                Text(stringResource(R.string.saves_note), color = Muted, fontSize = 13.sp)
            }
        }
        if (visibleSaves.isNotEmpty()) {
            item { SectionTitle(stringResource(R.string.saves_section_files)) }
            items(visibleSaves) { name -> Panel(null) {
                Text(name.substringAfterLast('/'), color = Text, fontWeight = FontWeight.SemiBold)
                Text(stringResource(R.string.saves_item), color = Muted, fontSize = 13.sp)
            } }
        }
        item {
            Panel(stringResource(R.string.saves_panel_transfer)) {
                ActionButton(stringResource(R.string.saves_export), !activity.uiBusy()) { activity.uiExportSaves() }
                ActionButton(stringResource(R.string.saves_import), !activity.uiBusy(), outlined = true) { activity.uiImportSaves() }
                Text(stringResource(R.string.saves_import_note), color = Muted, fontSize = 12.sp)
            }
        }
    }
}

@Composable private fun BackLink(onBack: () -> Unit) {
    Row(
        Modifier.clip(RoundedCornerShape(12.dp)).clickable { onBack() }.padding(end = 12.dp, top = 4.dp, bottom = 4.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Icon(Icons.AutoMirrored.Filled.ArrowBack, null, tint = Accent)
        Spacer(Modifier.width(6.dp))
        Text(stringResource(R.string.common_back), color = Accent, fontWeight = FontWeight.SemiBold)
    }
}

/** The entry to the saves, on the Play page. */
@Composable private fun SavesCard(open: () -> Unit) {
    Card(colors = CardDefaults.cardColors(containerColor = Surface), shape = RoundedCornerShape(20.dp),
        modifier = Modifier.fillMaxWidth().clickable { open() }) {
        Row(Modifier.padding(18.dp), horizontalArrangement = Arrangement.spacedBy(14.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(Icons.Default.Folder, null, tint = Accent, modifier = Modifier.size(32.dp))
            Column(Modifier.weight(1f)) {
                Text(stringResource(R.string.play_saves_card), color = Text, fontWeight = FontWeight.SemiBold)
                Text(stringResource(R.string.saves_subtitle), color = Muted, fontSize = 13.sp)
            }
            Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, null, tint = Muted)
        }
    }
}

@Composable private fun PlayScreen(activity: MainActivity, modifier: Modifier, tick: Int, openAchievements: () -> Unit, openPhotos: () -> Unit, openSaves: () -> Unit) {
    @Suppress("UNUSED_VARIABLE") val update = tick
    val state = activity.uiGameState()
    val busy = activity.uiBusy()
    val autoStart = activity.uiAutoStart()
    val stamp = Achievements.stamp(activity.filesDir)
    val progress by produceState<Achievements.Snapshot?>(null, stamp) {
        value = withContext(Dispatchers.IO) { Achievements.load(activity.filesDir) }
    }
    // Read from the game on its first launch; until then the card shows a placeholder.
    val cover = remember(stamp, state, GameCover.file(activity).lastModified()) {
        runCatching { BitmapFactory.decodeFile(GameCover.file(activity).path)?.asImageBitmap() }.getOrNull()
    }
    LazyColumn(modifier.fillMaxSize(), contentPadding = PaddingValues(20.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
        item { Header(stringResource(R.string.play_eyebrow), "", stringResource(R.string.play_subtitle)) }
        item {
            Card(colors = CardDefaults.cardColors(containerColor = Color.Transparent), shape = RoundedCornerShape(24.dp), modifier = Modifier.fillMaxWidth()) {
                Column(
                    Modifier.background(Brush.linearGradient(listOf(Color(0xFF4B301F), Color(0xFF241A14), Surface))).padding(20.dp),
                    verticalArrangement = Arrangement.spacedBy(18.dp)
                ) {
                    Row(horizontalArrangement = Arrangement.spacedBy(16.dp), verticalAlignment = Alignment.CenterVertically) {
                        Box(Modifier.size(84.dp).clip(RoundedCornerShape(18.dp)).background(Color(0x33FF9B45)), contentAlignment = Alignment.Center) {
                            if (cover != null) Image(cover, null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
                            else Icon(Icons.Default.PlayArrow, null, tint = Accent, modifier = Modifier.size(40.dp))
                        }
                        Column(verticalArrangement = Arrangement.spacedBy(4.dp)) {
                            Text("Banjo-Kazooie", color = Text, fontWeight = FontWeight.Bold, fontSize = 24.sp)
                            Text("Nuts & Bolts", color = Accent, fontWeight = FontWeight.SemiBold, fontSize = 17.sp)
                            Text(when (state) {
                                2 -> stringResource(R.string.play_state_full)
                                1 -> stringResource(R.string.play_state_xex)
                                else -> stringResource(R.string.play_state_none)
                            }, color = Muted, fontSize = 13.sp)
                        }
                    }
                    Button(
                        onClick = { activity.uiStartGame() }, enabled = state == 2 && !busy,
                        modifier = Modifier.fillMaxWidth().height(60.dp), shape = RoundedCornerShape(16.dp)
                    ) {
                        Icon(Icons.Default.PlayArrow, null, modifier = Modifier.size(28.dp))
                        Spacer(Modifier.width(8.dp))
                        Text(stringResource(R.string.nav_play), fontWeight = FontWeight.Bold, fontSize = 19.sp)
                    }
                    if (state != 2) Text(
                        if (state == 1) stringResource(R.string.play_hint_xex)
                        else stringResource(R.string.play_hint_none),
                        color = Muted, fontSize = 13.sp)
                    else Text(stringResource(R.string.play_experimental), color = Muted, fontSize = 12.sp)
                    if (state == 2 && activity.uiRuntimeOption(RuntimeOptions.CHEATS, "false") == "true")
                        Text(stringResource(R.string.play_cheats_on), color = Accent, fontSize = 13.sp, fontWeight = FontWeight.SemiBold)
                }
            }
        }
        progress?.let { data ->
            item {
                Card(colors = CardDefaults.cardColors(containerColor = Surface), shape = RoundedCornerShape(20.dp),
                    modifier = Modifier.fillMaxWidth().clickable { openAchievements() }) {
                    Row(Modifier.padding(18.dp), horizontalArrangement = Arrangement.spacedBy(14.dp), verticalAlignment = Alignment.CenterVertically) {
                        Icon(Icons.Default.EmojiEvents, null, tint = Accent, modifier = Modifier.size(32.dp))
                        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                            Text(stringResource(R.string.play_ach_progress, data.unlocked.size, data.count()), color = Text, fontWeight = FontWeight.SemiBold)
                            LinearProgressIndicator(
                                progress = { if (data.count() == 0) 0f else data.unlocked.size / data.count().toFloat() },
                                modifier = Modifier.fillMaxWidth().height(6.dp).clip(RoundedCornerShape(3.dp)),
                                color = Accent, trackColor = Color(0xFF3E2C1F))
                        }
                        Text("${data.earnedGamerscore} G", color = Accent, fontWeight = FontWeight.Bold)
                    }
                }
            }
        }
        item { PhotosCard(activity, openPhotos) }
        item { SavesCard(openSaves) }
        item { CheatsPanel(activity, !busy) }
        item {
            Panel(stringResource(R.string.play_panel_open)) {
                ToggleRow(stringResource(R.string.play_autostart), autoStart, !busy) { activity.uiSetAutoStart(it) }
                Text(stringResource(R.string.play_autostart_note), color = Muted, fontSize = 12.sp)
            }
        }
        item { CreditsPanel() }
    }
}

/** The end of the Play page: where the code lives and who made it possible. */
@Composable private fun CreditsPanel() {
    val links = LocalUriHandler.current
    Panel(stringResource(R.string.credits_title)) {
        Text(stringResource(R.string.credits_body), color = Muted, fontSize = 12.sp)
        // The GitHub mark below the text; it opens the same page as the button.
        Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
            IconButton(onClick = { runCatching { links.openUri("https://github.com/Innersargento/Renut-Android") } },
                modifier = Modifier.size(56.dp)) {
                Icon(painterResource(R.drawable.ic_github), stringResource(R.string.credits_github), tint = Text,
                    modifier = Modifier.size(36.dp))
            }
        }
    }
}

/** The entry to the photo album, on the Play page: how many photos the game has saved. */
@Composable private fun PhotosCard(activity: MainActivity, open: () -> Unit) {
    val stamp = PhotoAlbum.stamp(activity.filesDir)
    val count by produceState(-1, stamp) {
        value = withContext(Dispatchers.IO) { PhotoAlbum.load(activity.filesDir).size }
    }
    Card(colors = CardDefaults.cardColors(containerColor = Surface), shape = RoundedCornerShape(20.dp),
        modifier = Modifier.fillMaxWidth().clickable { open() }) {
        Row(Modifier.padding(18.dp), horizontalArrangement = Arrangement.spacedBy(14.dp), verticalAlignment = Alignment.CenterVertically) {
            Icon(Icons.Default.PhotoLibrary, null, tint = Accent, modifier = Modifier.size(32.dp))
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(4.dp)) {
                Text(stringResource(R.string.play_photos_card), color = Text, fontWeight = FontWeight.SemiBold)
                Text(
                    if (count > 0) stringResource(R.string.play_photos_count, count) else stringResource(R.string.play_photos_none),
                    color = Muted, fontSize = 13.sp)
            }
            Icon(Icons.AutoMirrored.Filled.KeyboardArrowRight, null, tint = Muted)
        }
    }
}

/** The pictures of the game's Photo Mode: a grid, and a full-screen viewer to swipe through. */
@Composable private fun PhotosScreen(activity: MainActivity, modifier: Modifier, tick: Int, onBack: () -> Unit) {
    @Suppress("UNUSED_VARIABLE") val update = tick
    val stamp = PhotoAlbum.stamp(activity.filesDir)
    val loaded = remember { mutableStateOf(false) }
    val photos by produceState(emptyList<PhotoAlbum.Photo>(), stamp) {
        value = withContext(Dispatchers.IO) { PhotoAlbum.load(activity.filesDir) }
        loaded.value = true
    }
    var viewing by rememberSaveable { mutableIntStateOf(-1) }
    LazyVerticalGrid(
        GridCells.Adaptive(170.dp), modifier.fillMaxSize(), contentPadding = PaddingValues(20.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)
    ) {
        item(span = { GridItemSpan(maxLineSpan) }) {
            Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                BackLink(onBack)
                Header(stringResource(R.string.photos_eyebrow), stringResource(R.string.photos_title), stringResource(R.string.photos_subtitle))
                if (photos.isNotEmpty())
                    ActionButton(stringResource(R.string.photos_export), !activity.uiBusy(), outlined = true) { activity.uiExportPhotos() }
            }
        }
        if (photos.isEmpty() && loaded.value) {
            item(span = { GridItemSpan(maxLineSpan) }) {
                Panel(null) { Text(stringResource(R.string.photos_empty), color = Muted, fontSize = 14.sp) }
            }
        }
        itemsIndexed(photos, key = { _, photo -> photo.id() }) { index, photo ->
            val thumb by produceState<ImageBitmap?>(null, photo.id()) {
                value = withContext(Dispatchers.IO) { PhotoAlbum.decode(photo, 480)?.asImageBitmap() }
            }
            Box(
                Modifier.fillMaxWidth().aspectRatio(16f / 9f).clip(RoundedCornerShape(14.dp))
                    .background(Color(0xFF38271A)).clickable { viewing = index }
            ) {
                thumb?.let { Image(it, null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop) }
            }
        }
    }
    if (viewing in photos.indices) PhotoViewer(photos, viewing) { viewing = -1 }
    else if (viewing >= 0 && loaded.value) viewing = -1
}

@Composable private fun PhotoViewer(photos: List<PhotoAlbum.Photo>, start: Int, onClose: () -> Unit) {
    val pager = rememberPagerState(initialPage = start) { photos.size }
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val untitled = stringResource(R.string.photos_untitled)
    val saved = stringResource(R.string.photos_saved)
    val failed = stringResource(R.string.photos_save_failed)
    Dialog(onDismissRequest = onClose, properties = DialogProperties(usePlatformDefaultWidth = false, decorFitsSystemWindows = false)) {
        Box(Modifier.fillMaxSize().background(Color.Black)) {
            HorizontalPager(pager, Modifier.fillMaxSize(), key = { photos[it].id() }) { page ->
                val photo = photos[page]
                val bitmap by produceState<ImageBitmap?>(null, photo.id()) {
                    value = withContext(Dispatchers.IO) { PhotoAlbum.decode(photo, 2048)?.asImageBitmap() }
                }
                Box(Modifier.fillMaxSize(), contentAlignment = Alignment.Center) {
                    bitmap?.let { Image(it, null, Modifier.fillMaxSize(), contentScale = ContentScale.Fit) }
                }
            }
            val photo = photos[pager.currentPage.coerceIn(photos.indices)]
            Row(
                Modifier.align(Alignment.TopCenter).fillMaxWidth().background(Color(0x99000000))
                    .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Top + WindowInsetsSides.Horizontal))
                    .padding(horizontal = 8.dp, vertical = 4.dp),
                verticalAlignment = Alignment.CenterVertically
            ) {
                IconButton(onClick = onClose) { Icon(Icons.Default.Close, stringResource(R.string.common_close), tint = Color.White) }
                Column(Modifier.weight(1f)) {
                    Text(photo.title.ifBlank { untitled }, color = Color.White, fontWeight = FontWeight.SemiBold, maxLines = 1,
                        overflow = TextOverflow.Ellipsis)
                    Text(DateFormat.getDateTimeInstance(DateFormat.MEDIUM, DateFormat.SHORT, Language.locale(context))
                        .format(Date(photo.takenAt)), color = Color(0xFFCCCCCC), fontSize = 12.sp)
                }
                Text(stringResource(R.string.photos_counter, pager.currentPage + 1, photos.size), color = Color(0xFFCCCCCC), fontSize = 13.sp)
                Spacer(Modifier.width(8.dp))
                Button(onClick = {
                    scope.launch {
                        val ok = withContext(Dispatchers.IO) { PhotoAlbum.saveToGallery(context.contentResolver, photo) }
                        Toast.makeText(context, if (ok) saved else failed, Toast.LENGTH_SHORT).show()
                    }
                }) { Text(stringResource(R.string.photos_save)) }
            }
        }
    }
}

private val CHEAT_LABELS = listOf(
    "renut_cheat_infinite_health" to R.string.cheat_infinite_health,
    "renut_cheat_infinite_fuel_ammo" to R.string.cheat_infinite_fuel_ammo,
    "renut_cheat_infinite_parts" to R.string.cheat_infinite_parts,
    "renut_cheat_no_timer" to R.string.cheat_no_timer,
    "renut_cheat_no_notes_spent" to R.string.cheat_no_notes_spent,
    "renut_cheat_vehicles_anywhere" to R.string.cheat_vehicles_anywhere,
    "renut_cheat_extended_build_range" to R.string.cheat_extended_build_range,
    "renut_cheat_super_punch" to R.string.cheat_super_punch)
private val SKIN_LABELS = listOf(
    "default" to R.string.skin_default, "robot" to R.string.skin_robot, "tuxedo" to R.string.skin_tuxedo)

/** Cheats of the next game start. The switches live in renut.toml, which the runtime reads at launch. */
@Composable private fun CheatsPanel(activity: MainActivity, enabled: Boolean) {
    var master by remember { mutableStateOf(activity.uiRuntimeOption(RuntimeOptions.CHEATS, "false") == "true") }
    val flags = remember {
        mutableStateMapOf<String, Boolean>().apply {
            CHEAT_LABELS.forEach { (key, _) -> put(key, activity.uiRuntimeOption(key, "false") == "true") }
        }
    }
    var skin by remember { mutableStateOf(activity.uiRuntimeOption(RuntimeOptions.CHEAT_SKIN, "default")) }
    Panel(stringResource(R.string.cheats_panel)) {
        ToggleRow(stringResource(R.string.cheats_master), master, enabled) {
            master = it
            activity.uiSetRuntimeOption(RuntimeOptions.CHEATS, it.toString())
        }
        if (master) {
            CHEAT_LABELS.forEach { (key, label) ->
                ToggleRow(stringResource(label), flags[key] == true, enabled) {
                    flags[key] = it
                    activity.uiSetRuntimeOption(key, it.toString())
                }
            }
            val skinNames = SKIN_LABELS.map { stringResource(it.second) }
            SingleChoiceSelector(stringResource(R.string.cheats_skin),
                skinNames[SKIN_LABELS.indexOfFirst { it.first == skin }.coerceAtLeast(0)], skinNames) { label ->
                val value = SKIN_LABELS[skinNames.indexOf(label).coerceAtLeast(0)].first
                skin = value
                activity.uiSetRuntimeOption(RuntimeOptions.CHEAT_SKIN, value)
            }
        }
        Text(stringResource(R.string.cheats_note), color = Muted, fontSize = 12.sp)
    }
}

@Composable private fun AchievementsScreen(activity: MainActivity, modifier: Modifier, tick: Int) {
    // The runtime rewrites these files while the game runs; reload only when they change.
    @Suppress("UNUSED_VARIABLE") val update = tick
    val stamp = Achievements.stamp(activity.filesDir)
    val loaded = remember { mutableStateOf(false) }
    val snapshot by produceState<Achievements.Snapshot?>(null, stamp) {
        value = withContext(Dispatchers.IO) { Achievements.load(activity.filesDir) }
        loaded.value = true
    }
    val data = snapshot
    LazyColumn(modifier.fillMaxSize(), contentPadding = PaddingValues(20.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
        item { Header(stringResource(R.string.ach_eyebrow), stringResource(R.string.ach_title), stringResource(R.string.ach_subtitle)) }
        if (data == null) {
            if (loaded.value) item {
                Panel(stringResource(R.string.ach_panel_nolist)) {
                    Text(stringResource(R.string.ach_nolist), color = Muted, fontSize = 14.sp)
                }
            }
        } else {
            item {
                Panel(stringResource(R.string.ach_panel_progress)) {
                    Text(stringResource(R.string.ach_unlocked_count, data.unlocked.size, data.count()), color = Text, fontWeight = FontWeight.SemiBold)
                    LinearProgressIndicator(
                        progress = { if (data.count() == 0) 0f else data.unlocked.size / data.count().toFloat() },
                        modifier = Modifier.fillMaxWidth().height(8.dp).clip(RoundedCornerShape(4.dp)),
                        color = Accent, trackColor = Color(0xFF3E2C1F))
                    Text(stringResource(R.string.ach_gamerscore, data.earnedGamerscore, data.gamerscore), color = Muted, fontSize = 13.sp)
                }
            }
            if (data.unlocked.isNotEmpty()) {
                item { SectionTitle(stringResource(R.string.ach_section_unlocked)) }
                items(data.unlocked, key = { it.id }) { AchievementRow(it) }
            }
            if (data.locked.isNotEmpty()) {
                item { SectionTitle(stringResource(R.string.ach_section_locked)) }
                items(data.locked, key = { it.id }) { AchievementRow(it) }
            }
        }
    }
}
