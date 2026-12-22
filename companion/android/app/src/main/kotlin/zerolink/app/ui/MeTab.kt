package zerolink.app.ui

import android.content.Intent
import android.os.Build
import android.provider.Settings
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.material3.Switch
import androidx.compose.material3.SwitchDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.net.toUri
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import zerolink.app.BuildConfig
import zerolink.app.Look
import zerolink.app.R
import zerolink.app.Store

@Composable
fun MeTab(askNotifications: () -> Unit) {
    val env = LocalEnv.current
    val nav = env.nav
    val context = LocalContext.current
    val apps by env.store.apps.collectAsStateWithLifecycle()
    val installed by env.link.installed.collectAsStateWithLifecycle()
    val saved by env.store.saved.collectAsStateWithLifecycle()
    val history by env.store.history.collectAsStateWithLifecycle()
    val devices by env.link.devices.collectAsStateWithLifecycle()
    val look by env.settings.look.collectAsStateWithLifecycle()
    val notify by env.settings.notifyUpdates.collectAsStateWithLifecycle()
    val updates = remember(apps, installed) { Store.updates(installed.orEmpty(), apps).size }
    LazyColumn(Modifier.fillMaxWidth(), contentPadding = pagePadding(110.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
        item { BigTitle(s(R.string.tab_me)) }
        item {
            Panel(Modifier.fillMaxWidth(), c.tint, c.tintLine, 16.dp) {
                Row(horizontalArrangement = Arrangement.spacedBy(14.dp), verticalAlignment = Alignment.CenterVertically) {
                    IconTile(R.drawable.ic_id_card, c.green, 52.dp)
                    Column(Modifier.weight(1f)) {
                        T(s(R.string.badge_card), size = 17.sp, weight = FontWeight.Bold)
                        T(s(R.string.badge_card_text), size = 13.sp, color = c.dim)
                    }
                }
                Pill(s(R.string.badge_edit), Modifier.fillMaxWidth().padding(top = 14.dp), R.drawable.ic_pencil, PillStyle.Solid, big = true) { nav.open(Screen.Badge) }
            }
        }
        item {
            Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    Tile(R.drawable.ic_package, c.green, s(R.string.my_apps), installed?.size, Modifier.weight(1f)) { nav.open(Screen.Shelf(ShelfKind.Installed)) }
                    Tile(R.drawable.ic_refresh_cw, c.cyan, s(R.string.updates), updates.takeIf { installed != null }, Modifier.weight(1f)) { nav.open(Screen.Shelf(ShelfKind.Updates)) }
                }
                Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                    Tile(R.drawable.ic_heart, c.red, s(R.string.saved), saved.size, Modifier.weight(1f)) { nav.open(Screen.Shelf(ShelfKind.Saved)) }
                    Tile(R.drawable.ic_history, c.amber, s(R.string.history), history.size, Modifier.weight(1f)) { nav.open(Screen.Shelf(ShelfKind.History)) }
                }
            }
        }
        item {
            Panel(Modifier.fillMaxWidth(), pad = 0.dp) {
                Line(R.drawable.ic_smartphone, c.green, s(R.string.devices), value = "${devices.size}", first = true) { nav.open(Screen.Phones) }
                Line(R.drawable.ic_bell, c.amber, s(R.string.notify), s(R.string.notify_text), end = {
                    Switch(
                        notify, { on -> env.settings.setNotifyUpdates(on); if (on) askNotifications() },
                        colors = SwitchDefaults.colors(checkedTrackColor = c.green, checkedThumbColor = c.onGreen, uncheckedTrackColor = c.raised, uncheckedBorderColor = c.line),
                    )
                })
            }
        }
        item {
            Panel(Modifier.fillMaxWidth(), pad = 0.dp) {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                    Line(R.drawable.ic_globe, c.blue, s(R.string.language), value = s(R.string.language_name), first = true) {
                        context.startActivity(Intent(Settings.ACTION_APP_LOCALE_SETTINGS, "package:${context.packageName}".toUri()))
                    }
                }
                Line(
                    R.drawable.ic_moon, c.purple, s(R.string.appearance), first = Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU,
                    value = s(when (look) { Look.System -> R.string.look_system; Look.Dark -> R.string.look_dark; Look.Light -> R.string.look_light }),
                ) { env.settings.setLook(Look.entries[(look.ordinal + 1) % Look.entries.size]) }
                Line(R.drawable.ic_book_open, c.cyan, s(R.string.guide)) { nav.open(Screen.Guide) }
                Line(R.drawable.ic_shield, c.green, s(R.string.about), value = BuildConfig.VERSION_NAME) { nav.open(Screen.About) }
            }
        }
    }
}

@Composable
private fun Tile(icon: Int, color: androidx.compose.ui.graphics.Color, title: String, n: Int?, modifier: Modifier, onClick: () -> Unit) =
    Panel(modifier, pad = 12.dp, onClick = onClick) {
        Row(horizontalArrangement = Arrangement.spacedBy(10.dp), verticalAlignment = Alignment.CenterVertically) {
            IconTile(icon, color, 34.dp)
            Column(Modifier.weight(1f)) {
                T(title, size = 14.sp, weight = FontWeight.SemiBold, lines = 1)
                T(n?.toString() ?: "–", size = 12.sp, color = c.dim)
            }
        }
    }

@Composable
fun GuideScreen() {
    val env = LocalEnv.current
    Page(s(R.string.guide), env.nav::back) {
        val steps = listOf(
            R.string.guide_1 to R.string.guide_1_text, R.string.guide_2 to R.string.guide_2_text, R.string.guide_3 to R.string.guide_3_text,
            R.string.guide_4 to R.string.guide_4_text, R.string.guide_5 to R.string.guide_5_text,
        )
        steps.forEachIndexed { i, (title, text) ->
            item {
                Panel(Modifier.fillMaxWidth()) {
                    Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                        T("${i + 1}", size = 22.sp, color = c.green, weight = FontWeight.Bold)
                        Column {
                            T(s(title), size = 16.sp, weight = FontWeight.SemiBold)
                            T(s(text), Modifier.padding(top = 3.dp), 14.sp, c.dim)
                        }
                    }
                }
            }
        }
        item { Pill(s(R.string.scan_qr), Modifier.fillMaxWidth(), R.drawable.ic_scan_line, PillStyle.Solid, big = true, onClick = env.scan) }
    }
}

@Composable
fun AboutScreen() {
    val env = LocalEnv.current
    val context = LocalContext.current
    Page(s(R.string.about), env.nav::back) {
        item {
            Panel(Modifier.fillMaxWidth()) {
                T("ZeroLink ${BuildConfig.VERSION_NAME}", size = 18.sp, weight = FontWeight.Bold)
                T(s(R.string.about_text), Modifier.padding(top = 6.dp), 14.sp, c.dim)
            }
        }
        item {
            Panel(Modifier.fillMaxWidth()) {
                T(s(R.string.privacy), size = 16.sp, weight = FontWeight.SemiBold)
                T(s(R.string.privacy_text), Modifier.padding(top = 4.dp), 14.sp, c.dim)
            }
        }
        item {
            Panel(Modifier.fillMaxWidth()) {
                T(s(R.string.licenses), size = 16.sp, weight = FontWeight.SemiBold)
                T(s(R.string.licenses_text), Modifier.padding(top = 4.dp), 13.sp, c.dim)
            }
        }
        item {
            Pill(s(R.string.source), Modifier.fillMaxWidth(), R.drawable.ic_external_link, PillStyle.Grey) {
                openWeb(context, "https://github.com/Moo93egy/cardputer-zero-apps/tree/main/companion")
            }
        }
    }
}
