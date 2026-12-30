// Opens the web page in a real browser, uses it, and takes pictures: node tools/page-test.js <address> <password>
// Runs inside tools/net-lab.sh: LAB_BROWSER="node <path>/tools/page-test.js". $PAGE_SHOTS: folder for the pictures.
const { chromium } = require('playwright');
const [url, password] = process.argv.slice(2), shots = process.env.PAGE_SHOTS;
(async () => {
  const browser = await chromium.launch({ args: ['--no-proxy-server'] });
  const page = await browser.newPage({ viewport: { width: 1280, height: 900 }, deviceScaleFactor: 2, colorScheme: 'dark' });
  page.setDefaultTimeout(8000);
  const wrong = [];
  page.on('pageerror', (e) => wrong.push(String(e)));
  page.on('console', (m) => { if (m.type() === 'error' && !/401/.test(m.text())) wrong.push(m.text()); });
  page.on('dialog', (d) => d.accept());
  const said = (t) => page.locator('#toast', { hasText: t }).waitFor();
  const shot = async (name) => { await page.waitForTimeout(300); if (shots) await page.screenshot({ path: `${shots}/web-${name}.png` }); };
  const button = (name) => page.getByRole('button', { name, exact: true });
  const tab = async (name) => { await page.locator('#tabs').getByRole('button', { name, exact: true }).click(); await page.waitForTimeout(400); };
  await page.goto(url);
  await page.getByLabel('Password').fill(password);
  await button('Sign in').click();
  await page.getByRole('heading', { name: 'Internet traffic' }).waitFor();
  // Simple shows less than advanced.
  for (const [mode, pages] of [['Advanced', 9], ['Simple', 4], ['Advanced', 9]]) {
    await button(mode).click();
    await page.waitForFunction((n) => document.querySelectorAll('#tabs button').length === n, pages);
  }
  await page.waitForTimeout(3000);
  await shot('overview');
  await page.locator('.chart svg').hover(); await page.locator('#tip', { hasText: 'Download' }).waitFor(); await page.mouse.move(0, 0);
  await button('Show as a table').click(); await page.getByRole('columnheader', { name: 'Upload' }).waitFor(); await button('Show the graph').click();

  await tab('Machines'); await page.getByLabel('Search').fill('no such machine'); await page.getByText('Nothing found.').waitFor(); await page.getByLabel('Search').fill('');
  await shot('machines');
  await page.locator('tr.open').first().click(); await page.locator('#drawer').getByLabel('Name').fill('Test <i>1</i>'); await shot('machine'); await button('Save').click(); await said('Saved');
  await page.locator('tr.open', { hasText: 'Test <i>1</i>' }).click();  // text, not HTML
  await page.locator('#drawer').getByLabel('Name').fill(''); await button('Save').click(); await said('Saved');

  await tab('Ports'); await shot('ports');
  await page.locator('.port').nth(1).click(); await page.getByLabel('VLAN number').fill('30'); await shot('port'); await page.locator('#drawer').getByRole('button', { name: 'Add' }).click(); await said('VLAN added');
  await page.locator('tr.open', { hasText: 'VLAN 30' }).click(); await button('Remove this VLAN').click(); await said('VLAN removed');

  await tab('Networks');
  const name = page.getByLabel('Name', { exact: true }).first(), old = await name.inputValue();
  await name.fill('Office <b>1</b>'); await button('Save').first().click(); await said('Saved');
  await page.getByRole('heading', { name: 'Office <b>1</b>' }).waitFor();
  await name.fill(old); await button('Save').first().click(); await page.getByRole('heading', { name: old, exact: true }).waitFor();
  await page.getByLabel('Upload limit').first().waitFor({ state: 'hidden' }); await page.getByText('More settings').first().click(); await page.getByLabel('Upload limit').first().fill('7'); await button('Save').first().click(); await said('Saved');
  await page.getByText('More settings').first().click(); if (await page.getByLabel('Upload limit').first().inputValue() !== '7') wrong.push('the folded settings are not saved');
  await shot('networks');

  await tab('Rules');
  await page.getByLabel('Port', { exact: true }).last().fill('8099');
  await page.getByLabel('Machine', { exact: true }).last().fill('8.8.8.8');
  await button('Add').first().click(); await said('must be in one of your networks');
  await page.getByLabel('Machine', { exact: true }).last().fill('192.168.20.50');
  await button('Add').first().click(); await said('Added'); await shot('rules');
  await page.locator('section', { hasText: 'Port forwards' }).getByRole('button', { name: 'Remove' }).last().click(); await said('Removed');

  await tab('Routes'); await page.getByLabel('Protocol').selectOption('ospf'); await page.getByLabel('Area').waitFor(); await shot('routes');
  await tab('Events'); await page.getByText('Router switched on').first().waitFor();

  await tab('Settings');
  await page.getByLabel('Name servers').selectOption('own'); await page.getByLabel('My own, one').fill('nonsense'); await button('Save').first().click(); await said('Type one to three name servers');
  await page.getByLabel('My own, one').fill('9.9.9.9'); await button('Save').first().click(); await said('Saved');
  // Access from home. In the demo Tailscale says yes to everything, in the lab there is none.
  const home = page.locator('section', { hasText: 'Reach machines behind this Zero' });
  await home.getByRole('combobox').first().selectOption('p'); await home.getByRole('textbox', { name: 'Machine', exact: true }).fill('192.168.20.50'); await home.getByLabel('Its port').fill('22'); await button('Share it').click(); await said("Zero's own SSH");
  await home.getByLabel('Port at the Zero').fill('2222'); await button('Share it').click(); await said('Shared');
  await button('Open it').click(); await said('Opened'); await shot('home');
  await tab('Overview'); await page.getByText('Open from home').first().waitFor(); await button('Close it').click(); await said('Closed');
  await tab('Settings'); await button('Stop sharing 192.168.20.50, port 22').click(); await said('Removed');
  // A backup brings the older settings back.
  const [file] = await Promise.all([page.waitForEvent('download'), button('Save a backup').click()]), path = await file.path();
  const kept = require('fs').readFileSync(path, 'utf8');
  if (!/"dns": "9.9.9.9"/.test(kept) || /\$/.test(kept)) wrong.push('the backup is not right');
  await page.getByLabel('Name servers').selectOption(''); await button('Save').first().click(); await page.waitForTimeout(600);
  require('fs').writeFileSync('/tmp/page-test-backup.json', kept);
  await page.getByLabel('Backup file').setInputFiles('/tmp/page-test-backup.json'); await said('Settings restored');
  if (await page.getByLabel('My own, one').inputValue() !== '9.9.9.9') wrong.push('the backup was not restored');
  await page.getByLabel('Name servers').selectOption(''); await button('Save').first().click(); await page.waitForTimeout(600);
  await button('Show').click(); await page.getByText('table inet zerorouter {').waitFor(); await shot('settings');

  await tab('Set up'); await shot('setup');
  await button('Set it up').click(); await said('The router is set up');
  await page.getByRole('heading', { name: 'Internet traffic' }).waitFor();
  await page.setViewportSize({ width: 390, height: 844 }); await button('Light or dark').click(); await page.waitForTimeout(3000);
  if (await page.evaluate(() => document.documentElement.scrollWidth > innerWidth)) wrong.push('too wide on a phone');
  await shot('phone');
  await button('Sign out').click(); await page.getByLabel('Password').waitFor();
  await browser.close();
  for (const w of wrong) console.log('page:', w);
  process.exit(wrong.length ? 1 : 0);
})().catch((e) => { console.log(String(e).slice(0, 900)); process.exit(1); });
