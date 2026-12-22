package zerolink.app

import android.Manifest
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.statusBars
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsTopHeight
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.runtime.Composable
import androidx.compose.runtime.CompositionLocalProvider
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.key
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveableStateHolder
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.shadow
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.liveRegion
import androidx.compose.ui.semantics.LiveRegionMode
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.content.IntentCompat
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.journeyapps.barcodescanner.CaptureActivity
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions
import kotlinx.coroutines.delay
import zerolink.app.ui.AboutScreen
import zerolink.app.ui.AlbumScreen
import zerolink.app.ui.AppsTab
import zerolink.app.ui.RepoScreen
import zerolink.app.ui.ReposScreen
import zerolink.app.ui.ResourcesScreen
import zerolink.app.ui.DetailScreen
import zerolink.app.ui.DeviceTab
import zerolink.app.ui.Dialog
import zerolink.app.ui.Env
import zerolink.app.ui.GuideScreen
import zerolink.app.ui.Ic
import zerolink.app.ui.LocalEnv
import zerolink.app.ui.MakerScreen
import zerolink.app.ui.MakersScreen
import zerolink.app.ui.MeTab
import zerolink.app.ui.Nav
import zerolink.app.ui.PasswordDialog
import zerolink.app.ui.PastPicksScreen
import zerolink.app.ui.PhonesScreen
import zerolink.app.ui.Screen
import zerolink.app.ui.SendScreen
import zerolink.app.ui.ShelfScreen
import zerolink.app.ui.T
import zerolink.app.ui.Wait
import zerolink.app.ui.WifiScreen
import zerolink.app.ui.ZeroTheme
import zerolink.app.ui.c
import zerolink.app.ui.isDark
import zerolink.app.ui.s
import zerolink.core.PairLink

/** The QR scanner, kept upright. */
class ScanActivity : CaptureActivity()

class MainActivity : ComponentActivity() {
    private val nav: Nav by viewModels()

    private val scanner = registerForActivityResult(ScanContract()) { r -> r.contents?.let(::scanned) }
    private val files = registerForActivityResult(ActivityResultContracts.OpenMultipleDocuments()) { if (it.isNotEmpty()) nav.open(Screen.Send(it)) }
    private val notifications = registerForActivityResult(ActivityResultContracts.RequestPermission()) {}
    private var afterPermission: (() -> Unit)? = null
    private val permissions = registerForActivityResult(ActivityResultContracts.RequestMultiplePermissions()) {
        val next = afterPermission
        afterPermission = null
        if (next != null) next() else app.link.retry()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        if (savedInstanceState == null) handle(intent)
        setContent {
            val look by app.settings.look.collectAsStateWithLifecycle()
            val dark = isDark(look)
            DisposableEffect(dark) {
                val style = if (dark) SystemBarStyle.dark(0) else SystemBarStyle.light(0, 0)
                enableEdgeToEdge(style, style)
                onDispose {}
            }
            ZeroTheme(dark) {
                val env = remember { Env(app, nav, ::scan, { allow(null) }, { files.launch(arrayOf("*/*")) }) }
                CompositionLocalProvider(LocalEnv provides env) { Root(::pair, ::askNotifications) }
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        handle(intent)
    }

    private fun handle(intent: Intent) {
        when (intent.action) {
            Intent.ACTION_VIEW -> intent.dataString?.let(::scanned)
            Intent.ACTION_SEND -> IntentCompat.getParcelableExtra(intent, Intent.EXTRA_STREAM, Uri::class.java)?.let { share(listOf(it)) }
            Intent.ACTION_SEND_MULTIPLE -> IntentCompat.getParcelableArrayListExtra(intent, Intent.EXTRA_STREAM, Uri::class.java)?.let(::share)
        }
    }

    private fun share(uris: List<Uri>) {
        // Another app must not be able to make this one send its own files, such as the list of devices.
        val ok = uris.filter { it.scheme == "content" && it.authority?.startsWith(packageName) != true }
        if (ok.isNotEmpty()) nav.open(Screen.Send(ok.take(50)))
    }

    private fun scan() = scanner.launch(
        ScanOptions().setCaptureActivity(ScanActivity::class.java).setDesiredBarcodeFormats(ScanOptions.QR_CODE)
            .setPrompt(getString(R.string.scan_prompt)).setBeepEnabled(false).setOrientationLocked(true),
    )

    private fun scanned(text: String) {
        val link = PairLink.parse(text)
        if (link == null) nav.notice = getString(R.string.error_not_our_code) else nav.pairing = link
    }

    /** Asks for what is missing, then goes on whatever the answer is: Wi-Fi may work without Bluetooth. */
    private fun allow(then: (() -> Unit)?) {
        val missing = linkPermissions().filter { !has(this, it) }
        if (missing.isEmpty()) {
            then?.invoke()
        } else {
            afterPermission = then
            permissions.launch(missing.toTypedArray())
        }
    }

    private fun pair(link: PairLink) = allow {
        nav.run(this, "pair", getString(R.string.paired, link.name)) {
            app.link.pair(link)
            nav.home(0)
        }
    }

    private fun askNotifications() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU && !has(this, Manifest.permission.POST_NOTIFICATIONS)) {
            notifications.launch(Manifest.permission.POST_NOTIFICATIONS)
        }
    }
}

@Composable
private fun Root(pair: (PairLink) -> Unit, askNotifications: () -> Unit) {
    val env = LocalEnv.current
    val nav = env.nav
    val holder = rememberSaveableStateHolder()
    val ask by env.link.password.collectAsStateWithLifecycle()
    val context = LocalContext.current
    LaunchedEffect(Unit) { // problems are told wherever the user is
        val told = env.link.tasks.value.filter { it.error != null }.map { it.id }.toMutableSet()
        env.link.tasks.collect { l ->
            for (t in l) if (t.error != null && told.add(t.id)) nav.notice = "${t.title}: ${errorText(context, t.error)}"
        }
    }
    Box(Modifier.fillMaxSize().background(c.back)) {
        val top = nav.stack.lastOrNull()
        BackHandler(top != null || nav.tab != 0) { if (top != null) nav.back() else nav.home(0) }
        if (top == null) {
            holder.SaveableStateProvider("tab ${nav.tab}") {
                when (nav.tab) {
                    0 -> DeviceTab()
                    1 -> AppsTab()
                    else -> MeTab(askNotifications)
                }
            }
            // Keeps the clock readable over content that scrolls below it.
            Box(Modifier.fillMaxWidth().windowInsetsTopHeight(WindowInsets.statusBars).background(c.back.copy(alpha = 0.92f)))
            TabBar(nav)
        } else {
            holder.SaveableStateProvider("${nav.stack.size} $top") {
                key(top) {
                    when (top) {
                        is Screen.Detail -> DetailScreen(top.pkg)
                        is Screen.Shelf -> ShelfScreen(top.kind)
                        is Screen.Maker -> MakerScreen(top.github)
                        Screen.Makers -> MakersScreen()
                        Screen.PastPicks -> PastPicksScreen()
                        Screen.Wifi -> WifiScreen()
                        Screen.Resources -> ResourcesScreen()
                        Screen.Repos -> ReposScreen()
                        is Screen.Repository -> RepoScreen(top.full)
                        Screen.Album -> AlbumScreen()
                        Screen.Phones -> PhonesScreen()
                        Screen.Guide -> GuideScreen()
                        Screen.About -> AboutScreen()
                        is Screen.Send -> SendScreen(top.files)
                    }
                }
            }
        }
        Notice(nav)
    }
    nav.pairing?.let { link ->
        Dialog(s(R.string.pair_title), s(R.string.connect), true, { nav.pairing = null }, { nav.pairing = null; pair(link) }) {
            T(s(R.string.pair_text, link.name, link.bluetoothName), size = 14.sp, color = c.dim)
        }
    }
    if (nav.busy == "pair" || nav.busy == "wifi" || nav.busy == "power") {
        if (ask == null) {
            androidx.compose.ui.window.Dialog({}) {
                Column(Modifier.clip(CircleShape).background(c.card).padding(8.dp), horizontalAlignment = Alignment.CenterHorizontally) { Wait() }
            }
        }
    }
    ask?.let { PasswordDialog(it) }
}

/** The floating bar with the three tabs. */
@Composable
private fun BoxScope.TabBar(nav: Nav) = Row(
    Modifier.align(Alignment.BottomCenter).navigationBarsPadding().padding(bottom = 14.dp).shadow(16.dp, CircleShape)
        .clip(CircleShape).background(c.card.copy(alpha = 0.95f)).border(1.dp, c.line, CircleShape).padding(5.dp),
    Arrangement.spacedBy(4.dp),
) {
    val tabs = listOf(R.drawable.ic_smartphone to R.string.tab_short_device, R.drawable.ic_layout_grid to R.string.tab_apps, R.drawable.ic_user to R.string.tab_me)
    tabs.forEachIndexed { i, (icon, label) ->
        val on = nav.tab == i
        Column(
            Modifier.clip(CircleShape).background(if (on) c.raised else Color.Transparent).clickable(role = Role.Tab) { nav.home(i) }
                .widthIn(min = 92.dp).padding(horizontal = 14.dp, vertical = 7.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            Ic(icon, if (on) c.green else c.dim, 21.dp)
            T(s(label), size = 11.sp, color = if (on) c.green else c.dim, weight = FontWeight.SemiBold, lines = 1)
        }
    }
}

@Composable
private fun BoxScope.Notice(nav: Nav) {
    val text = nav.notice ?: return
    LaunchedEffect(text) {
        delay(5_000)
        if (nav.notice == text) nav.notice = null
    }
    Box(
        Modifier.align(Alignment.BottomCenter).navigationBarsPadding().padding(start = 20.dp, end = 20.dp, bottom = 90.dp).shadow(12.dp, zerolink.app.ui.CardShape)
            .clip(zerolink.app.ui.CardShape).background(c.raised).border(1.dp, c.tintLine, zerolink.app.ui.CardShape).clickable { nav.notice = null }
            .padding(horizontal = 16.dp, vertical = 12.dp).semantics { liveRegion = LiveRegionMode.Polite },
    ) { T(text, size = 14.sp) }
}
