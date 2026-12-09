Prebuilt arm64 .deb packages for Cardputer Zero (Debian 13). Unofficial, not yet in the store.

| App | Package | Version | Source |
|---|---|---|---|
| LabDash (homelab dashboard) | labdash | 0.1.0 | homelab-dashboard/ (PR #1) |
| Finch (Jellyfin client) | finch-jellyfin | 0.1.0 | jellyfin/ (PR #3) |
| KeeZero (KeePass viewer + TOTP) | keezero | 0.1.0-rev1 | keepass/ (branch keepass-viewer) |
| PodShelf (podcasts + Audiobookshelf) | podshelf | 0.1.1 | podshelf/ (PR #5) |

PodShelf 0.1.0 is intentionally not included: its 16-bit icon crashes APPLaunch. All icons in these packages are 8-bit PNG.

### Install on the device
```sh
gh release download v2026.12.09 -R Moo93egy/cardputer-zero-apps -p '*.deb' -D cz-apps
sudo apt install ./cz-apps/labdash_0.1.0_arm64.deb
journalctl --user -u APPLaunch -n 5 --no-pager
```
Install one at a time and check the launcher log between installs.
