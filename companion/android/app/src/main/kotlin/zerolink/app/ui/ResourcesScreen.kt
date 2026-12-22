package zerolink.app.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.compose.LocalLifecycleOwner
import androidx.lifecycle.repeatOnLifecycle
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.delay
import zerolink.app.R
import zerolink.app.errorText
import zerolink.core.DeviceException
import zerolink.core.Details
import zerolink.core.Status
import java.util.Locale

/** What the Zero is made of and busy with. It is asked again every few seconds while this is open. */
@Composable
fun ResourcesScreen() {
    val env = LocalEnv.current
    val context = LocalContext.current
    val life = LocalLifecycleOwner.current
    var now by remember { mutableStateOf<Pair<Status, Details>?>(null) }
    var error by remember { mutableStateOf<String?>(null) }
    var round by remember { mutableIntStateOf(0) }
    LaunchedEffect(round) {
        life.repeatOnLifecycle(Lifecycle.State.STARTED) {
            while (true) {
                try {
                    now = env.link.use { it.status() to it.details() }
                    error = null
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    error = errorText(context, e)
                    if (e is DeviceException) break // asking again does not help
                }
                delay(3_000)
            }
        }
    }
    Page(s(R.string.resources), env.nav::back) {
        if (error != null) item { Strip(error!!, s(R.string.retry)) { round++ } }
        val (st, d) = now ?: run {
            if (error == null) item { Wait() }
            return@Page
        }
        item {
            Row(Modifier.height(IntrinsicSize.Min), Arrangement.spacedBy(8.dp)) {
                val cell = Modifier.weight(1f).fillMaxHeight()
                Meter(R.drawable.ic_package, s(R.string.packages), "${d.packages}", 0, 0, cell)
                Meter(R.drawable.ic_layout_grid, s(R.string.tab_apps), "${d.apps}", 0, 0, cell)
                Meter(R.drawable.ic_history, s(R.string.uptime), duration(st.uptime), 0, 0, cell)
            }
        }
        item {
            Group(R.string.processor) {
                Usage(s(R.string.load_now), if (st.cpu >= 0) "${st.cpu}%" else "–", st.cpu / 100f)
                Fact(s(R.string.load_average), d.load.joinToString("  ") { "%.2f".format(Locale.ROOT, it) })
                Fact(s(R.string.cores), "${d.cores}")
                if (d.freq > 0) Fact(s(R.string.speed), if (d.freqMax > 0) "${d.freq} / ${d.freqMax} MHz" else "${d.freq} MHz")
                if (st.temp > 0) Fact(s(R.string.temperature), "%.1f °C".format(Locale.ROOT, st.temp))
                Fact(s(R.string.processes), "${d.processes}")
            }
        }
        item {
            Group(R.string.memory) {
                Usage(s(R.string.memory), used(st.memTotal - st.memFree, st.memTotal), part(st.memFree, st.memTotal))
                if (st.swapTotal > 0) Usage(s(R.string.swap), used(st.swapTotal - st.swapFree, st.swapTotal), part(st.swapFree, st.swapTotal))
                else Fact(s(R.string.swap), "–")
            }
        }
        if (d.top.isNotEmpty()) {
            item {
                Group(R.string.top_memory) {
                    val most = d.top.first().memory.coerceAtLeast(1)
                    for (p in d.top) Usage(p.name, size(p.memory), p.memory.toFloat() / most, false)
                }
            }
        }
        item {
            Group(R.string.disk) {
                for (x in d.disks) Usage(if (x.path == "/") s(R.string.system_disk) else x.path.substringAfterLast('/'), used(x.total - x.free, x.total), part(x.free, x.total))
            }
        }
        item {
            Group(R.string.perm_network) {
                Fact(s(R.string.tool_wifi), if (st.ssid.isEmpty()) "–" else if (st.signal > 0) "${st.ssid} (${st.signal}%)" else st.ssid)
                Fact(s(R.string.ip_address), st.ip.ifEmpty { "–" })
                Fact(s(R.string.received), size(d.received))
                Fact(s(R.string.sent), size(d.sent))
            }
        }
        item {
            Group(R.string.system) {
                if (st.battery >= 0) Fact(s(R.string.battery), "${st.battery}%" + (if (st.charging) " ⚡" else "") + if (d.volts > 0) "  %.2f V".format(Locale.ROOT, d.volts) else "")
                if (st.model.isNotEmpty()) Fact(s(R.string.model), st.model)
                Fact(s(R.string.os), st.os)
                Fact(s(R.string.kernel), d.kernel)
                Fact("ZeroLink", st.version)
            }
        }
    }
}

@Composable
private fun used(used: Long, total: Long) = s(R.string.used_of, size(used), size(total))
private fun part(free: Long, total: Long) = if (total > 0) 1f - free.toFloat() / total else 0f

@Composable
private fun Group(title: Int, content: @Composable () -> Unit) = Panel(Modifier.fillMaxWidth()) {
    T(s(title), Modifier.padding(bottom = 6.dp), 16.sp, weight = FontWeight.SemiBold)
    content()
}

/** A line with a bar below it, which warns when it is nearly full. */
@Composable
private fun Usage(name: String, value: String, part: Float, warn: Boolean = true) {
    Fact(name, value)
    Bar(part, if (warn && part > 0.85f) c.amber else c.green)
}
