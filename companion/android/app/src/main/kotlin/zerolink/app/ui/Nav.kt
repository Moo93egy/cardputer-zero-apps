package zerolink.app.ui

import android.content.Context
import android.net.Uri
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.runtime.staticCompositionLocalOf
import androidx.compose.ui.res.stringResource
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.launch
import zerolink.app.App
import zerolink.app.Link
import zerolink.app.Repos
import zerolink.app.Settings
import zerolink.app.Store
import zerolink.app.errorText
import zerolink.core.PairLink

sealed interface Screen {
    data class Detail(val pkg: String) : Screen
    data class Shelf(val kind: ShelfKind) : Screen
    data class Maker(val github: String) : Screen
    data object Makers : Screen
    data object PastPicks : Screen
    data object Wifi : Screen
    data object Resources : Screen
    data object Repos : Screen
    data class Repository(val full: String) : Screen
    data object Album : Screen
    data object Phones : Screen
    data object Guide : Screen
    data object About : Screen
    data class Send(val files: List<Uri>) : Screen
}

enum class ShelfKind { Installed, Saved, History, Updates }

/** Where the user is in the app, and what is on top of it. */
class Nav : ViewModel() {
    var tab by mutableIntStateOf(0)
    val stack = mutableStateListOf<Screen>()

    /** A pairing code that waits for a yes. */
    var pairing by mutableStateOf<PairLink?>(null)
    var notice by mutableStateOf<String?>(null)
    var busy by mutableStateOf<String?>(null)

    fun open(s: Screen) {
        if (stack.lastOrNull() != s) stack.add(s)
    }

    fun back() {
        if (stack.isNotEmpty()) stack.removeAt(stack.lastIndex)
    }

    fun home(t: Int) {
        stack.clear()
        tab = t
    }

    /** Runs a step for the button named [key], which shows that it is busy. A problem is shown as a notice. */
    fun run(context: Context, key: String, done: String? = null, block: suspend () -> Unit) {
        if (busy != null) return
        busy = key
        notice = null
        viewModelScope.launch {
            try {
                block()
                if (done != null) notice = done
            } catch (_: CancellationException) {
            } catch (e: Exception) {
                notice = errorText(context, e)
            } finally {
                busy = null
            }
        }
    }
}

/** What the screens need. */
class Env(val app: App, val nav: Nav, val scan: () -> Unit, val allow: () -> Unit, val sendFiles: () -> Unit) {
    val link: Link get() = app.link
    val store: Store get() = app.store
    val repos: Repos get() = app.repos
    val settings: Settings get() = app.settings
}

val LocalEnv = staticCompositionLocalOf<Env> { error("no environment") }

@Composable
fun s(id: Int, vararg args: Any): String = if (args.isEmpty()) stringResource(id) else stringResource(id, *args)
