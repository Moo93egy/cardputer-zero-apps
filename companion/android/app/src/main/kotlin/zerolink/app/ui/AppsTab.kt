package zerolink.app.ui

import android.content.Intent
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.net.toUri
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import coil3.compose.AsyncImage
import zerolink.app.R
import zerolink.app.Store
import zerolink.app.Task
import zerolink.app.errorText
import zerolink.app.taskText
import zerolink.core.DebVersion
import zerolink.core.StoreApp
import java.time.OffsetDateTime
import java.time.format.DateTimeFormatter
import java.time.format.DateTimeParseException
import java.time.format.FormatStyle

private enum class Sort(val label: Int) { Latest(R.string.sort_latest), Downloads(R.string.sort_downloads), Name(R.string.sort_name) }

fun openWeb(context: android.content.Context, url: String) {
    try {
        context.startActivity(Intent(Intent.ACTION_VIEW, url.toUri()))
    } catch (_: android.content.ActivityNotFoundException) {
    }
}

@Composable
fun AppsTab() {
    val env = LocalEnv.current
    val nav = env.nav
    val context = LocalContext.current
    val apps by env.store.apps.collectAsStateWithLifecycle()
    val loading by env.store.loading.collectAsStateWithLifecycle()
    val error by env.store.error.collectAsStateWithLifecycle()
    var query by rememberSaveable { mutableStateOf("") }
    var category by rememberSaveable { mutableStateOf("") }
    var sort by rememberSaveable { mutableStateOf(Sort.Latest) }
    val categories = remember(apps) { apps.flatMap { it.categories }.groupingBy { it }.eachCount().toList().sortedByDescending { it.second } }
    val picks = remember(apps) { Store.picks(apps) }
    val shown = remember(apps, query, category, sort) {
        val q = query.trim()
        apps.filter { a ->
            (category.isEmpty() || category in a.categories) &&
                (q.isEmpty() || listOf(a.title, a.summary, a.pkg, a.share_code, a.author.display_name, a.author.github).any { it.contains(q, true) })
        }.sortedWith(
            when (sort) {
                Sort.Latest -> compareByDescending { it.updated_at }
                Sort.Downloads -> compareByDescending<StoreApp> { it.install_count ?: 0 }.thenByDescending { it.updated_at }
                Sort.Name -> compareBy(String.CASE_INSENSITIVE_ORDER) { it.title }
            },
        )
    }
    Box(Modifier.fillMaxSize()) {
        LazyColumn(Modifier.fillMaxSize(), contentPadding = pagePadding(170.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            item {
                BigTitle(s(R.string.all_apps), if (apps.isEmpty()) null else "${apps.size}") {
                    Pill(s(R.string.makers), icon = R.drawable.ic_trophy) { nav.open(Screen.Makers) }
                }
            }
            if (error != null) item { Strip(errorText(context, error!!), s(R.string.retry)) { env.store.refresh(true) } }
            if (query.isEmpty() && category.isEmpty()) {
                item {
                    Panel(Modifier.fillMaxWidth(), c.tint, c.tintLine, onClick = { openWeb(context, "https://cardputer.cc") }) {
                        Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically) {
                            IconTile(R.drawable.ic_sparkles, c.green, 44.dp)
                            Column(Modifier.weight(1f)) {
                                Row(horizontalArrangement = Arrangement.spacedBy(7.dp), verticalAlignment = Alignment.CenterVertically) {
                                    T(s(R.string.banner_title), Modifier.weight(1f, fill = false), 15.sp, weight = FontWeight.Bold, lines = 1)
                                    Tag(s(R.string.banner_tag), c.amber)
                                }
                                T(s(R.string.banner_text), size = 12.sp, color = c.dim, lines = 2)
                            }
                            T(s(R.string.open), size = 13.sp, color = c.green, weight = FontWeight.SemiBold)
                        }
                    }
                }
            }
            if (query.isEmpty() && category.isEmpty()) {
                item {
                    Panel(Modifier.fillMaxWidth(), pad = 0.dp) {
                        Line(R.drawable.ic_code, c.purple, s(R.string.github), s(R.string.github_sub), first = true) { nav.open(Screen.Repos) }
                    }
                }
            }
            item { Search(query) { query = it } }
            if (apps.isEmpty() && loading) item { Wait() }
            if (query.isEmpty() && category.isEmpty() && picks.isNotEmpty()) {
                item { Section(s(R.string.picks), s(R.string.past_picks)) { nav.open(Screen.PastPicks) } }
                item {
                    Row(Modifier.horizontalScroll(rememberScrollState()), Arrangement.spacedBy(10.dp)) { picks.forEach { Cover(it) } }
                }
            }
            if (apps.isNotEmpty()) {
                item {
                    Row(Modifier.horizontalScroll(rememberScrollState()), Arrangement.spacedBy(8.dp)) {
                        Chip(s(R.string.all), apps.size, category.isEmpty()) { category = "" }
                        for ((name, n) in categories) Chip(categoryName(name), n, category == name) { category = if (category == name) "" else name }
                    }
                }
                item {
                    Row(horizontalArrangement = Arrangement.spacedBy(20.dp)) {
                        for (o in Sort.entries) {
                            Column(Modifier.clickable { sort = o }.width(androidx.compose.foundation.layout.IntrinsicSize.Max).padding(vertical = 4.dp)) {
                                T(s(o.label), size = 14.sp, color = if (o == sort) c.text else c.dim, weight = if (o == sort) FontWeight.SemiBold else FontWeight.Normal)
                                Box(Modifier.padding(top = 4.dp).fillMaxWidth().height(2.dp).clip(CircleShape).background(if (o == sort) c.green else Color.Transparent))
                            }
                        }
                    }
                }
                if (shown.isEmpty()) item { Empty(R.drawable.ic_search, s(R.string.nothing_found), s(R.string.nothing_found_text)) }
                items(shown, { it.pkg }) { AppCard(it) }
            }
        }
        Pill(
            s(R.string.build_app), Modifier.align(Alignment.BottomEnd).navigationBarsPadding().padding(end = 16.dp, bottom = 92.dp).shadow(10.dp, CircleShape),
            R.drawable.ic_hammer, PillStyle.Solid,
        ) { openWeb(context, "https://cardputer.cc/#/documents") }
    }
}

@Composable
private fun Search(query: String, onChange: (String) -> Unit) = Row(
    Modifier.fillMaxWidth().heightIn(min = 46.dp).clip(CircleShape).background(c.card).border(1.dp, c.line, CircleShape).padding(horizontal = 15.dp),
    Arrangement.spacedBy(10.dp), Alignment.CenterVertically,
) {
    Ic(R.drawable.ic_search, c.dim, 18.dp)
    BasicTextField(
        query, onChange, Modifier.weight(1f), singleLine = true, cursorBrush = SolidColor(c.green),
        textStyle = TextStyle(color = c.text, fontSize = 15.sp, fontFamily = Inter),
        decorationBox = { inner ->
            Box {
                if (query.isEmpty()) T(s(R.string.search_hint), size = 15.sp, color = c.faint, lines = 1)
                inner()
            }
        },
    )
    if (query.isNotEmpty()) Ic(R.drawable.ic_x, c.dim, 18.dp, Modifier.clickable { onChange("") }, s(R.string.clear))
}

@Composable
private fun Chip(text: String, n: Int, on: Boolean, onClick: () -> Unit) = Row(
    Modifier.clip(CircleShape).background(if (on) c.green else c.card).border(1.dp, if (on) c.green else c.line, CircleShape)
        .clickable(onClick = onClick).padding(horizontal = 13.dp, vertical = 8.dp),
    Arrangement.spacedBy(5.dp), Alignment.CenterVertically,
) {
    T(text, size = 13.sp, color = if (on) c.onGreen else c.text, weight = FontWeight.Medium, lines = 1)
    T("$n", size = 11.sp, color = if (on) c.onGreen.copy(alpha = 0.75f) else c.dim, lines = 1)
}

@Composable
fun categoryName(name: String): String = when (name) {
    "System Tools" -> s(R.string.cat_system)
    "Radio & Comms" -> s(R.string.cat_radio)
    "Media" -> s(R.string.cat_media)
    "Hardware & IoT" -> s(R.string.cat_hardware)
    "Games" -> s(R.string.cat_games)
    "Lifestyle" -> s(R.string.cat_lifestyle)
    "Security" -> s(R.string.cat_security)
    "Creative & Office" -> s(R.string.cat_creative)
    "AI" -> s(R.string.cat_ai)
    "Development" -> s(R.string.cat_development)
    "Education" -> s(R.string.cat_education)
    "Emulators" -> s(R.string.cat_emulators)
    "Other" -> s(R.string.cat_other)
    else -> name
}

private fun categoryIcon(name: String?) = when (name) {
    "System Tools" -> R.drawable.ic_settings
    "Radio & Comms" -> R.drawable.ic_radio
    "Media" -> R.drawable.ic_music
    "Hardware & IoT" -> R.drawable.ic_cpu
    "Games" -> R.drawable.ic_gamepad_2
    "Lifestyle" -> R.drawable.ic_coffee
    "Security" -> R.drawable.ic_shield
    "Creative & Office" -> R.drawable.ic_palette
    "AI" -> R.drawable.ic_sparkles
    "Development" -> R.drawable.ic_code
    "Education" -> R.drawable.ic_graduation_cap
    "Emulators" -> R.drawable.ic_joystick
    else -> R.drawable.ic_circle_ellipsis
}

@Composable
fun AppIcon(a: StoreApp, size: androidx.compose.ui.unit.Dp) = Box(
    Modifier.size(size).clip(RoundedCornerShape(size / 4.2f)).background(c.raised), Alignment.Center,
) {
    Ic(categoryIcon(a.categories.firstOrNull()), c.dim, size * 0.45f)
    AsyncImage(a.icon, null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
}

@Composable
private fun Initial(name: String, size: androidx.compose.ui.unit.Dp = 18.dp) {
    val colors = listOf(c.green, c.cyan, c.purple, c.amber, c.blue, c.red)
    val color = colors[Math.floorMod(name.hashCode(), colors.size)]
    Box(Modifier.size(size).clip(CircleShape).background(color.copy(alpha = 0.22f)), Alignment.Center) {
        T(name.take(1).uppercase(), size = (size.value * 0.55f).sp, color = color, weight = FontWeight.Bold)
    }
}

private fun StoreApp.maker() = author.display_name.ifBlank { author.github }

@Composable
fun Cover(a: StoreApp) {
    val env = LocalEnv.current
    Panel(Modifier.width(196.dp), pad = 0.dp, onClick = { env.nav.open(Screen.Detail(a.pkg)) }) {
        Box(Modifier.fillMaxWidth().aspectRatio(320f / 170f).background(Brush.linearGradient(listOf(c.tint, c.raised)))) {
            AsyncImage(a.screenshots.firstOrNull(), null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
            T(
                s(R.string.pick), Modifier.padding(8.dp).clip(RoundedCornerShape(6.dp)).background(Color(0xE620E47C)).padding(horizontal = 7.dp, vertical = 2.dp),
                11.sp, Color(0xFF04130A), FontWeight.Bold,
            )
        }
        Column(Modifier.padding(12.dp), Arrangement.spacedBy(8.dp)) {
            T(a.title, size = 15.sp, weight = FontWeight.SemiBold, lines = 1)
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                Initial(a.maker())
                T(a.maker(), Modifier.weight(1f), 12.sp, c.dim, lines = 1)
            }
            InstallPill(a, Modifier.fillMaxWidth())
        }
    }
}

@Composable
fun AppCard(a: StoreApp) {
    val env = LocalEnv.current
    val tasks by env.link.tasks.collectAsStateWithLifecycle()
    Panel(Modifier.fillMaxWidth(), pad = 12.dp, onClick = { env.nav.open(Screen.Detail(a.pkg)) }) {
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically) {
            AppIcon(a, 64.dp)
            Column(Modifier.weight(1f), Arrangement.spacedBy(3.dp)) {
                T(a.title, size = 15.sp, weight = FontWeight.SemiBold, lines = 1)
                T(a.summary, size = 12.sp, color = c.dim, lines = 2)
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                    T(a.maker(), Modifier.weight(1f, fill = false), 11.sp, c.faint, lines = 1)
                    T("v${a.version}", size = 11.sp, color = c.faint, lines = 1)
                    if ((a.install_count ?: 0) > 0) {
                        Ic(R.drawable.ic_download, c.faint, 11.dp)
                        T("${a.install_count}", size = 11.sp, color = c.faint, lines = 1)
                    }
                }
            }
            InstallPill(a)
        }
        TaskLine(tasks.lastOrNull { it.pkg == a.pkg })
    }
}

/** How far [task] is, or [idle] when there is nothing going on. */
@Composable
fun TaskPill(task: Task?, modifier: Modifier = Modifier, big: Boolean = false, idle: @Composable () -> Unit) {
    val context = LocalContext.current
    when {
        task == null || task.done -> idle()
        task.waiting -> Pill(s(R.string.task_waiting), modifier, style = PillStyle.Tint, big = big, reach = !big) {}
        else -> Pill(if (big) taskText(context, task) else if (task.percent >= 0) "${task.percent}%" else "…", modifier, style = PillStyle.Tint, big = big, busy = true, reach = !big) {}
    }
}

/** What happens with an app, below it in a list. */
@Composable
fun TaskLine(task: Task?) {
    if (task == null || (task.done && task.error == null)) return
    val context = LocalContext.current
    T(taskText(context, task), Modifier.padding(top = 8.dp), 12.sp, if (task.error != null) c.red else c.dim, lines = 4)
    if (!task.done && !task.waiting) Progress(task.percent)
}

/** Install, Update, Installed, or how far it is. */
@Composable
fun InstallPill(a: StoreApp, modifier: Modifier = Modifier, big: Boolean = false) {
    val env = LocalEnv.current
    val installed by env.link.installed.collectAsStateWithLifecycle()
    val tasks by env.link.tasks.collectAsStateWithLifecycle()
    val device by env.link.device.collectAsStateWithLifecycle()
    val have = installed?.find { it.pkg == a.pkg }?.version
    val style = if (big) PillStyle.Solid else PillStyle.Tint
    val install = { if (device == null) env.scan() else { env.link.install(a.pkg, a.title); Unit } }
    TaskPill(tasks.lastOrNull { it.pkg == a.pkg && !it.done }, modifier, big) {
        when {
            have == null -> Pill(s(if (device == null && big) R.string.connect_to_install else R.string.install), modifier, style = style, big = big, reach = !big, onClick = install)
            DebVersion.compare(a.version, have) > 0 -> Pill(s(R.string.update), modifier, style = PillStyle.Solid, big = big, reach = !big, onClick = install)
            else -> Pill(s(R.string.installed), modifier, R.drawable.ic_check, PillStyle.Grey, big = big, enabled = false, reach = !big) {}
        }
    }
}

/** Asks before it removes an app. */
@Composable
private fun RemovePill(pkg: String, title: String, modifier: Modifier = Modifier, icon: Int? = null) {
    val env = LocalEnv.current
    val tasks by env.link.tasks.collectAsStateWithLifecycle()
    var ask by remember { mutableStateOf(false) }
    val free = tasks.none { it.pkg == pkg && !it.done }
    Pill(s(R.string.remove), modifier, icon, PillStyle.Grey, enabled = free) { ask = true }
    if (ask) Dialog(s(R.string.remove_title, title), s(R.string.remove), free, { ask = false }, { ask = false; env.link.remove(pkg, title) }) {
        T(s(R.string.remove_text), size = 14.sp, color = c.dim)
    }
}

@Composable
fun DetailScreen(pkg: String) {
    val env = LocalEnv.current
    val context = LocalContext.current
    val apps by env.store.apps.collectAsStateWithLifecycle()
    val saved by env.store.saved.collectAsStateWithLifecycle()
    val installed by env.link.installed.collectAsStateWithLifecycle()
    val tasks by env.link.tasks.collectAsStateWithLifecycle()
    val a = apps.find { it.pkg == pkg }
    LaunchedEffect(pkg) { env.store.looked(pkg) }
    Page(
        a?.title ?: pkg, env.nav::back,
        action = {
            val on = pkg in saved
            Ic(R.drawable.ic_heart, if (on) c.red else c.dim, 24.dp, Modifier.clip(CircleShape).clickable { env.store.toggleSaved(pkg) }, s(if (on) R.string.unsave else R.string.save))
        },
    ) {
        if (a == null) {
            item { Empty(R.drawable.ic_package, pkg, s(R.string.not_in_store)) }
            return@Page
        }
        item {
            Row(horizontalArrangement = Arrangement.spacedBy(14.dp), verticalAlignment = Alignment.CenterVertically) {
                AppIcon(a, 84.dp)
                Column(Modifier.weight(1f), Arrangement.spacedBy(4.dp)) {
                    T(a.title, size = 20.sp, weight = FontWeight.Bold, lines = 2)
                    Row(
                        Modifier.clickable { env.nav.open(Screen.Maker(a.author.github)) }, Arrangement.spacedBy(6.dp), Alignment.CenterVertically,
                    ) {
                        Initial(a.maker())
                        T(a.maker(), size = 13.sp, color = c.green, lines = 1)
                    }
                    Row(horizontalArrangement = Arrangement.spacedBy(5.dp)) { a.categories.take(2).forEach { Tag(categoryName(it)) } }
                }
            }
        }
        item { InstallPill(a, Modifier.fillMaxWidth(), big = true) }
        val failed = tasks.lastOrNull { it.pkg == pkg }?.takeIf { it.error != null }
        if (failed != null) item { TaskLine(failed) }
        val have = installed?.find { it.pkg == pkg }
        if (have?.removable == true) {
            item {
                RemovePill(pkg, a.title, Modifier.fillMaxWidth(), R.drawable.ic_trash_2)
            }
        }
        if (a.screenshots.isNotEmpty()) {
            item {
                Row(Modifier.horizontalScroll(rememberScrollState()), Arrangement.spacedBy(10.dp)) {
                    for (u in a.screenshots) {
                        AsyncImage(
                            u, null, Modifier.height(150.dp).aspectRatio(320f / 170f).clip(CardShape).background(c.raised).border(1.dp, c.line, CardShape),
                            contentScale = ContentScale.Fit,
                        )
                    }
                }
            }
        }
        item {
            Panel(Modifier.fillMaxWidth()) {
                T(a.summary, size = 15.sp, weight = FontWeight.Medium)
                if (a.description.isNotBlank() && a.description != a.summary) T(a.description, Modifier.padding(top = 8.dp), 14.sp, c.dim)
            }
        }
        item {
            Panel(Modifier.fillMaxWidth()) {
                Fact(s(R.string.version), a.version + if (have != null && have.version != a.version) " (${s(R.string.on_device, have.version)})" else "")
                Fact(s(R.string.size), size(a.download.size))
                Fact(s(R.string.updated), day(a.updated_at))
                if (!a.license.isNullOrBlank()) Fact(s(R.string.license), a.license!!)
                Fact(s(R.string.share_code), a.share_code)
                val needs = a.permissions.filterValues { it }.keys.map { permissionName(it) }
                Fact(s(R.string.uses), if (needs.isEmpty()) s(R.string.uses_nothing) else needs.joinToString())
            }
        }
        val src = a.source_repo
        if (!src.isNullOrBlank() && src.startsWith("https://")) {
            item { Pill(s(R.string.source), Modifier.fillMaxWidth(), R.drawable.ic_external_link, PillStyle.Grey) { openWeb(context, src) } }
        }
    }
}

@Composable
private fun permissionName(p: String) = when (p) {
    "camera" -> s(R.string.perm_camera)
    "microphone" -> s(R.string.perm_microphone)
    "imu" -> s(R.string.perm_motion)
    "network" -> s(R.string.perm_network)
    "additional_hardware" -> s(R.string.perm_hardware)
    "background_service" -> s(R.string.perm_background)
    "external_display" -> s(R.string.perm_display)
    else -> p
}

@Composable
fun Fact(name: String, value: String) = Row(Modifier.fillMaxWidth().padding(vertical = 5.dp), Arrangement.spacedBy(16.dp)) {
    T(name, size = 13.sp, color = c.dim)
    T(value, Modifier.weight(1f), 13.sp, align = androidx.compose.ui.text.style.TextAlign.End)
}

fun day(iso: String): String = try {
    OffsetDateTime.parse(iso).toLocalDate().format(DateTimeFormatter.ofLocalizedDate(FormatStyle.MEDIUM))
} catch (_: DateTimeParseException) {
    iso.take(10)
}

@Composable
fun ShelfScreen(kind: ShelfKind) {
    val env = LocalEnv.current
    val apps by env.store.apps.collectAsStateWithLifecycle()
    val installed by env.link.installed.collectAsStateWithLifecycle()
    val saved by env.store.saved.collectAsStateWithLifecycle()
    val history by env.store.history.collectAsStateWithLifecycle()
    val tasks by env.link.tasks.collectAsStateWithLifecycle()
    val title = when (kind) {
        ShelfKind.Installed -> R.string.on_your_zero
        ShelfKind.Saved -> R.string.saved
        ShelfKind.History -> R.string.history
        ShelfKind.Updates -> R.string.updates
    }
    Page(
        s(title), env.nav::back,
        action = {
            if (kind == ShelfKind.History && history.isNotEmpty()) Pill(s(R.string.clear), onClick = env.store::clearHistory)
        },
    ) {
        val byPkg = apps.associateBy { it.pkg }
        val list = when (kind) {
            ShelfKind.Installed -> installed.orEmpty().mapNotNull { byPkg[it.pkg] }
            ShelfKind.Saved -> saved.mapNotNull { byPkg[it] }
            ShelfKind.History -> history.mapNotNull { byPkg[it] }
            ShelfKind.Updates -> Store.updates(installed.orEmpty(), apps)
        }
        val others = if (kind == ShelfKind.Installed) installed.orEmpty().filter { it.pkg !in byPkg } else emptyList()
        if (list.isEmpty() && others.isEmpty()) {
            item {
                val offline = installed == null && (kind == ShelfKind.Installed || kind == ShelfKind.Updates)
                Empty(
                    R.drawable.ic_package, s(R.string.empty),
                    s(
                        when {
                            offline -> R.string.empty_offline
                            kind == ShelfKind.Saved -> R.string.empty_saved
                            kind == ShelfKind.History -> R.string.empty_history
                            kind == ShelfKind.Updates -> R.string.empty_updates
                            else -> R.string.empty_installed
                        },
                    ),
                )
            }
        }
        if (kind == ShelfKind.Updates && list.size > 1) {
            item {
                val open = list.filter { a -> tasks.none { it.pkg == a.pkg && !it.done } }
                Pill(s(R.string.update_all), Modifier.fillMaxWidth(), R.drawable.ic_refresh_cw, PillStyle.Solid, big = true, enabled = open.isNotEmpty()) {
                    open.take(30).forEach { env.link.install(it.pkg, it.title) } // the device keeps 32 in its queue
                }
            }
        }
        items(list, { it.pkg }) { AppCard(it) }
        if (others.isNotEmpty()) {
            item { Section(s(R.string.not_from_store)) }
            item {
                Panel(Modifier.fillMaxWidth(), pad = 0.dp) {
                    others.forEachIndexed { i, o ->
                        Line(
                            R.drawable.ic_package, c.blue, o.title.ifBlank { o.pkg }, "${o.pkg} ${o.version}", first = i == 0,
                            end = { if (o.removable) RemovePill(o.pkg, o.title.ifBlank { o.pkg }) },
                        )
                    }
                }
            }
        }
    }
}

@Composable
fun PastPicksScreen() {
    val env = LocalEnv.current
    val apps by env.store.apps.collectAsStateWithLifecycle()
    Page(s(R.string.past_picks), env.nav::back) {
        for (ago in 1..4) {
            item { Section(androidx.compose.ui.res.pluralStringResource(R.plurals.weeks_ago, ago, ago)) }
            items(Store.picks(apps, ago), { "$ago ${it.pkg}" }) { AppCard(it) }
        }
    }
}

@Composable
fun MakersScreen() {
    val env = LocalEnv.current
    val apps by env.store.apps.collectAsStateWithLifecycle()
    val makers = remember(apps) { apps.filter { it.author.github.isNotEmpty() }.groupBy { it.author.github }.values.sortedByDescending { it.size }.take(50) }
    Page(s(R.string.makers), env.nav::back) {
        item { T(s(R.string.makers_text), size = 13.sp, color = c.dim) }
        item {
            Panel(Modifier.fillMaxWidth(), pad = 0.dp) {
                makers.forEachIndexed { i, l ->
                    Row(
                        Modifier.fillMaxWidth().clickable { env.nav.open(Screen.Maker(l[0].author.github)) }.padding(horizontal = 14.dp, vertical = 10.dp),
                        Arrangement.spacedBy(12.dp), Alignment.CenterVertically,
                    ) {
                        T("${i + 1}", Modifier.width(26.dp), 16.sp, if (i < 3) c.amber else c.dim, FontWeight.Bold)
                        Initial(l[0].maker(), 34.dp)
                        Column(Modifier.weight(1f)) {
                            T(l[0].maker(), size = 15.sp, weight = FontWeight.Medium, lines = 1)
                            T(l.take(3).joinToString { it.title }, size = 12.sp, color = c.dim, lines = 1)
                        }
                        T("${l.size}", size = 15.sp, color = c.green, weight = FontWeight.SemiBold)
                    }
                }
            }
        }
    }
}

@Composable
fun MakerScreen(github: String) {
    val env = LocalEnv.current
    val apps by env.store.apps.collectAsStateWithLifecycle()
    val list = apps.filter { it.author.github == github }.sortedByDescending { it.updated_at }
    Page(list.firstOrNull()?.maker() ?: github, env.nav::back) { items(list, { it.pkg }) { AppCard(it) } }
}
