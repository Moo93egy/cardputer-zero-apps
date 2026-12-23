# Submitting the apps to the Cardputer Zero store

Everything the store checks automatically already passes for every app
(`DRY_RUN=1 store/publish-all.sh` runs the same policy script the store's CI
runs). What is left needs Osama's GitHub account and his device.

| App | Folder | Package | Version | Share code | Store lint |
|---|---|---|---|---|---|
| PodShelf | `podshelf/` | podshelf | 0.4.0 | PDSH | passes |
| KeeZero | `keepass/` | keezero | 0.2.0-rev1 | KEEZ | passes |
| Finch | `jellyfin/` | finch-jellyfin | 0.3.0 | FNCH | passes |
| LabDash | `homelab-dashboard/` | labdash | 0.2.0 | LDSH | passes |
| IPTV SmartZeros | `iptv/` | iptv-smartzeros | 0.2.0 | SMZR | passes |
| Proxmox app | `proxmox/` | (added when it lands) | | | |
| ZeroShark | `zeroshark/` | zeroshark | 0.1.0 | ZSHK | passes |
| CardPing | `cardping/` | cardping | 0.4.0 | PING | passes |
| Beyond Earth | `beyond-earth/` | beyond-earth | 0.6.0 | BYND | passes |
| ZeroLink | `companion/` | zerolink | 0.3.0 | ZLNK | passes |
| Dirt Duel | `dirt-duel/` | dirt-duel | 0.2.0 | DIRT | passes |
| ZeroKick | `soccer/` | zerokick | 0.3.1 | KICK | passes |

Titles, package names and share codes were checked against all 364 apps in
CardputerZero/packages on 2026-12-13, and those of CardPing, Beyond Earth and
ZeroLink against all 441 apps on 2026-12-22, and those of Dirt Duel and ZeroKick against all 460 apps on
2026-12-23: none is taken. Every listing has
English, Simplified Chinese (zh-CN) and Arabic (ar) titles and summaries.

## 1. Record a demo video per app

The first release of each app is reviewed by a maintainer, who asks for "a
short video of the app running on a real device (a phone recording is fine)",
posted as a comment on the store PR. 30 to 60 seconds each is plenty:

- **PodShelf**: open it, search a podcast, subscribe, play an episode, show the player (skip, speed), show the Downloads tab.
- **KeeZero**: unlock a test vault (not your real one), open a group, show an entry, show a TOTP code counting down, search.
- **Finch**: sign in or start demo mode (`FINCH_DEMO=1`), browse Home and a library, open a film, play a few seconds.
- **LabDash**: demo mode (press D), page through the tiles, open a detail view.
- **IPTV SmartZeros**: demo provider (`SMARTZEROS_DEMO=1`), open live TV, change channels, open the guide, open Movies.
- **CardPing**: a solo match with a few long rallies, then, with a second device, host and join a match.
- **Beyond Earth**: start a world, speed it up, open a town and a person, start a great work, look at another era.
- **ZeroLink**: both the phone and the device in the picture: pair with the code, join Wi-Fi from the phone, install an app, hold ESC to shut down. Never show passwords.
- **Dirt Duel**: pick weapons, a few turns against the computer with different weapons, the result; with a second device, a few turns over Wi-Fi.
- **ZeroKick**: choose two teams, play until a goal and its replay, show the pause menu.

Use demo data or a test account so no real passwords, servers or IPTV
credentials appear in the video.

## 2. Publish (one command)

On the Cardputer over SSH (or any Linux, macOS or WSL machine with git,
python3 and dpkg-deb):

```sh
gh repo clone Moo93egy/cardputer-zero-apps
cd cardputer-zero-apps
store/publish-all.sh            # all apps
store/publish-all.sh podshelf   # or just some
```

The first run shows a GitHub device code (`czdev login`): open
github.com/login/device and enter it. `czdev` then forks
CardputerZero/packages to your account, uploads each `.deb` to a release in
the fork and opens one PR per app. It prints each PR link.

## 3. Post the videos

On each PR, wait for the "Package Validation Passed" comment, then upload the
app's video as a comment. A maintainer merges it and the app appears in the
store. Later versions merge automatically.

## Store listing changes later

Edit the `store` section of the app's `app-builder.json` (or its
screenshots), then from the app folder run `czdev publish --meta-only`.
