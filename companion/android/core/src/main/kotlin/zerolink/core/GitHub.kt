package zerolink.core

import kotlinx.serialization.Serializable
import java.net.URLEncoder

/** A GitHub repository that apps are installed from. [token] is encrypted, and empty for a public one. */
@Serializable
data class Repo(val owner: String, val name: String, val branch: String = "", val token: String = "") {
    val full get() = "$owner/$name"
    fun same(o: Repo) = full.equals(o.full, true)
}

/** A .deb in a repository. [api] is the address to ask for the download, [web] one that works without a token. */
data class RepoFile(val name: String, val size: Long, val sha256: String, val api: String, val web: String, val asset: Boolean) {
    private val parts = NAME.matchEntire(name)?.groupValues

    /** Package names are always in lower case, file names not. */
    val pkg get() = parts?.get(1)?.lowercase().orEmpty()
    val version get() = parts?.get(2).orEmpty()

    /** False for files that are made for other processors. */
    val fits get() = name.endsWith(".deb", true) && OTHERS.none { name.contains(it, true) }

    private companion object {
        val NAME = Regex("""([A-Za-z0-9][A-Za-z0-9+.-]+)_([^/]+)_(?:arm64|aarch64|all)\.deb""", RegexOption.IGNORE_CASE)
        val OTHERS = listOf("_amd64", "_x86_64", "_i386", "_armhf", "_armel", "_riscv64", "-amd64", "-armhf")
    }
}

data class Release(val tag: String, val date: String, val files: List<RepoFile>)

/** Addresses and answers of GitHub's REST API. */
object GitHub {
    const val API = "https://api.github.com"

    private val part = Regex("""[A-Za-z0-9._-]{1,100}""")

    /** Understands "owner/name" and every address that is copied from GitHub. */
    fun parse(text: String): Repo? {
        var t = text.trim().removePrefix("git@github.com:")
        t = t.replace(Regex("""^(https?://)?(www\.)?github\.com/""", RegexOption.IGNORE_CASE), "")
        if ("://" in t) return null
        val p = t.substringBefore('?').substringBefore('#').trim('/').split('/')
        if (p.size < 2) return null
        val name = p[1].removeSuffix(".git")
        if (!part.matches(p[0]) || !part.matches(name) || name == "." || name == "..") return null
        val branch = if (p.size > 3 && p[2] == "tree") java.net.URLDecoder.decode(p.drop(3).joinToString("/").replace("+", "%2B"), "UTF-8") else ""
        return Repo(p[0], name, branch)
    }

    private fun e(s: String) = URLEncoder.encode(s, "UTF-8").replace("+", "%20")
    private fun base(r: Repo) = "$API/repos/${r.owner}/${r.name}"

    fun repo(r: Repo) = base(r)
    fun releases(r: Repo) = base(r) + "/releases?per_page=30"
    fun branches(r: Repo) = base(r) + "/branches?per_page=100"
    fun files(r: Repo, branch: String) = base(r) + "/git/trees/${e(branch)}?recursive=1"

    @Serializable private data class Info(val default_branch: String = "main")
    @Serializable private data class Asset(val name: String = "", val size: Long = 0, val url: String = "", val browser_download_url: String = "", val digest: String? = null)
    @Serializable private data class Rel(val tag_name: String = "", val published_at: String? = null, val created_at: String? = null, val assets: List<Asset> = emptyList())
    @Serializable private data class Branch(val name: String = "")
    @Serializable private data class Entry(val path: String = "", val type: String = "", val size: Long = 0)
    @Serializable private data class Tree(val tree: List<Entry> = emptyList())
    @Serializable private data class Content(val download_url: String? = null)

    fun defaultBranch(text: String) = json.decodeFromString<Info>(text).default_branch
    fun branchNames(text: String) = json.decodeFromString<List<Branch>>(text).map { it.name }
    fun downloadUrl(text: String) = json.decodeFromString<Content>(text).download_url

    /** Releases with something to install. */
    fun parseReleases(text: String) = json.decodeFromString<List<Rel>>(text).map { r ->
        Release(
            r.tag_name, r.published_at ?: r.created_at.orEmpty(),
            r.assets.map { RepoFile(it.name, it.size, it.digest?.takeIf { d -> d.startsWith("sha256:") }?.removePrefix("sha256:").orEmpty(), it.url, it.browser_download_url, true) }
                .filter { it.fits && it.api.startsWith("$API/") },
        )
    }.filter { it.files.isNotEmpty() }

    fun parseFiles(r: Repo, branch: String, text: String) = json.decodeFromString<Tree>(text).tree.filter { it.type == "blob" }.map {
        val path = it.path.split('/').joinToString("/", transform = ::e)
        RepoFile(
            it.path.substringAfterLast('/'), it.size, "", base(r) + "/contents/$path?ref=${e(branch)}",
            "https://raw.githubusercontent.com/${r.owner}/${r.name}/${branch.split('/').joinToString("/", transform = ::e)}/$path", false,
        )
    }.filter { it.fits }
}
