package zerolink.app

import android.content.Context
import androidx.core.content.edit
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.Response
import zerolink.core.B64
import zerolink.core.GitHub
import zerolink.core.Release
import zerolink.core.Repo
import zerolink.core.RepoFile
import zerolink.core.json
import java.io.IOException
import java.util.concurrent.TimeUnit

/**
 * GitHub repositories to install apps from. A token is encrypted like the keys of the devices, and goes to
 * api.github.com only: the device gets a download address that works for a few minutes.
 */
class Repos(context: Context) {
    private val vault = Vault(context)
    private val prefs = context.getSharedPreferences("repos", Context.MODE_PRIVATE)

    val list = MutableStateFlow(load())

    /** Replaced in tests. */
    var http = OkHttpClient.Builder().callTimeout(60, TimeUnit.SECONDS).build()

    private fun load(): List<Repo> = try {
        json.decodeFromString(prefs.getString("list", null) ?: "[]")
    } catch (_: IllegalArgumentException) {
        emptyList()
    }

    private fun save(l: List<Repo>) {
        list.value = l
        prefs.edit { putString("list", json.encodeToString(l)) }
    }

    fun find(full: String) = list.value.find { it.full == full }
    fun remove(r: Repo) = save(list.value.filter { !it.same(r) })
    fun setBranch(r: Repo, branch: String) = save(list.value.map { if (it.same(r)) it.copy(branch = branch) else it })

    /** Checks that GitHub shows [r] with this [token] and keeps it. Without a token, one that was saved before stays. */
    suspend fun add(r: Repo, token: String): Repo {
        val old = list.value.find { it.same(r) }
        val sealed = if (token.isBlank()) old?.token.orEmpty() else vault.seal(B64.encode(token.trim().encodeToByteArray()))
        val new = r.copy(token = sealed, branch = r.branch.ifEmpty { old?.branch.orEmpty() })
        val text = get(new, GitHub.repo(new))
        read { GitHub.defaultBranch(text) }
        save(listOf(new) + list.value.filter { !it.same(r) })
        return new
    }

    suspend fun releases(r: Repo): List<Release> = get(r, GitHub.releases(r)).let { read { GitHub.parseReleases(it) } }
    suspend fun branches(r: Repo): List<String> = get(r, GitHub.branches(r)).let { read { GitHub.branchNames(it) } }
    suspend fun branch(r: Repo): String = r.branch.ifEmpty { get(r, GitHub.repo(r)).let { read { GitHub.defaultBranch(it) } } }

    suspend fun files(r: Repo, branch: String): List<RepoFile> = try {
        get(r, GitHub.files(r, branch)).let { read { GitHub.parseFiles(r, branch, it) } }
    } catch (e: EmptyRepo) {
        emptyList()
    }

    /** An address that the device can download [f] from. For private repositories it expires soon, so ask right before. */
    suspend fun address(r: Repo, f: RepoFile): String {
        if (r.token.isEmpty()) return f.web
        if (!f.asset) return get(r, f.api).let { read { GitHub.downloadUrl(it) } } ?: throw UserException(R.string.error_github_missing)
        // Only the address is wanted, not the file, and the token must not go to where it leads.
        val direct = http.newBuilder().followRedirects(false).build()
        return ask(r, f.api, "application/octet-stream", direct) { a ->
            if (a.isRedirect) a.header("Location") else null
        } ?: throw UserException(R.string.error_github_missing)
    }

    private suspend fun get(r: Repo, url: String) = ask(r, url, "application/vnd.github.object+json", http) { it.body.string() }.orEmpty()

    private class EmptyRepo : IOException()

    private suspend fun <T> ask(r: Repo, url: String, accept: String, client: OkHttpClient, use: (Response) -> T): T = withContext(Dispatchers.IO) {
        val q = Request.Builder().url(url).header("Accept", accept).header("X-GitHub-Api-Version", "2022-11-28").header("User-Agent", "ZeroLink")
        if (r.token.isNotEmpty()) {
            val token = vault.open(r.token) ?: throw UserException(R.string.error_github_token)
            q.header("Authorization", "Bearer ${token.decodeToString()}")
        }
        val call = try {
            client.newCall(q.build())
        } catch (_: IllegalArgumentException) { // a token with characters that no token has
            throw UserException(R.string.error_github_token)
        }
        val answer = try {
            call.execute()
        } catch (_: IOException) {
            throw UserException(R.string.error_github_offline)
        }
        answer.use {
            when {
                it.isSuccessful || it.isRedirect -> use(it)
                it.code == 401 -> throw UserException(R.string.error_github_token)
                it.code == 429 || it.code == 403 && it.header("x-ratelimit-remaining") == "0" -> throw UserException(R.string.error_github_limit)
                it.code == 409 -> throw EmptyRepo()
                it.code == 403 || it.code == 404 -> throw UserException(if (r.token.isEmpty()) R.string.error_github_private else R.string.error_github_access)
                else -> throw UserException(R.string.error_github_offline)
            }
        }
    }

    private fun <T> read(block: () -> T): T = try {
        block()
    } catch (_: IllegalArgumentException) {
        throw UserException(R.string.error_github_offline)
    }
}
