// The store's catalogue, as the Android app reads it. The phone loads it itself, which spares the Zero the work.
const URL = 'https://cardputer.cc/generated/registry.json'
const DAY = 86400000

const text = (v) => typeof v === 'string' ? v : ''
const https = (v) => /^https:\/\//.test(v) ? v : ''

/** Only the known fields, and always of the right type. */
function app(a) {
  return {
    pkg: text(a.download?.package), title: text(a.title), version: text(a.version), summary: text(a.summary), description: text(a.description),
    code: text(a.share_code), categories: (a.categories || []).map(text), maker: text(a.author?.display_name).trim() || text(a.author?.github), github: text(a.author?.github),
    updated: text(a.updated_at), license: text(a.license), source: https(a.source_repo), size: Number(a.download?.size) || 0,
    icon: https(a.icon), shots: (a.screenshots || []).map(https).filter(Boolean),
    uses: Object.keys(a.permissions || {}).filter((k) => a.permissions[k] === true), installs: Number(a.install_count) || 0,
  }
}

/** Throws when the phone cannot reach the store. */
export async function loadStore() {
  const r = await fetch(URL, { signal: AbortSignal.timeout?.(60000), credentials: 'omit' })
  if (!r.ok) throw new Error(String(r.status))
  return (await r.json()).apps.map(app).filter((a) => a.pkg)
}

/** The shorter list that the Zero gives when the phone has no internet. */
export const fromZero = (list) => list.map((a) => app({ ...a, download: { package: a.pkg } }))

/** Kotlin's Random(seed), so that this page picks the same apps as the Android app. */
export function random(seed) {
  let [x, y, z, w, v, add] = [seed, seed >> 31, 0, 0, ~seed, (seed << 10) ^ (seed >> 31 >>> 4)]
  const next = () => {
    let t = x ^ (x >>> 2)
    x = y; y = z; z = w; w = v
    t = t ^ (t << 1) ^ v ^ (v << 4)
    v = t
    add = (add + 362437) | 0
    return (t + add) | 0
  }
  for (let i = 0; i < 64; i++) next()
  return (n) => {
    if ((n & -n) === n) {
      const bits = 31 - Math.clz32(n)
      const r = next()
      return bits ? r >>> (32 - bits) : 0
    }
    for (;;) {
      const bits = next() >>> 1, r = bits % n
      if (bits - r + (n - 1) <= 0x7fffffff) return r
    }
  }
}

/** Six apps for the week that was `ago` weeks before this one. Everyone sees the same ones. */
export function picks(apps, ago = 0, now = new Date()) {
  const week = Math.trunc((Date.UTC(now.getFullYear(), now.getMonth(), now.getDate()) - Date.UTC(2026, 0, 5)) / DAY / 7) - ago
  const list = apps.filter((a) => a.shots.length >= 2 && a.description.length >= 200 && a.icon).sort((a, b) => a.pkg < b.pkg ? -1 : 1)
  const pick = random(week)
  for (let i = list.length - 1; i > 0; i--) {
    const j = pick(i + 1);
    [list[i], list[j]] = [list[j], list[i]]
  }
  const makers = new Set()
  return list.filter((a) => !makers.has(a.github) && makers.add(a.github)).slice(0, 6)
}
