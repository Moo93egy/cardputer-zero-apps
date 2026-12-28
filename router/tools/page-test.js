// Opens the web page in a real browser, uses it, and takes pictures: node tools/page-test.js <address> <password>
// Runs inside tools/net-lab.sh: LAB_BROWSER="node <path>/tools/page-test.js". $PAGE_SHOTS: folder for the pictures.
const { chromium } = require('playwright');
const [url, password] = process.argv.slice(2), shots = process.env.PAGE_SHOTS;
(async () => {
  const browser = await chromium.launch({ args: ['--no-proxy-server'] });
  const page = await browser.newPage({ viewport: { width: 1100, height: 760 }, deviceScaleFactor: 2 });
  const wrong = [];
  page.on('pageerror', (e) => wrong.push(String(e)));
  page.on('console', (m) => { if (m.type() === 'error' && !/401/.test(m.text())) wrong.push(m.text()); });
  page.on('dialog', (d) => d.accept());
  const said = (t) => page.locator('#toast', { hasText: t }).waitFor({ timeout: 8000 });
  const shot = async (name) => { await page.waitForTimeout(300); if (shots) await page.screenshot({ path: `${shots}/web-${name}.png` }); };
  const tab = async (name) => { await page.getByRole('button', { name, exact: true }).click(); await page.waitForTimeout(400); };
  await page.goto(url);
  await page.getByLabel('Password').fill(password);
  await page.getByRole('button', { name: 'Sign in' }).click();
  await page.getByText('Networks behind the Zero').waitFor();
  await page.waitForTimeout(3500);
  await shot('overview');
  await tab('Ports'); await shot('ports');
  await tab('Networks');
  await page.getByLabel('Name', { exact: true }).first().fill('Office <b>1</b>');
  await page.getByRole('button', { name: 'Save' }).first().click(); await said('Saved');
  await page.getByRole('heading', { name: 'Office <b>1</b>' }).waitFor();  // text, not HTML
  await page.getByLabel('Name', { exact: true }).first().fill('Office');
  await page.getByRole('button', { name: 'Save' }).first().click(); await page.getByRole('heading', { name: 'Office', exact: true }).waitFor();
  await shot('networks');
  await tab('Machines'); await shot('machines');
  await tab('Rules');
  await page.getByLabel('Port', { exact: true }).last().fill('8080');
  await page.getByLabel('Machine', { exact: true }).last().fill('8.8.8.8');
  const add = page.getByRole('button', { name: 'Add', exact: true }).first();
  await add.click(); await said('must be in one of your networks');
  await page.getByLabel('Machine', { exact: true }).last().fill('192.168.20.50');
  await add.click(); await said('Added'); await shot('rules');
  await page.getByRole('button', { name: 'Remove' }).first().click(); await said('Removed');
  await tab('Routes'); await page.getByLabel('Protocol').selectOption('ospf'); await page.getByLabel('Area').waitFor(); await shot('routes');
  await tab('Settings'); await page.getByRole('button', { name: 'Show' }).click(); await page.getByText('table inet zerorouter {').waitFor(); await shot('settings');
  await page.setViewportSize({ width: 390, height: 800 }); await tab('Overview');
  if (await page.evaluate(() => document.documentElement.scrollWidth > innerWidth)) wrong.push('too wide on a phone');
  await shot('phone');
  await page.getByRole('button', { name: 'Sign out' }).click(); await page.getByLabel('Password').waitFor();
  await browser.close();
  for (const w of wrong) console.log('page:', w);
  process.exit(wrong.length ? 1 : 0);
})().catch((e) => { console.log(String(e).slice(0, 600)); process.exit(1); });
