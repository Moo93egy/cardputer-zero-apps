package zerolink.app.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.async
import kotlinx.coroutines.coroutineScope
import zerolink.app.R
import zerolink.app.errorText
import zerolink.core.DebVersion
import zerolink.core.GitHub
import zerolink.core.Release
import zerolink.core.Repo
import zerolink.core.RepoFile

private const val NEW_TOKEN = "https://github.com/settings/personal-access-tokens/new"

/** The user's own sources of apps. */
@Composable
fun ReposScreen() {
    val env = LocalEnv.current
    val repos by env.repos.list.collectAsStateWithLifecycle()
    var add by remember { mutableStateOf(false) }
    Page(s(R.string.github), env.nav::back) {
        item { T(s(R.string.github_text), size = 14.sp, color = c.dim) }
        item { Pill(s(R.string.github_add), Modifier.fillMaxWidth(), R.drawable.ic_plus, PillStyle.Solid, big = true) { add = true } }
        if (repos.isEmpty()) {
            item { Empty(R.drawable.ic_code, s(R.string.empty), s(R.string.github_empty)) }
        } else {
            item {
                Panel(Modifier.fillMaxWidth(), pad = 0.dp) {
                    repos.forEachIndexed { i, r ->
                        val kind = s(if (r.token.isEmpty()) R.string.github_public else R.string.github_with_token)
                        Line(
                            if (r.token.isEmpty()) R.drawable.ic_code else R.drawable.ic_lock, c.green, r.full,
                            listOf(r.branch, kind).filter { it.isNotEmpty() }.joinToString(" · "), first = i == 0,
                        ) { env.nav.open(Screen.Repository(r.full)) }
                    }
                }
            }
        }
        item { Strip(s(R.string.github_trust)) }
    }
    if (add) RepoDialog(null) { add = false }
}

/** Asks for a repository, or with [old] for another token for it. */
@Composable
private fun RepoDialog(old: Repo?, close: () -> Unit) {
    val env = LocalEnv.current
    val context = LocalContext.current
    var address by remember { mutableStateOf(old?.full.orEmpty()) }
    var token by remember { mutableStateOf("") }
    val repo = GitHub.parse(address)
    Dialog(
        s(if (old == null) R.string.github_add else R.string.github_token_change), s(R.string.save),
        repo != null && (old == null || token.isNotBlank()) && env.nav.busy == null, close,
        {
            env.nav.run(context, "repo") {
                val r = env.repos.add(repo!!, token)
                close()
                if (old == null) env.nav.open(Screen.Repository(r.full))
            }
        },
    ) {
        if (old == null) Field(address, { address = it }, s(R.string.github_address), error = if (address.isNotBlank() && repo == null && '/' in address) s(R.string.github_address_wrong) else null)
        Secret(token, { token = it }, s(R.string.github_token))
        T(s(R.string.github_token_text), size = 13.sp, color = c.dim)
        T(s(R.string.github_token_new), Modifier.clickable { openWeb(context, NEW_TOKEN) }.padding(vertical = 8.dp), 13.sp, c.green, FontWeight.SemiBold)
        env.nav.notice?.let { T(it, size = 13.sp, color = c.red) }
    }
}

private class Found(val branch: String, val releases: List<Release>, val files: List<RepoFile>)

@Composable
fun RepoScreen(full: String) {
    val env = LocalEnv.current
    val context = LocalContext.current
    val repos by env.repos.list.collectAsStateWithLifecycle()
    val r = repos.find { it.full == full } ?: return
    var found by remember { mutableStateOf<Found?>(null) }
    var error by remember { mutableStateOf<String?>(null) }
    var round by remember { mutableIntStateOf(0) }
    var branches by remember { mutableStateOf<List<String>?>(null) }
    var token by remember { mutableStateOf(false) }
    var remove by remember { mutableStateOf(false) }
    LaunchedEffect(r, round) {
        found = null
        error = null
        try {
            found = coroutineScope {
                val releases = async { env.repos.releases(r) }
                val branch = env.repos.branch(r)
                Found(branch, releases.await(), env.repos.files(r, branch))
            }
        } catch (e: CancellationException) {
            throw e
        } catch (e: Exception) {
            error = errorText(context, e)
        }
    }
    Page(r.full, env.nav::back, action = {
        Ic(R.drawable.ic_refresh_cw, c.dim, 22.dp, Modifier.clickable { round++ }, s(R.string.refresh))
    }) {
        if (error != null) item { Strip(error!!, s(R.string.retry)) { round++ } }
        val f = found
        if (f == null && error == null) item { Wait() }
        if (f != null) {
            for (release in f.releases) {
                item { Section(s(R.string.github_release, release.tag)) }
                if (release.date.isNotEmpty()) item { T(day(release.date), size = 12.sp, color = c.faint) }
                items(release.files, { it.api }) { RepoFileCard(r, it) }
            }
            item {
                Section(s(R.string.github_branch, f.branch), s(R.string.github_change)) {
                    env.nav.run(context, "branches") { branches = env.repos.branches(r) }
                }
            }
            if (f.files.isEmpty()) item { T(s(R.string.github_no_debs), size = 14.sp, color = c.dim) }
            items(f.files, { it.api }) { RepoFileCard(r, it) }
        }
        item {
            Row(Modifier.padding(top = 14.dp), Arrangement.spacedBy(10.dp)) {
                Pill(s(if (r.token.isEmpty()) R.string.github_token_add else R.string.github_token_change), Modifier.weight(1f), R.drawable.ic_lock, PillStyle.Grey) { token = true }
                Pill(s(R.string.remove), Modifier.weight(1f), R.drawable.ic_trash_2, PillStyle.Grey) { remove = true }
            }
        }
    }
    branches?.let { l ->
        Dialog(s(R.string.github_branches), s(R.string.next), false, { branches = null }, {}) {
            Column(Modifier.heightIn(max = 380.dp).verticalScroll(rememberScrollState())) {
                for (b in l) {
                    T(
                        b, Modifier.fillMaxWidth().clickable { branches = null; env.repos.setBranch(r, b) }.padding(vertical = 12.dp),
                        15.sp, if (b == found?.branch) c.green else c.text,
                    )
                }
            }
        }
    }
    if (token) RepoDialog(r) { token = false }
    if (remove) {
        Dialog(s(R.string.github_forget, r.full), s(R.string.remove), true, { remove = false }, { env.nav.back(); env.repos.remove(r) }) {
            T(s(R.string.github_forget_text), size = 14.sp, color = c.dim)
        }
    }
}

@Composable
private fun RepoFileCard(r: Repo, f: RepoFile) {
    val env = LocalEnv.current
    val installed by env.link.installed.collectAsStateWithLifecycle()
    val device by env.link.device.collectAsStateWithLifecycle()
    val tasks by env.link.tasks.collectAsStateWithLifecycle()
    val task = tasks.lastOrNull { it.kind == "install" && it.source == f.api }
    val have = installed?.find { it.pkg == f.pkg && f.pkg.isNotEmpty() }?.version
    Panel(Modifier.fillMaxWidth(), pad = 12.dp) {
        Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically) {
            IconTile(R.drawable.ic_package, c.blue, 40.dp)
            Column(Modifier.weight(1f)) {
                T(f.pkg.ifEmpty { f.name }, size = 15.sp, weight = FontWeight.SemiBold, lines = 2)
                T(listOf(f.version, size(f.size)).filter { it.isNotEmpty() }.joinToString(" · "), size = 12.sp, color = c.dim, lines = 1)
                if (have != null) T(s(R.string.on_device, have), size = 12.sp, color = c.faint, lines = 1)
            }
            TaskPill(task) {
                val label = when {
                    have == null -> R.string.install
                    DebVersion.compare(f.version, have) > 0 -> R.string.update
                    else -> R.string.install_again
                }
                Pill(s(label), style = if (label == R.string.update) PillStyle.Solid else PillStyle.Tint, reach = true) {
                    if (device == null) env.scan() else env.link.fetch(env.repos, r, f)
                }
            }
        }
        TaskLine(task)
    }
}
