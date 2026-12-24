# ZeroNod

A remote for [Claude Code](https://code.claude.com) on the M5Stack Cardputer Zero. Claude Code runs on your
PC, on a server or in the cloud. The Zero is its second screen and keyboard: about 10 MB of memory.

ZeroNod is unofficial. It works with Claude Code, but it is not made or endorsed by Anthropic.

| | | |
|---|---|---|
| ![Sessions](screenshots/03-home.png) | ![A file change](screenshots/04-ask.png) | ![A question](screenshots/08-question.png) |
| ![A chat](screenshots/10-tests.png) | ![New cloud chat](screenshots/19-new-cloud.png) | ![Arabic](screenshots/09-arabic.png) |

## What it does

- Lists the Claude Code sessions of your PC, those that need you first, with a sound.
- Shows commands, file changes and plans before you allow them, refuse them or say what to do instead. This
  also works for sessions in a normal terminal, where you can still answer as well.
- Answers Claude's questions.
- Starts new chats in your project folders and continues old ones. A chat that is open in a terminal goes on
  as a copy, because two windows can't share one chat.
- Starts cloud sessions and sends messages to them. Claude Code offers no way to read their answers, so TAB
  shows a QR code that opens the session in the Claude app.
- Arabic text, and Arabic typing with SHIFT+SPACE.

## Set up

1. Install `zeronod_<version>_arm64.deb` from [`dist/`](../dist/) on the Zero.
2. Install the helper where Claude Code runs. It needs no administrator rights.

   Linux, WSL or a server:

   ```sh
   curl -fsSL https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/main/zeronod/install.sh | sh
   ```

   Windows (PowerShell):

   ```powershell
   irm https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/main/zeronod/install.ps1 | iex
   ```

3. Open ZeroNod on the Zero, press P, and type `zeronod-pc pair <address> <code>` on the PC with what the
   screen shows. Restart Claude Code sessions that were open.

If you use Claude Code both in Windows and in WSL, install and pair the helper in both. Each shows up as a
computer of its own.

Cloud sessions need the PC to start them, but not to run. Sign in with `claude auth login`, and run `claude`
once in the project's folder so that Claude Code trusts it. The folder must be a git repository.

On a server where nobody stays signed in, run `loginctl enable-linger` once, so that the helper keeps running.

`zeronod-pc status` shows what is set up, `zeronod-pc unpair` removes everything again.

## Keys

| Key | |
|---|---|
| F X Z C | arrows, on every screen without typing |
| fn + F X | scroll a chat |
| TAB | open what Claude asks, or the QR code of a cloud session |
| ENTER | open, send; without text it stops Claude after a question |
| N / P / S / H | new chat, connect, settings, help |
| SHIFT+SPACE | Arabic or English |
| ESC | back; Claude goes on working |

A question never takes keys while you type. It waits behind TAB.

## Safety

- The Zero and the PC talk over TLS 1.3 in your own network. Pairing uses a code that works once and closes
  after five wrong tries. After that the PC accepts only the Zero's certificate, and the Zero only the PC's key.
- A paired Zero can run commands on your PC through Claude Code. If you lose it, run `zeronod-pc unpair`.
- "This session" allows the shown rule until that session ends. Nothing is written to your permission settings.
- The helper adds hooks to `~/.claude/settings.json`, which call it on `127.0.0.1` with a secret address. The
  file from before is kept as `settings.json.before-zeronod`.
- ZeroNod never sees your Claude account. The helper runs the `claude` program that you installed and signed in.

## Build and test

```sh
scripts/build-deb.sh      # the app
scripts/build-helper.sh   # the helper
cd src && go test ./...
ZERONOD_E2E=$(command -v claude) go test ./cmd/zeronod-pc   # with the real claude and a stand-in for its API
```
