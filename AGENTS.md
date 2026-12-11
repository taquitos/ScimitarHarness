# AGENTS.md — ScimitarHarness

Project rules and architecture conventions for `ScimitarHarness` (68k Classic Macintosh AI chat harness).

---

## 1. Configuration & UI Design Rules

- **All configuration MUST live in the unified `Settings...` (`⌘,`) dialog (`DLOG 129` / `DITL 129`):**
  - Every user-configurable option — Host IP, Port, Path, Model, API Key, Reasoning effort, Max tokens, Context window, Auto-compact %, System Prompt, Harness Prompt, and any future configurable option — must be edited inside the single **File → Settings...** dialog and persisted to `System Folder:Preferences:ScimitarHarness Prefs`.
  - Do **not** split configurable preferences into separate menu items or standalone dialogs.
- **Short model display in the main window:**
  - Hide full model/quantization IDs in the main chat UI (status bar, Working/Streaming messages) by showing only the leading segment via `Prefs_ShortModelName()`. Keep the full model string inside **Settings...** and outgoing API requests.
- **Target viewport:** All dialogs and windows must fit cleanly inside `640×360` below the 20px Mac OS menu bar (`y = 20..360`).

---

## 2. Classic 68k / MacTCP Constraints

- **Single-stream MacTCP reuse:** Create one `TCPCreate` stream and reuse it across turns (`TCPClose` + `TCPAbort` after each turn, `TCPRelease` on shutdown) so Open Transport's MacTCP compatibility layer does not exhaust stream slots (`-23009`).
- **Keep application heap free for Open Transport:** Allocate offscreen `GWorld`s with `useTempMem` (falling back to app heap only if needed), share large HTTP request scratch buffers, and maintain generous `SIZE (-1)` partition headroom (`2048 KB` preferred / `1536 KB` minimum).
- **Harness prompt & compaction contract:**
  - Send the configured Harness Prompt along with the first user message of a fresh/cleared session, and re-arm it immediately after every compaction so it is sent again with the first post-compaction message.
  - Auto-compaction triggers when context usage reaches `compact_pct` (`10–95%`, `0` disables); manual compaction is available via **File → Compact Context** (`⌘M`).

---

## 3. Privacy & Build Hygiene

- **No secrets or PII in git:** Never commit API keys, tokens, personal LAN IPs, usernames, hostnames, Wi-Fi names, or private model identifiers.
- **Build command:** `./scripts/build.sh` (Retro68 Docker image, produces `build/ScimitarHarness.bin` and `build/ScimitarHarness.dsk`).
