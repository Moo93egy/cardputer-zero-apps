// Debian's version order, see deb-version(7).
const order = (c) => c === undefined ? 0 : c === '~' ? -1 : /[A-Za-z]/.test(c) ? c.charCodeAt(0) : c.charCodeAt(0) + 256

function part(a, b) {
  let i = 0, j = 0
  const digit = (s, n) => s[n] >= '0' && s[n] <= '9'
  while (i < a.length || j < b.length) {
    while ((i < a.length && !digit(a, i)) || (j < b.length && !digit(b, j))) {
      const x = i < a.length && !digit(a, i) ? order(a[i]) : 0, y = j < b.length && !digit(b, j) ? order(b[j]) : 0
      if (x !== y) return x - y
      if (i < a.length && !digit(a, i)) i++
      if (j < b.length && !digit(b, j)) j++
    }
    let x = '', y = ''
    while (digit(a, i)) x += a[i++]
    while (digit(b, j)) y += b[j++]
    const d = BigInt(x || 0) - BigInt(y || 0)
    if (d) return d > 0 ? 1 : -1
  }
  return 0
}

const split = (v) => {
  const [, epoch, up, rev] = /^(?:(\d+):)?(.*?)(?:-([^-]*))?$/.exec(v)
  return [Number(epoch || 0), up, rev || '0']
}

export function newer(a, b) {
  const [ea, ua, ra] = split(a), [eb, ub, rb] = split(b)
  return (ea - eb || part(ua, ub) || part(ra, rb)) > 0
}
