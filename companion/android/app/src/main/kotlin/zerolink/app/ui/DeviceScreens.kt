package zerolink.app.ui

import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Checkbox
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.produceState
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import coil3.compose.AsyncImage
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import zerolink.app.Conn
import zerolink.app.PasswordAsk
import zerolink.app.Pictures
import zerolink.app.R
import zerolink.app.UserException
import zerolink.app.errorText
import zerolink.core.Badge
import zerolink.core.DeviceException
import zerolink.core.Network
import zerolink.core.PhoneInfo
import java.io.IOException

@Composable
fun WifiScreen() {
    val env = LocalEnv.current
    val context = LocalContext.current
    val status by env.link.status.collectAsStateWithLifecycle()
    var networks by remember { mutableStateOf<List<Network>?>(null) }
    var error by remember { mutableStateOf<String?>(null) }
    var round by remember { mutableIntStateOf(0) }
    var asking by remember { mutableStateOf<Network?>(null) }
    var other by remember { mutableStateOf(false) }
    LaunchedEffect(round) {
        error = null
        networks = null
        try {
            networks = env.link.use { it.scanWifi() }.sortedWith(compareByDescending<Network> { it.active }.thenByDescending { it.signal })
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            error = errorText(context, e)
        }
    }
    val done = s(R.string.wifi_done)
    fun join(ssid: String, psk: String, hidden: Boolean) = env.nav.run(context, "wifi", done) {
        try {
            env.link.withPassword { sudo -> env.link.use { it.connectWifi(ssid, psk, hidden, sudo) } }
        } catch (e: DeviceException) {
            throw e
        } catch (e: UserException) {
            throw e
        } catch (_: IOException) { // the old network took the connection with it
            throw UserException(R.string.error_wifi_switching)
        }
        round++
    }
    Page(
        s(R.string.tool_wifi), env.nav::back,
        action = { Pill(s(R.string.refresh), icon = R.drawable.ic_rotate_cw, busy = networks == null && error == null) { round++ } },
    ) {
        item {
            Panel(Modifier.fillMaxWidth(), c.tint, c.tintLine) {
                val ssid = status?.ssid.orEmpty()
                T(if (ssid.isEmpty()) s(R.string.wifi_none) else s(R.string.wifi_on, ssid), size = 15.sp, weight = FontWeight.SemiBold)
                T(s(R.string.wifi_text), size = 13.sp, color = c.dim)
            }
        }
        if (error != null) item { Strip(error!!, s(R.string.retry)) { round++ } }
        if (networks == null && error == null) item { Wait() }
        val list = networks
        if (list != null) {
            item {
                Panel(Modifier.fillMaxWidth(), pad = 0.dp) {
                    list.forEachIndexed { i, n ->
                        val sub = when {
                            n.active -> s(R.string.wifi_connected)
                            n.security == "enterprise" -> s(R.string.wifi_enterprise)
                            n.saved -> s(R.string.wifi_saved)
                            n.security == "open" -> s(R.string.wifi_open)
                            else -> s(R.string.wifi_secured)
                        }
                        val strength = if (n.signal > 65) c.green else if (n.signal > 35) c.amber else c.red
                        Line(
                            R.drawable.ic_wifi, strength, n.ssid, sub, "${n.signal}%", first = i == 0,
                            end = { if (n.active) Ic(R.drawable.ic_check, c.green, 18.dp) else if (n.security != "open") Ic(R.drawable.ic_lock, c.faint, 15.dp) },
                            onClick = if (n.active || n.security == "enterprise") null else ({ if (n.saved || n.security == "open") join(n.ssid, "", false) else asking = n }),
                        )
                    }
                }
            }
            item { Pill(s(R.string.wifi_other), Modifier.fillMaxWidth(), R.drawable.ic_plus, PillStyle.Grey) { other = true } }
        }
    }
    asking?.let { n -> WifiDialog(n.ssid, { asking = null }) { _, psk, _ -> asking = null; join(n.ssid, psk, false) } }
    if (other) WifiDialog(null, { other = false }) { ssid, psk, hidden -> other = false; join(ssid, psk, hidden) }
}

@Composable
private fun WifiDialog(name: String?, close: () -> Unit, join: (String, String, Boolean) -> Unit) {
    var ssid by rememberSaveable { mutableStateOf(name.orEmpty()) }
    var psk by remember { mutableStateOf("") }
    var hidden by rememberSaveable { mutableStateOf(false) }
    val ok = ssid.isNotBlank() && (psk.length >= 8 || (name == null && psk.isEmpty()))
    Dialog(name ?: s(R.string.wifi_other), s(R.string.connect), ok, close, { join(ssid, psk, hidden) }) {
        if (name == null) Field(ssid, { ssid = it }, s(R.string.wifi_name))
        Secret(psk, { psk = it }, s(R.string.wifi_password))
        if (name == null) {
            Row(Modifier.clickable { hidden = !hidden }, verticalAlignment = Alignment.CenterVertically) {
                Checkbox(hidden, { hidden = it })
                T(s(R.string.wifi_hidden))
            }
        }
    }
}

@Composable
private fun Secret(value: String, onChange: (String) -> Unit, label: String, error: String? = null) {
    var show by remember { mutableStateOf(false) }
    Field(
        value, onChange, label, transform = if (show) VisualTransformation.None else PasswordVisualTransformation(),
        keyboard = KeyboardOptions(keyboardType = KeyboardType.Password, autoCorrectEnabled = false), error = error,
        trailing = {
            Ic(if (show) R.drawable.ic_eye_off else R.drawable.ic_eye, c.dim, 20.dp, Modifier.clickable { show = !show }, s(R.string.show_password))
        },
    )
}

@Composable
fun Dialog(title: String, yes: String, ok: Boolean, close: () -> Unit, confirm: () -> Unit, content: @Composable () -> Unit) = AlertDialog(
    onDismissRequest = close,
    confirmButton = { TextButton(confirm, enabled = ok) { Text(yes, fontWeight = FontWeight.SemiBold) } },
    dismissButton = { TextButton(close) { Text(s(R.string.cancel), color = c.dim) } },
    title = { Text(title) },
    text = { Column(verticalArrangement = Arrangement.spacedBy(10.dp)) { content() } },
    containerColor = c.card,
)

/** Asks for the password of the device's user. It goes to the device over the encrypted connection and is not kept here. */
@Composable
fun PasswordDialog(ask: PasswordAsk) {
    var text by remember(ask) { mutableStateOf("") }
    Dialog(s(R.string.password_title), s(R.string.next), text.isNotEmpty(), { ask.answer.complete(null) }, { ask.answer.complete(text) }) {
        T(s(R.string.password_text), size = 14.sp, color = c.dim)
        Secret(text, { text = it }, s(R.string.password), if (ask.wrong && text.isEmpty()) s(R.string.error_password) else null)
    }
}

@Composable
fun PowerDialog(close: () -> Unit) {
    val env = LocalEnv.current
    val context = LocalContext.current
    val done = s(R.string.power_done)
    fun go(action: String) {
        close()
        env.nav.run(context, "power", done) { env.link.withPassword { sudo -> env.link.use { it.power(action, sudo) } } }
    }
    AlertDialog(
        onDismissRequest = close,
        confirmButton = { TextButton(close) { Text(s(R.string.cancel), color = c.dim) } },
        title = { Text(s(R.string.tool_power)) },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Pill(s(R.string.restart), Modifier.fillMaxWidth(), R.drawable.ic_rotate_cw, PillStyle.Tint, big = true) { go("reboot") }
                Pill(s(R.string.power_off), Modifier.fillMaxWidth(), R.drawable.ic_power, PillStyle.Grey, big = true) { go("poweroff") }
            }
        },
        containerColor = c.card,
    )
}

@Composable
fun BadgeScreen() {
    val env = LocalEnv.current
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    var badge by remember { mutableStateOf(Pictures.badge(context)) }
    var style by remember { mutableIntStateOf(Pictures.style(context)) }
    var photo by remember { mutableIntStateOf(0) } // counts changes of the photo
    val unreadable = s(R.string.error_picture)
    val picker = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri ->
        if (uri != null) {
            scope.launch {
                try {
                    Pictures.setPhoto(context, uri)
                    photo++
                } catch (_: IOException) {
                    env.nav.notice = unreadable
                }
            }
        }
    }
    val picture by produceState<android.graphics.Bitmap?>(null, badge, style, photo) {
        value = withContext(Dispatchers.Default) { Pictures.drawBadge(context, badge, style) }
    }
    fun edit(b: Badge) {
        badge = b
        Pictures.keep(context, b, style)
    }
    val done = s(R.string.badge_sent)
    Page(s(R.string.tool_badge), env.nav::back) {
        item {
            Box(Modifier.fillMaxWidth().aspectRatio(320f / 170f).clip(CardShape).background(Color.Black).border(1.dp, c.line, CardShape)) {
                picture?.let { Image(it.asImageBitmap(), s(R.string.badge_preview), Modifier.fillMaxSize()) }
            }
        }
        item {
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically) {
                Pictures.styles.forEachIndexed { i, st ->
                    Box(
                        Modifier.size(34.dp).clip(CircleShape).background(Color(st.accent)).border(if (i == style) 3.dp else 0.dp, if (i == style) c.text else Color.Transparent, CircleShape)
                            .clickable { style = i; Pictures.keep(context, badge, i) },
                    )
                }
                Box(Modifier.weight(1f))
                Pill(s(R.string.photo), icon = R.drawable.ic_images) { picker.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly)) }
            }
        }
        item { Field(badge.name, { edit(badge.copy(name = it.take(40))) }, s(R.string.badge_name)) }
        item { Field(badge.title, { edit(badge.copy(title = it.take(60))) }, s(R.string.badge_title)) }
        item { Field(badge.bio, { edit(badge.copy(bio = it.take(160))) }, s(R.string.badge_bio), single = false) }
        item {
            Pill(
                s(R.string.badge_send), Modifier.fillMaxWidth(), R.drawable.ic_send, PillStyle.Solid, big = true,
                enabled = badge.name.isNotBlank(), busy = env.nav.busy == "badge",
            ) {
                env.nav.run(context, "badge", done) {
                    val jpeg = withContext(Dispatchers.Default) { Pictures.jpeg(Pictures.drawBadge(context, badge, style)) }
                    env.link.sendPicture("badge", jpeg)
                    env.link.use { it.setBadge(badge.name, badge.title, badge.bio) }
                }
            }
        }
        item { T(s(R.string.badge_hint), size = 13.sp, color = c.dim) }
    }
}

@Composable
fun AlbumScreen() {
    val env = LocalEnv.current
    val context = LocalContext.current
    val device by env.link.device.collectAsStateWithLifecycle()
    var ids by remember { mutableStateOf<List<String>?>(null) }
    var round by remember { mutableIntStateOf(0) }
    var error by remember { mutableStateOf<String?>(null) }
    LaunchedEffect(round) {
        try {
            ids = env.link.use { it.badge() }.album
            error = null
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            error = errorText(context, e)
        }
    }
    val done = s(R.string.album_sent)
    val picker = rememberLauncherForActivityResult(ActivityResultContracts.PickMultipleVisualMedia(20)) { uris: List<Uri> ->
        if (uris.isNotEmpty()) {
            env.nav.run(context, "album", done) {
                try {
                    for (u in uris) {
                        val jpeg = Pictures.forScreen(context, u)
                        val id = env.link.sendPicture("album", jpeg)
                        if (id != null) Pictures.thumb(context, device?.id.orEmpty(), id).apply { parentFile?.mkdirs() }.writeBytes(jpeg)
                    }
                } finally {
                    round++
                }
            }
        }
    }
    Page(s(R.string.tool_album), env.nav::back) {
        item { T(s(R.string.album_text), size = 14.sp, color = c.dim) }
        item {
            Pill(s(R.string.album_add), Modifier.fillMaxWidth(), R.drawable.ic_plus, PillStyle.Solid, big = true, busy = env.nav.busy == "album") {
                picker.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly))
            }
        }
        if (error != null) item { Strip(error!!, s(R.string.retry)) { round++ } }
        val list = ids
        if (list == null && error == null) item { Wait() }
        if (list != null && list.isEmpty()) item { Empty(R.drawable.ic_images, s(R.string.empty), s(R.string.album_empty)) }
        list.orEmpty().reversed().chunked(2).forEach { row ->
            item(row[0]) {
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    for (id in row) {
                        Box(Modifier.weight(1f).aspectRatio(320f / 170f).clip(CardShape).background(c.raised).border(1.dp, c.line, CardShape)) {
                            Ic(R.drawable.ic_images, c.faint, 28.dp, Modifier.align(Alignment.Center))
                            AsyncImage(Pictures.thumb(context, device?.id.orEmpty(), id), null, Modifier.fillMaxSize(), contentScale = ContentScale.Crop)
                            Box(
                                Modifier.align(Alignment.TopEnd).padding(6.dp).size(32.dp).clip(CircleShape).background(Color(0xB3000000)).clickable {
                                    env.nav.run(context, "remove") {
                                        env.link.use { it.removePhoto(id) }
                                        round++
                                    }
                                },
                                Alignment.Center,
                            ) { Ic(R.drawable.ic_trash_2, Color.White, 16.dp, label = s(R.string.remove)) }
                        }
                    }
                    if (row.size == 1) Box(Modifier.weight(1f))
                }
            }
        }
    }
}

@Composable
fun PhonesScreen() {
    val env = LocalEnv.current
    val context = LocalContext.current
    val devices by env.link.devices.collectAsStateWithLifecycle()
    val current by env.link.device.collectAsStateWithLifecycle()
    val conn by env.link.conn.collectAsStateWithLifecycle()
    var phones by remember { mutableStateOf<List<PhoneInfo>>(emptyList()) }
    var round by remember { mutableIntStateOf(0) }
    LaunchedEffect(round, conn) {
        phones = if (conn !is Conn.Online) emptyList() else try {
            env.link.use { it.phones() }
        } catch (_: IOException) {
            emptyList()
        }
    }
    Page(s(R.string.devices), env.nav::back, { Pill(s(R.string.scan), icon = R.drawable.ic_scan_line, onClick = env.scan) }) {
        if (devices.isEmpty()) {
            item { Empty(R.drawable.ic_smartphone, s(R.string.connect_title), s(R.string.connect_text)) }
            return@Page
        }
        item {
            Panel(Modifier.fillMaxWidth(), pad = 0.dp) {
                devices.forEachIndexed { i, d ->
                    Line(
                        R.drawable.ic_smartphone, if (d.id == current?.id) c.green else c.dim, d.name, d.bluetoothName, first = i == 0,
                        end = { Pill(s(R.string.forget), style = PillStyle.Grey) { env.nav.run(context, "forget") { env.link.forget(d) } } },
                        onClick = { env.link.select(d) },
                    )
                }
            }
        }
        if (phones.isNotEmpty()) {
            item { Section(s(R.string.phones)) }
            item { T(s(R.string.phones_text), size = 13.sp, color = c.dim) }
            item {
                Panel(Modifier.fillMaxWidth(), pad = 0.dp) {
                    phones.forEachIndexed { i, p ->
                        Line(
                            R.drawable.ic_smartphone, c.cyan, p.name, if (p.self) s(R.string.this_phone) else null, first = i == 0,
                            end = {
                                if (!p.self) {
                                    Pill(s(R.string.remove), style = PillStyle.Grey) {
                                        env.nav.run(context, "phone") {
                                            env.link.use { it.removePhone(p.id) }
                                            round++
                                        }
                                    }
                                }
                            },
                        )
                    }
                }
            }
        }
    }
}

@Composable
fun SendScreen(files: List<Uri>) {
    val env = LocalEnv.current
    val device by env.link.device.collectAsStateWithLifecycle()
    Page(s(R.string.tool_send), env.nav::back) {
        item { T(s(R.string.send_text, device?.name ?: s(R.string.tab_device)), size = 14.sp, color = c.dim) }
        item {
            Panel(Modifier.fillMaxWidth(), pad = 0.dp) {
                files.forEachIndexed { i, u ->
                    val (name, size) = remember(u) { env.link.nameOf(u) }
                    val deb = name.endsWith(".deb", true)
                    Line(
                        if (deb) R.drawable.ic_package else R.drawable.ic_send, if (deb) c.green else c.cyan, name,
                        listOfNotNull(size.takeIf { it >= 0 }?.let { size(it) }, if (deb) s(R.string.send_deb) else null).joinToString(" · "), first = i == 0,
                    )
                }
            }
        }
        item {
            Pill(s(if (device == null) R.string.scan_qr else R.string.send), Modifier.fillMaxWidth(), R.drawable.ic_send, PillStyle.Solid, big = true) {
                if (device == null) {
                    env.scan()
                } else {
                    files.forEach(env.link::send)
                    env.nav.home(0)
                }
            }
        }
    }
}
