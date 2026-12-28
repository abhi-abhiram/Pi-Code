# Lean Term

A very small terminal for Android, in Kotlin and C. One black screen, a real shell, no ads, no tracking, no libraries.

**Status: 0.1, early.** Android 8 or later.

## What it does

- Runs Android's own shell (`/system/bin/sh`) with 3,000 lines of scrollback
- True colour, wide characters, mouse support, and full-screen programs
- A slim key row (Esc, Tab, Ctrl, Alt, arrows, Paste) that shows only with the keyboard
- Pinch to zoom, drag to scroll, long-press and drag to copy

You get the commands Android ships with. Pi, Node.js and Git are an optional download, below.

## Run Pi, the coding agent

Paste this into the app once. It downloads about 80 MB and needs a 64-bit phone:

```sh
curl -fsSL https://raw.githubusercontent.com/abhi-abhiram/Pi-Code/main/setup-pi.sh | sh
```

Then type `. ~/.shrc` and `pi`. You also get Node.js, npm, Git, Bash, ripgrep and fd. They come from [Termux](https://github.com/termux/termux-packages), moved into this app's folder, so Termux itself isn't needed.

## Change it while it runs

Settings live in `~/lean.conf` and apply the moment the file is saved. In the app:

```sh
echo 'background = 101820' >> ~/lean.conf
echo 'keys = ESC TAB CTRL ← ↓ ↑ → | / - ~ PASTE' >> ~/lean.conf
```

Delete the file and reopen the app to get the defaults back. Shell settings are in `~/.shrc`.

## Build

Open the folder in Android Studio, or push to GitHub: the workflow in `.github/workflows` builds an APK and attaches it to each run.

To publish a release, add three repository secrets, then push a tag such as `v0.1.0`:

| Secret | Value |
|---|---|
| `KEYSTORE_B64` | Your signing keystore, base64 encoded |
| `KEYSTORE_PASSWORD` | Its password |
| `KEY_ALIAS` | The key's alias |

Keep the keystore private and backed up. Android only installs an update signed with the same key. Without the secrets, builds use a temporary key and can't update each other.

## Good to know

- The app asks for one permission, internet, so that commands such as `ping` work.
- It targets Android 9 (API 28) on purpose. From API 29, Android blocks running programs stored in an app's own folder. This also means it can't go on Google Play.
- Android may close the shell if the app stays in the background for a long time.

## Code

| File | Job |
|---|---|
| `app/src/main/c/term.c` | Terminal engine: bytes in, grid of cells out |
| `app/src/main/c/jni.c` | Pseudo-terminal, child process, bridge to Kotlin |
| `Session.kt` | One shell and its threads |
| `TermView.kt` | Drawing, touch, keyboard |
| `Config.kt` | `lean.conf` |
| `MainActivity.kt` | Window and key row |

MIT licence.
