// Uses the page for iPhone and iPad in a browser, against the service in -mock mode.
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
const app = (pkg, title, version) => ({ title, version, summary: `${title} <b>for</b> the Zero`, icon: '', download: { package: pkg, url: 'https://x/a.deb', sha256: '00' } })
writeFileSync(join(dir, 'reg.json'), JSON.stringify({ apps: [app('clock', 'Clock', '1.2'), app('cardterm', 'cardterm', '0.0.2'), app('snake', 'Snake', '1.0')] }))
const service = spawn(bin, ['serve', '-mock', '-no-ble', '-dir', dir, '-port', '18637', '-web', '18638', '-registry', join(dir, 'reg.json')], { stdio: 'inherit' })
// Not localhost: a browser gives a page there more rights than one of a device in the network.
const ip = Object.values(networkInterfaces()).flat().find((i) => i.family === 'IPv4' && !i.internal).address
const link = () => execFileSync(bin, ['link', '-dir', dir, 'web']).toString().trim().replace(/\/\/[^:]+/, '//' + ip)

let browser
const errors = []
try {
  await new Promise((r) => setTimeout(r, 1000))
  browser = await playwright[process.env.BROWSER || 'chromium'].launch()
  const context = await browser.newContext({ ...playwright.devices['iPhone 15'] })
  const page = await context.newPage()
  page.on('pageerror', (e) => errors.push(String(e)))
  page.on('console', (m) => m.type() === 'error' && errors.push(m.text()))
  page.setDefaultTimeout(15000)
  const shot = async (name) => {
    const before = errors.length
    await page.screenshot({ path: join(out, name + '.png') })
    errors.length = before // Playwright adds a style for the picture, which the page's rules refuse
  }
  const tab = (name) => page.locator('#tabs').getByRole('button', { name }).click()
  const see = (text) => page.getByText(text).first().waitFor()

  const first = link()
  await page.goto(first)
  await see('Paired with')
  await see('Connected')
  assert.equal(await page.evaluate(() => isSecureContext), false)
  assert.ok(!page.url().includes('#'), 'the code stays in the address')
  await page.getByRole('button', { name: 'More details' }).click()
  await see('What uses the memory')
  await shot('1-zero')

  await tab('Apps')
  await see('new: 0.0.2')
  await page.getByRole('button', { name: 'Update' }).waitFor()
  await shot('2-installed')
  await page.getByRole('button', { name: 'Store' }).click()
  await see('Snake <b>for</b> the Zero') // text of the store is never HTML
  await page.getByLabel('Search apps').fill('snake')
  await see('1 app')
  await page.getByRole('button', { name: 'Install', exact: true }).click()
  await page.getByLabel('Password', { exact: true }).fill('wrong')
  await page.getByRole('button', { name: 'Continue' }).click()
  await see('That password was not right')
  await shot('3-password')
  await page.getByLabel('Password', { exact: true }).fill('zero')
  await page.getByRole('button', { name: 'Continue' }).click()
  await see('Snake was installed')
  await page.getByRole('button', { name: 'On your Zero' }).click()
  await page.getByRole('button', { name: 'Remove' }).click()
  await page.locator('dialog').getByRole('button', { name: 'Remove' }).click()
  await see('Snake was removed')

  await tab('Files')
  const data = Buffer.alloc(3_000_001, 'zerolink')
  await page.locator('input[type=file]').setInputFiles([{ name: 'big.bin', mimeType: 'application/octet-stream', buffer: data }])
  await see('big.bin is in Downloads')
  assert.ok(readFileSync(join(dir, 'Downloads', 'big.bin')).equals(data), 'the file changed on the way')
  await shot('4-files')

  await page.reload() // still paired, without a code
  await see('Connected')

  const other = await browser.newContext() // a code works once, and nothing without one
  const stranger = await other.newPage()
  await stranger.goto(first)
  await stranger.getByText('This code is too old').waitFor()
  await stranger.goto('about:blank')
  await stranger.goto(first.split('#')[0])
  await stranger.getByText('Pair this').waitFor()
  await stranger.screenshot({ path: join(out, '5-not-paired.png') })

  await page.goto('about:blank')
  await page.goto(link()) // pairing again replaces the entry of before
  await see('Paired with')
  await page.waitForTimeout(700)
  assert.equal(JSON.parse(readFileSync(join(dir, 'state.json'))).phones.length, 1)

  await page.getByRole('button', { name: 'Unpair' }).click()
  await page.locator('dialog').getByRole('button', { name: 'Unpair' }).click()
  await see('Unpaired')
  assert.equal(JSON.parse(readFileSync(join(dir, 'state.json'))).phones.length, 0)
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
