Prebuilt arm64 .deb packages for Cardputer Zero (Debian 13). Unofficial, not yet in the store.

| App | Package | Version | Source |
|---|---|---|---|
| LabDash (homelab dashboard) | labdash | 0.2.0 | homelab-dashboard/ |
| Finch (Jellyfin client) | finch-jellyfin | 0.3.0 (Arabic) | jellyfin/ (PR #12, on top of #9) |
| KeeZero (KeePass viewer + TOTP) | keezero | 0.1.0-rev1 | keepass/ (branch keepass-viewer) |
| PodShelf (podcasts + Audiobookshelf) | podshelf | 0.4.0 (Arabic, Norwegian lessons) | podshelf/ (PR #12, on top of #11) |
| IPTV SmartZeros (Xtream Codes + M3U) | iptv-smartzeros | 0.2.0 (Arabic) | iptv/ (PR #12, on top of #10) |
| ProxZero (Proxmox VE client) | proxzero | 0.1.0 | proxmox/ (PR #14) |

Older versions were removed from dist/ (still in git history). PodShelf 0.1.0 must never be installed: its 16-bit icon crashes APPLaunch. All icons in these packages are 8-bit PNG.

Arabic (Finch 0.3.0, PodShelf 0.4.0, IPTV SmartZeros 0.2.0): Arabic titles show joined and right to left; Shift+Space in a text box switches the keyboard between English and Arabic.

### Install on the device
```sh
gh release download v2026.12.09 -R Moo93egy/cardputer-zero-apps -p '*.deb' -D cz-apps
sudo apt install ./cz-apps/labdash_0.2.0_arm64.deb
journalctl --user -u APPLaunch -n 5 --no-pager
```
Install one at a time and check the launcher log between installs.
