# Publishing to the Cardputer Zero store

| App | Folder | Package | Share code | In the store |
|---|---|---|---|---|
| PodShelf | `podshelf/` | podshelf | PDSH | yes |
| Finch | `jellyfin/` | finch-jellyfin | FNCH | yes |
| IPTV SmartZeros | `iptv/` | iptv-smartzeros | SMZR | yes |
| ProxZero | `proxmox/` | proxzero | PRXZ | yes |
| KeeZero | `keepass/` | keezero | KEEZ | yes |
| ZeroShark | `zeroshark/` | zeroshark | ZSHK | yes |
| CardPing | `cardping/` | cardping | PING | yes |
| Beyond Earth | `beyond-earth/` | beyond-earth | BYND | yes |
| Dirt Duel | `dirt-duel/` | dirt-duel | DIRT | yes |
| ZeroKick | `soccer/` | zerokick | KICK | yes |
| Zero Eleven | `zero-eleven/` | zeroeleven | ELVN | yes |
| ZLC | `zlc/` | zlc | ZLCP | yes |
| CloudStream ZR | `cloudstream-zr/` | cloudstream-zr | CSZR | in review |
| LabDash | `homelab-dashboard/` | labdash | LDSH | not submitted |
| FieldRack | `fieldrack/` | fieldrack | FRCK | in review |
| ESP32Flasher | `esp32flasher/` | esp32flasher | ESPF | in review |
| Zutty | `zutty/` | zutty-zero | ZTTY | in review |
| ZeroRouter | `router/` | zerorouter | ZRTR | in review |
| SiteBox | `sitebox/` | sitebox | STBX | not submitted |
| PortalPass | `portalpass/` | portalpass | PTPS | in review |
| ZeroLink | `companion/` | zerolink | ZLNK | yes (0.6.0, which cannot remove other apps) |

The version of each app is in its `app-builder.json`. Every listing has English, Simplified Chinese (zh-CN) and
Arabic (ar) titles and summaries.

## 1. Prepare

1. Raise the version in the app's `app-builder.json` and `version.txt` (KeeZero: `CMakeLists.txt`).
2. Build with `<app>/scripts/build-deb.sh`, put the `.deb` into `dist/`, remove the old one and update `dist/SHA256SUMS`.
3. `DRY_RUN=1 store/publish-all.sh <folder>` runs the same checks as the store's CI.

For a new app, first check that its name, package and share code are free in the store.

## 2. Publish

On any Linux, macOS or WSL machine with git, python3 and dpkg-deb, or on the Cardputer itself:

```sh
store/publish-all.sh podshelf   # one or more folders
store/publish-all.sh            # every app except ZeroLink
```

The first run shows a GitHub device code (`czdev login`): open github.com/login/device and enter it. `czdev` then
forks CardputerZero/packages to your account, uploads each `.deb` to a release in the fork and opens one pull request
per app. If the fork is behind, run `gh repo sync <you>/packages` first.

Later versions merge by themselves once the checks pass.

## 3. First release: a video

A maintainer reviews the first release of an app and asks for a short video of it running on a real device (30 to 60
seconds from a phone is fine). Wait for the "Package Validation Passed" comment on the pull request, then post the
video there. Use demo data or a test account, so that no real passwords, servers or subscriptions are visible.

## Changing only the listing

Edit the `store` section of the app's `app-builder.json` or its screenshots, then run `czdev publish --meta-only` in
the app folder.
