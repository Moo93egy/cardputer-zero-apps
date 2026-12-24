// Uses the page for iPhone and iPad in a browser, against the service in -mock mode. The store and GitHub are made up here.
// Usage: BROWSER=webkit node scripts/web-test.mjs <zerolink binary> <folder for screenshots>
import { createRequire } from 'node:module'
import { execFileSync, spawn } from 'node:child_process'
import { mkdirSync, mkdtempSync, readFileSync, readdirSync, writeFileSync } from 'node:fs'
import { networkInterfaces, tmpdir } from 'node:os'
import { join } from 'node:path'
import assert from 'node:assert/strict'

const require = createRequire(import.meta.url) // also looks in NODE_PATH
const playwright = require('playwright')
const [bin, out] = process.argv.slice(2)
mkdirSync(out, { recursive: true })
const dir = mkdtempSync(join(tmpdir(), 'zl-'))
const picture = 'https://raw.githubusercontent.com/x/y/main/icon.png'
const app = (pkg, title, version, more = {}) => ({
  title, version, summary: `${title} <b>for</b> the Zero`, description: `${title} explained. `.repeat(20), share_code: pkg.slice(0, 4).toUpperCase(), categories: ['System Tools'],
  author: { display_name: 'Maker of ' + title, github: 'gh-' + pkg }, updated_at: '2026-12-01T00:00:00+00:00', license: 'MIT', source_repo: 'https://github.com/x/' + pkg,
  icon: picture, screenshots: [picture, picture], permissions: { network: true, camera: false }, install_count: 7,
  download: { package: pkg, url: 'https://x/a.deb', sha256: '00', size: 81920 }, ...more,
})
const apps = [app('clock', 'Clock', '1.2'), app('cardterm', 'cardterm', '0.0.2'), app('snake', 'Snake', '1.0', { categories: ['Games'], updated_at: '2026-12-20T00:00:00+00:00' })]
for (let i = 0; i < 90; i++) apps.push(app('app' + i, 'App number ' + i, '1.0', { updated_at: '2026-01-01T00:00:00+00:00' }))
writeFileSync(join(dir, 'reg.json'), JSON.stringify({ apps }))
const service = spawn(bin, ['serve', '-mock', '-no-ble', '-dir', dir, '-port', '18637', '-web', '18638', '-registry', join(dir, 'reg.json')], { stdio: 'inherit' })
// Not localhost: a browser gives a page there more rights than one of a device in the network.
const ip = Object.values(networkInterfaces()).flat().find((i) => i.family === 'IPv4' && !i.internal).address
const link = () => execFileSync(bin, ['link', '-dir', dir, 'web']).toString().trim().replace(/\/\/[^:]+/, '//' + ip)
const phones = () => JSON.parse(readFileSync(join(dir, 'state.json'))).phones.length

let browser
const errors = []
try {
  await new Promise((r) => setTimeout(r, 1000))
  browser = await playwright[process.env.BROWSER || 'chromium'].launch()
  const context = await browser.newContext({ ...playwright.devices['iPhone 15'], colorScheme: 'dark', locale: 'en-US' })
  const cors = { 'access-control-allow-origin': '*', 'access-control-allow-headers': 'authorization' }
  let internet = true
  await context.route('https://cardputer.cc/**', (r) => internet ? r.fulfill({ path: join(dir, 'reg.json'), contentType: 'application/json', headers: cors }) : r.abort())
  await context.route('https://raw.githubusercontent.com/**', (r) => r.fulfill({ path: new URL('../assets/images/zerolink-256.png', import.meta.url).pathname }))
  await context.route('https://api.github.com/**', (r) => {
    const q = r.request(), at = new URL(q.url()).pathname.replace('/repos/me/secret', '')
    if (q.method() === 'OPTIONS') return r.fulfill({ status: 204, headers: cors })
    if (q.headers().authorization !== 'Bearer key') return r.fulfill({ status: 404, headers: cors, json: {} })
    r.fulfill({ headers: cors, json: at === '' ? { default_branch: 'main' } : at === '/branches' ? [{ name: 'main' }, { name: 'dev' }]
      : at === '/releases' ? [{ tag_name: 'v2', published_at: '2026-12-01T00:00:00Z', assets: ['demo-app_2.0_arm64.deb', 'demo-app_2.0_amd64.deb'].map((name) => ({ name, size: 5000, url: 'https://api.github.com/repos/me/secret/releases/assets/1', browser_download_url: 'https://x/' })) }]
      : { tree: [{ path: 'dist/demo-app_1.5_all.deb', type: 'blob', size: 4000 }, { path: 'README.md', type: 'blob' }] } })
  })
  const page = await context.newPage()
  page.on('pageerror', (e) => errors.push(String(e)))
  page.on('console', (m) => m.type() === 'error' && errors.push(m.text()))
  page.setDefaultTimeout(Number(process.env.WAIT || 15000))
  const shot = async (name) => {
    const before = errors.length
    await page.screenshot({ path: join(out, name + '.png') })
    errors.length = before // Playwright adds a style for the picture, which the page's rules refuse
  }
  const allow = async (step) => { // for problems that are meant to happen
    const before = errors.length
    await step()
    errors.length = before
  }
  const tab = (name) => page.locator('#tabs').getByRole('button', { name }).click()
  const see = (text) => page.getByText(text).first().waitFor()
  const press = (name, exact = true) => page.getByRole('button', { name, exact }).first().click()
  const confirm = (name) => page.locator('dialog').getByRole('button', { name, exact: true }).click()
  const card = (name) => page.locator('.card', { hasText: name }).first()
  const gone = (l) => l.waitFor({ state: 'detached' })

  const first = link()
  await page.goto(first)
  await see('Cardputer Zero is connected.')
  await see('Connected over Wi-Fi')
  assert.equal(await page.evaluate(() => isSecureContext), false)
  assert.ok(!page.url().includes('#'), 'the code stays in the address')
  for (const t of ['82%', '21.0 GB free', '212.0 MB free', '47 °C', '12%', '380.0 MB free', '2h 14m', 'trixie', '1 app update for your Zero']) await see(t)
  await shot('1-zero')

  await press(/Details/, false)
  for (const t of ['1513', '0.42', '600 / 1000 MHz', '227.0 MB of 439.0 MB', 'NetworkManager', 'USB', 'Home (78%)', '812.0 MB', '3.91 V', '6.18.39+rpt-rpi-v8', 'Cardputer Zero (demo)']) await see(t)
  await shot('2-resources')
  await page.goBack() // the browser's own way back works too

  await press(/Choose a network|Wi-Fi Home/, false)
  await see('Workshop')
  await see('Company login, not supported')
  await shot('3-wifi')
  await press(/Workshop/, false)
  await page.getByLabel('Wi-Fi password').fill('password')
  await confirm('Connect')
  await see('On Workshop')
  await press('Back')

  await tab('Apps')
  await see('Weekly picks')
  assert.equal(await page.locator('.shot').count(), 6)
  assert.equal(await page.locator('.card').count(), 40)
  await shot('4-apps')
  await page.waitForFunction(() => { // the list grows on the way down
    scrollTo(0, 1e6)
    return document.querySelectorAll('.card').length === 93
  })
  await page.evaluate(() => scrollTo(0, 0))
  await press(/^Games/, false)
  await page.waitForFunction(() => document.querySelectorAll('.card').length === 1)
  await see('Snake <b>for</b> the Zero') // text of the store is never HTML
  await press(/^All 93/, false)
  await page.getByLabel('Search apps').fill('SNAK')
  await page.waitForFunction(() => document.querySelectorAll('.card').length === 1)
  await press('Snake')
  for (const t of ['80 KB', 'Dec 20, 2026', 'MIT', 'SNAK', 'Network']) await see(t)
  await press('Save')
  await page.getByRole('button', { name: 'Remove from saved' }).waitFor()
  await shot('5-app')
  await press('Install')
  await page.getByLabel('Password', { exact: true }).fill('wrong')
  await confirm('Next')
  await see('The password is not right.')
  await shot('6-password')
  await page.getByLabel('Password', { exact: true }).fill('zero')
  await confirm('Next')
  await see('Downloading…')
  await page.getByRole('button', { name: 'Installed', exact: true }).waitFor()
  await press('Remove')
  await see('Remove Snake?')
  await confirm('Remove')
  await page.getByRole('button', { name: 'Install', exact: true }).waitFor()
  await press('Back')
  assert.equal(await page.getByLabel('Search apps').inputValue(), 'SNAK')
  await page.getByLabel('Search apps').fill('')

  await allow(async () => { // a private repository
    await press(/GitHub repos/, false)
    await press('Add a repository')
    await page.getByLabel('owner/name').fill('https://github.com/me/secret')
    await confirm('Save')
    await see('GitHub shows no such repository.')
    await press('Add a repository')
    await page.getByLabel('owner/name').fill('me/secret')
    await page.getByLabel('Access token').fill('key')
    await confirm('Save')
    await see('Release v2')
  })
  assert.equal(await page.locator('.card').count(), 2, 'files for other processors are left out')
  await card('2.0').getByRole('button', { name: 'Install' }).click()
  await card('2.0').getByRole('button', { name: 'Reinstall' }).or(card('2.0').getByRole('button', { name: 'Update' })).waitFor()
  await shot('7-repo')
  await press('Change')
  await confirm('dev')
  await see('Branch dev')
  assert.ok(!(await page.evaluate(() => JSON.stringify(localStorage))).includes('"key"}') && !(await page.evaluate(() => localStorage.repos)).includes('key'), 'the token is kept')
  await press('Back')
  await press('Back')

  await tab('Me')
  await press(/Saved/, false)
  await card('Snake').waitFor()
  await press('Back')
  await press(/My apps/, false)
  await see('Not from the store')
  await see('meshcore 1.0.0')
  await press('Back')
  await press(/Updates/, false)
  await card('cardterm').getByRole('button', { name: 'Update' }).click()
  await see('All apps on your Zero are up to date.')
  await press('Back')
  await press(/About and privacy/, false)
  await see('ZeroLink is MIT licensed.')
  await press('Back')
  await press(/Appearance/, false)
  await see('Dark')
  await shot('8-me')

  await tab('Zero')
  const data = Buffer.alloc(3_000_001, 'zerolink')
  await page.locator('input[type=file]').setInputFiles([{ name: 'big.bin', mimeType: 'application/octet-stream', buffer: data }])
  await see('2.9 MB')
  await press('Send')
  await see('Sent, it is in Downloads')
  assert.ok(readFileSync(join(dir, 'Downloads', 'big.bin')).equals(data), 'the file changed on the way')
  await shot('9-activity')
  await press('Clear')
  await gone(page.locator('.activity'))

  await page.reload() // still paired, without a code
  await see('Connected over Wi-Fi')

  const other = await browser.newContext() // a code works once, and nothing without one
  const stranger = await other.newPage()
  await stranger.goto(first)
  await stranger.getByText('This code is too old').waitFor()
  await stranger.goto('about:blank')
  await stranger.goto(first.split('#')[0])
  await stranger.getByText('Connect your Zero').waitFor()
  await stranger.screenshot({ path: join(out, '10-not-paired.png') })

  await allow(async () => { // without internet the Zero gives the list, and the page also speaks Arabic
    internet = false
    await page.evaluate(() => localStorage.setItem('lang', 'ar'))
    await page.goto('about:blank')
    await page.goto(link()) // pairing again replaces the entry of before
    await see('متصل')
    await page.locator('#tabs button').nth(1).click()
    await see('لا إنترنت على هذا الجهاز')
    await page.waitForFunction(() => document.querySelectorAll('.card').length >= 40)
  })
  assert.equal(await page.evaluate(() => document.dir), 'rtl')
  await page.locator('#tabs button').first().click()
  await shot('11-arabic')
  assert.equal(phones(), 1)
  internet = true
  await page.evaluate(() => localStorage.setItem('lang', 'en'))
  await page.reload()

  await tab('Me')
  await press(/Paired devices/, false)
  await see('This device')
  await press('Forget')
  await confirm('Forget')
  await see('Unpaired')
  assert.equal(phones(), 0)
  assert.deepEqual(errors, [])
  console.log('PASS', process.env.BROWSER || 'chromium', readdirSync(out).length, 'screenshots')
} catch (e) {
  await browser?.contexts()[0]?.pages()[0]?.screenshot({ path: join(out, 'failed.png') }).catch(() => {})
  console.log('errors on the page:', errors)
  throw e
} finally {
  await browser?.close()
  service.kill()
}
