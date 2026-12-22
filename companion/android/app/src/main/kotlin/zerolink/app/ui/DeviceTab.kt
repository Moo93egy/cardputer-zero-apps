package zerolink.app.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import zerolink.app.Conn
import zerolink.app.R
import zerolink.app.bluetoothOn
import zerolink.app.errorText
import zerolink.app.taskText
import zerolink.core.Status
import zerolink.core.Transport
import zerolink.core.UnknownKeyException
import java.util.Locale

@Composable
fun DeviceTab() {
    val env = LocalEnv.current
    val context = LocalContext.current
    val device by env.link.device.collectAsStateWithLifecycle()
    val conn by env.link.conn.collectAsStateWithLifecycle()
    val status by env.link.status.collectAsStateWithLifecycle()
    var powerMenu by remember { mutableStateOf(false) }
    LazyColumn(Modifier.fillMaxWidth(), contentPadding = pagePadding(110.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        item { BigTitle(s(R.string.tab_device)) { Pill(s(R.string.scan), icon = R.drawable.ic_scan_line, onClick = env.scan) } }
        if (device == null && !bluetoothOn(context)) item { Strip(s(R.string.strip_bluetooth)) }
        val offline = conn as? Conn.Offline
        if (offline != null && device != null) {
            item {
                val unknown = offline.why is UnknownKeyException
                Strip(errorText(context, offline.why), s(if (unknown) R.string.scan else R.string.retry)) {
                    if (unknown) env.scan() else { env.allow(); env.link.retry() }
                }
            }
        }
        if (conn is Conn.Online && status?.ssid?.isEmpty() == true && status?.ip?.isEmpty() == true) {
            item { Strip(s(R.string.strip_no_wifi), s(R.string.set_up)) { env.nav.open(Screen.Wifi) } }
        }
        item { if (device == null) ConnectCard() else DeviceCard(device!!.name, conn, status) }
        item { Tasks() }
        item { Section(s(R.string.quick_start)) }
        item { QuickStart() }
        item { Section(s(R.string.tools)) }
        item {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                val nav = env.nav
                Pair2(
                    { Tool(R.drawable.ic_wifi, c.cyan, s(R.string.tool_wifi), status?.ssid?.takeIf { it.isNotEmpty() } ?: s(R.string.tool_wifi_sub), it) { nav.open(Screen.Wifi) } },
                    { Tool(R.drawable.ic_send, c.green, s(R.string.tool_send), s(R.string.tool_send_sub), it, env.sendFiles) },
                )
                Pair2(
                    { Tool(R.drawable.ic_cpu, c.purple, s(R.string.resources), s(R.string.resources_sub), it) { nav.open(Screen.Resources) } },
                    { Tool(R.drawable.ic_images, c.amber, s(R.string.tool_album), s(R.string.tool_album_sub), it) { nav.open(Screen.Album) } },
                )
                Pair2(
                    { Tool(R.drawable.ic_package, c.blue, s(R.string.tool_apps), s(R.string.tool_apps_sub), it) { nav.open(Screen.Shelf(ShelfKind.Installed)) } },
                    { Tool(R.drawable.ic_power, c.red, s(R.string.tool_power), s(R.string.tool_power_sub), it) { powerMenu = true } },
                )
            }
        }
    }
    if (powerMenu) PowerDialog { powerMenu = false }
}

@Composable
private fun Pair2(a: @Composable (Modifier) -> Unit, b: @Composable (Modifier) -> Unit) = Row(
    Modifier.height(IntrinsicSize.Min), Arrangement.spacedBy(10.dp),
) {
    a(Modifier.weight(1f).fillMaxHeight())
    b(Modifier.weight(1f).fillMaxHeight())
}

@Composable
private fun Tool(icon: Int, color: Color, title: String, sub: String, modifier: Modifier, onClick: () -> Unit) = Panel(modifier, onClick = onClick) {
    IconTile(icon, color)
    T(title, Modifier.padding(top = 10.dp), 15.sp, weight = FontWeight.SemiBold, lines = 1)
    T(sub, size = 12.sp, color = c.dim, lines = 2)
}

@Composable
private fun ConnectCard() {
    val env = LocalEnv.current
    HeroPanel {
        ZeroPicture(Modifier.fillMaxWidth().height(150.dp), live = false)
        T(s(R.string.connect_title), Modifier.fillMaxWidth().padding(top = 12.dp), 20.sp, weight = FontWeight.Bold, align = TextAlign.Center)
        T(s(R.string.connect_text), Modifier.fillMaxWidth().padding(top = 4.dp, bottom = 14.dp), 13.sp, c.dim, align = TextAlign.Center)
        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            Pill(s(R.string.scan_qr), Modifier.weight(1f), R.drawable.ic_scan_line, PillStyle.Solid, big = true, onClick = env.scan)
            Pill(s(R.string.guide), style = PillStyle.Grey, big = true) { env.nav.open(Screen.Guide) }
        }
    }
}

@Composable
private fun DeviceCard(name: String, conn: Conn, st: Status?) {
    val online = conn is Conn.Online
    val nav = LocalEnv.current.nav
    HeroPanel {
        ZeroPicture(Modifier.fillMaxWidth().height(130.dp), live = online)
        Row(Modifier.fillMaxWidth().padding(top = 12.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                T(name, size = 20.sp, weight = FontWeight.Bold, lines = 1)
                Row(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalAlignment = Alignment.CenterVertically) {
                    Box(Modifier.size(8.dp).clip(CircleShape).background(if (online) c.green else if (conn is Conn.Offline) c.red else c.amber))
                    T(
                        when (conn) {
                            is Conn.Online -> s(if (conn.kind == Transport.Kind.Wifi) R.string.online_wifi else R.string.online_bluetooth)
                            is Conn.Offline -> s(R.string.offline)
                            else -> s(R.string.connecting)
                        },
                        size = 13.sp, color = c.dim, lines = 2,
                    )
                }
            }
            if (st != null && st.battery >= 0) {
                Ic(R.drawable.ic_battery, if (st.battery > 20) c.green else c.red, 20.dp)
                T(" ${st.battery}%" + if (st.charging) " ⚡" else "", size = 14.sp, weight = FontWeight.SemiBold)
            }
        }
        if (st != null) {
            Row(Modifier.fillMaxWidth().padding(top = 12.dp).height(IntrinsicSize.Min), Arrangement.spacedBy(8.dp)) {
                Meter(R.drawable.ic_hard_drive, s(R.string.disk), s(R.string.free, size(st.diskFree)), st.diskFree, st.diskTotal, Modifier.weight(1f).fillMaxHeight())
                Meter(R.drawable.ic_memory_stick, s(R.string.memory), s(R.string.free, size(st.memFree)), st.memFree, st.memTotal, Modifier.weight(1f).fillMaxHeight())
                Column(Modifier.weight(1f).fillMaxHeight().clip(RoundedCornerShape(10.dp)).background(c.raised).padding(10.dp)) {
                    Label(R.drawable.ic_thermometer, s(R.string.temperature))
                    T(if (st.temp > 0) "%.0f °C".format(Locale.ROOT, st.temp) else "–", size = 14.sp, weight = FontWeight.SemiBold, lines = 1)
                }
            }
            Row(Modifier.fillMaxWidth().padding(top = 8.dp).height(IntrinsicSize.Min), Arrangement.spacedBy(8.dp)) {
                val cell = Modifier.weight(1f).fillMaxHeight()
                Meter(R.drawable.ic_cpu, s(R.string.processor), if (st.cpu >= 0) "${st.cpu}%" else "–", 100L - st.cpu, if (st.cpu >= 0) 100 else 0, cell)
                Meter(
                    R.drawable.ic_layout_grid, s(R.string.swap), if (st.swapTotal > 0) s(R.string.free, size(st.swapFree)) else "–", st.swapFree, st.swapTotal, cell,
                )
                Meter(R.drawable.ic_history, s(R.string.uptime), duration(st.uptime), 0, 0, cell)
            }
            Row(
                Modifier.fillMaxWidth().padding(top = 6.dp).clip(RoundedCornerShape(10.dp)).clickable { nav.open(Screen.Resources) }.padding(vertical = 8.dp),
                Arrangement.spacedBy(6.dp), Alignment.CenterVertically,
            ) {
                T(listOf(st.os, st.ip).filter { it.isNotEmpty() }.joinToString(" · "), Modifier.weight(1f), 12.sp, c.faint, lines = 2)
                T(s(R.string.details), size = 13.sp, color = c.green, weight = FontWeight.SemiBold)
                Chevron(tint = c.green, size = 15.dp)
            }
        }
    }
}

@Composable
private fun Label(icon: Int, text: String) = Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
    Ic(icon, c.dim, 13.dp)
    T(text, size = 11.sp, color = c.dim, lines = 1)
}

@Composable
fun Meter(icon: Int, label: String, value: String, left: Long, total: Long, modifier: Modifier) = Column(
    modifier.clip(RoundedCornerShape(10.dp)).background(c.raised).padding(10.dp),
) {
    Label(icon, label)
    T(value, size = 14.sp, weight = FontWeight.SemiBold, lines = 2)
    if (total > 0) {
        LinearProgressIndicator(
            { 1f - left.toFloat() / total }, Modifier.fillMaxWidth().padding(top = 5.dp).height(3.dp), if (left * 100 < total * 15) c.amber else c.green, c.line, gapSize = 0.dp, drawStopIndicator = {},
        )
    }
}

@Composable
private fun HeroPanel(content: @Composable ColumnScope.() -> Unit) {
    val shape = RoundedCornerShape(20.dp)
    Column(
        Modifier.fillMaxWidth().clip(shape).background(c.card)
            .background(Brush.verticalGradient(listOf(c.green.copy(alpha = if (c.dark) 0.13f else 0.10f), Color.Transparent)))
            .border(1.dp, c.line, shape).padding(16.dp),
        content = content,
    )
}

/** Our own drawing of the device: a small screen above a keyboard. */
@Composable
fun ZeroPicture(modifier: Modifier, live: Boolean) {
    val p = c
    androidx.compose.foundation.Canvas(modifier) {
        val h = size.height
        val w = h * 1.5f
        val x = (size.width - w) / 2
        for (i in 1..3) {
            drawCircle(p.green.copy(alpha = 0.16f / i), h * (0.52f + 0.16f * i), Offset(size.width / 2, h / 2), style = Stroke(1.5.dp.toPx()))
        }
        box(Color(0xFF2A2E2C), x, 0f, w, h, h * 0.09f)
        box(Color(0xFF3A403D), x + h * 0.02f, h * 0.02f, w - h * 0.04f, h * 0.93f, h * 0.08f)
        box(Color(0xFF050807), x + h * 0.1f, h * 0.09f, w * 0.68f, h * 0.44f, h * 0.03f)
        val sx = x + h * 0.15f
        if (live) {
            val levels = listOf(0.35f, 0.6f, 0.45f, 0.8f, 0.55f, 0.95f, 0.7f)
            levels.forEachIndexed { i, l -> box(p.green, sx + i * h * 0.12f, h * (0.48f - 0.3f * l), h * 0.075f, h * 0.3f * l, h * 0.015f) }
        } else {
            listOf(0.55f, 0.8f, 0.4f).forEachIndexed { i, l -> box(Color(0xFF1D5A38), sx, h * (0.17f + 0.11f * i), h * l, h * 0.05f, h * 0.02f) }
        }
        box(Color(0xFF20E47C), x + w - h * 0.3f, h * 0.13f, h * 0.15f, h * 0.15f, h * 0.04f)
        for (row in 0..3) for (col in 0..11) {
            box(
                if (row == 3 && col == 11) Color(0xFFFFB547) else Color(0xFFD9DEDA),
                x + h * 0.1f + col * (w - h * 0.2f) / 12f, h * (0.59f + row * 0.088f), (w - h * 0.2f) / 12f - h * 0.022f, h * 0.064f, h * 0.014f,
            )
        }
    }
}

private fun DrawScope.box(color: Color, x: Float, y: Float, w: Float, h: Float, r: Float) =
    drawRoundRect(color, Offset(x, y), Size(w, h), CornerRadius(r))

/** What is being sent or installed. */
@Composable
fun Tasks() {
    val env = LocalEnv.current
    val context = LocalContext.current
    val tasks by env.link.tasks.collectAsStateWithLifecycle()
    if (tasks.isEmpty()) return
    Panel(Modifier.fillMaxWidth(), line = c.tintLine) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            T(s(R.string.activity), Modifier.weight(1f), 15.sp, weight = FontWeight.Bold)
            if (tasks.any { it.done }) T(s(R.string.clear), Modifier.clickable { env.link.clearFinished() }.padding(4.dp), 13.sp, c.green)
        }
        // The running one first, then those that wait in their order, then the finished ones.
        val (done, open) = tasks.partition { it.done }
        val list = open.sortedBy { it.waiting } + done.reversed()
        for (t in list.take(6)) {
            Column(Modifier.padding(top = 10.dp)) {
                T(t.title, size = 14.sp, weight = FontWeight.Medium, lines = 1)
                T(taskText(context, t), size = 12.sp, color = if (t.error != null) c.red else if (t.done) c.green else c.dim, lines = 3)
                if (!t.done && !t.waiting) Progress(t.percent)
            }
        }
        if (list.size > 6) T(s(R.string.tasks_more, list.size - 6), Modifier.padding(top = 10.dp), 12.sp, c.dim)
    }
}

@Composable
fun Progress(percent: Int) {
    val m = Modifier.fillMaxWidth().padding(top = 6.dp).height(4.dp)
    if (percent < 0) LinearProgressIndicator(m, c.green, c.line, gapSize = 0.dp)
    else LinearProgressIndicator({ percent / 100f }, m, c.green, c.line, gapSize = 0.dp, drawStopIndicator = {})
}

@Composable
fun Bar(part: Float, color: Color) = LinearProgressIndicator(
    { part.coerceIn(0f, 1f) }, Modifier.fillMaxWidth().padding(bottom = 6.dp).height(4.dp), color, c.line, gapSize = 0.dp, drawStopIndicator = {},
)

@Composable
private fun QuickStart() {
    val env = LocalEnv.current
    Row(Modifier.horizontalScroll(rememberScrollState()).height(IntrinsicSize.Min), Arrangement.spacedBy(10.dp)) {
        Step("1", R.drawable.ic_wifi, c.cyan, s(R.string.quick_wifi), s(R.string.quick_wifi_sub)) { env.nav.open(Screen.Wifi) }
        Step("2", R.drawable.ic_download, c.green, s(R.string.quick_apps), s(R.string.quick_apps_sub)) { env.nav.home(1) }
        Step("3", R.drawable.ic_cpu, c.purple, s(R.string.quick_resources), s(R.string.quick_resources_sub)) { env.nav.open(Screen.Resources) }
        Step("4", R.drawable.ic_send, c.amber, s(R.string.quick_share), s(R.string.quick_share_sub)) { env.nav.open(Screen.Guide) }
    }
}

@Composable
private fun Step(number: String, icon: Int, color: Color, title: String, sub: String, onClick: () -> Unit) = Panel(
    Modifier.width(172.dp).fillMaxHeight(), pad = 0.dp, onClick = onClick,
) {
    Box(
        Modifier.fillMaxWidth().height(84.dp).background(Brush.linearGradient(listOf(color.copy(alpha = 0.30f), color.copy(alpha = 0.05f)))),
        Alignment.Center,
    ) {
        T(number, Modifier.align(Alignment.TopStart).padding(10.dp), 13.sp, color, FontWeight.Bold)
        Ic(icon, color, 36.dp)
    }
    Column(Modifier.padding(12.dp)) {
        T(title, size = 14.sp, weight = FontWeight.SemiBold, lines = 1)
        T(sub, size = 12.sp, color = c.dim, lines = 3)
    }
}

@Composable
fun duration(seconds: Long): String = when {
    seconds >= 86_400 -> s(R.string.days_hours, seconds / 86_400, seconds % 86_400 / 3_600)
    seconds >= 3_600 -> s(R.string.hours_minutes, seconds / 3_600, seconds % 3_600 / 60)
    else -> s(R.string.minutes, seconds / 60)
}

/** Sizes the way people read them. */
fun size(b: Long): String = when {
    b >= 1L shl 30 -> "%.1f GB".format(Locale.ROOT, b / (1 shl 30).toDouble())
    b >= 1L shl 20 -> "%.1f MB".format(Locale.ROOT, b / (1 shl 20).toDouble())
    b >= 1L shl 10 -> "%.0f KB".format(Locale.ROOT, b / 1024.0)
    else -> "$b B"
}
