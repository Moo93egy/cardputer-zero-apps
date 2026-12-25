// Finds .deb files in GitHub repositories, like the Android app. GitHub allows pages to ask its API.
const API = 'https://api.github.com'
const part = /^[A-Za-z0-9._-]{1,100}$/
const names = /^([a-z0-9][a-z0-9+.-]+)_([^/]+)_(?:arm64|aarch64|all)\.deb$/i
const others = /[_-](amd64|armhf)|_(x86_64|i386|armel|riscv64)/i

/** Understands "owner/name" and every address that is copied from GitHub. */
export function parse(text) {
  const t = text.trim().replace(/^git@github\.com:/, '').replace(/^(https?:\/\/)?(www\.)?github\.com\//i, '')
  if (t.includes('://')) return null
  const p = t.split(/[?#]/)[0].replace(/^\/+|\/+$/g, '').split('/')
  if (p.length < 2) return null
  const name = p[1].replace(/\.git$/, '')
  if (!part.test(p[0]) || !part.test(name) || name === '.' || name === '..') return null
  let branch = ''
  try { if (p.length > 3 && p[2] === 'tree') branch = decodeURIComponent(p.slice(3).join('/')) } catch { return null }
  return { full: `${p[0]}/${name}`, branch }
}

/** The message of a GitHubError is the name of a text. */
export class GitHubError extends Error {}

async function get(repo, token, path = '') {
  let r
  try {
    r = await fetch(`${API}/repos/${repo.full}${path}`, {
      headers: { Accept: 'application/vnd.github+json', ...(token && { Authorization: 'Bearer ' + token }) }, credentials: 'omit', cache: 'no-cache',
    })
  } catch { throw new GitHubError('error_github_offline') }
  if (r.ok) return r.json()
  if (r.status === 409) return null // an empty repository
  throw new GitHubError(r.status === 401 ? 'error_github_token'
    : r.status === 429 || (r.status === 403 && r.headers.get('x-ratelimit-remaining') === '0') ? 'error_github_limit'
    : r.status === 403 || r.status === 404 ? (token ? 'error_github_access' : 'error_github_private') : 'error_github_offline')
}

function file(name, size, sha256, api, web) {
  const m = names.exec(name)
  return { name, size, sha256, api, web, pkg: m ? m[1].toLowerCase() : '', version: m ? m[2] : '' }
}
const fits = (f) => /\.deb$/i.test(f.name) && !others.test(f.name)
const path = (p) => p.split('/').map(encodeURIComponent).join('/')

export const check = (repo, token) => get(repo, token)
export const branches = async (repo, token) => ((await get(repo, token, '/branches?per_page=100')) || []).map((b) => b.name)

/** The releases with something to install, and the files of the chosen branch. */
export async function look(repo, token) {
  const [releases, branch] = await Promise.all([get(repo, token, '/releases?per_page=30'), repo.branch || get(repo, token).then((r) => r.default_branch)])
  const tree = await get(repo, token, `/git/trees/${encodeURIComponent(branch)}?recursive=1`)
  return {
    branch,
    releases: (releases || []).map((r) => ({
      tag: r.tag_name, date: r.published_at || r.created_at || '',
      files: r.assets.map((a) => file(a.name, a.size, /^sha256:/.test(a.digest) ? a.digest.slice(7) : '', a.url, a.browser_download_url)).filter((f) => fits(f) && f.api.startsWith(API + '/')),
    })).filter((r) => r.files.length),
    files: (tree?.tree || []).filter((e) => e.type === 'blob').map((e) => file(e.path.split('/').pop(), e.size, '',
      `${API}/repos/${repo.full}/contents/${path(e.path)}?ref=${encodeURIComponent(branch)}`,
      `https://raw.githubusercontent.com/${repo.full}/${path(branch)}/${path(e.path)}`)).filter(fits),
  }
}
