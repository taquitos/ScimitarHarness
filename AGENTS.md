# AGENTS.md — ScimitarHarness

Project rules, architecture invariants, and verification workflows for `ScimitarHarness` (68k Classic Macintosh AI chat harness + zero-dependency Python LAN relay).

---

## 1. Configuration & UI Design Rules (68k App)

- **All configuration MUST live in the unified `Settings...` (`⌘,`) dialog (`DLOG 129` / `DITL 129`):**
  - Every user-configurable option — Host IP, Port, Path, Model, API Key, Reasoning effort, Max tokens, Context window, Auto-compact %, Mac Tools, Turns, Auto-approve writes, Long-term memory, Default Coaching Mode, Evidence tags, System Prompt, Harness Prompt (custom `TEHandle` `UserItem` supporting up to 1024 bytes), and any future configurable option — must be edited inside the single **File → Settings...** dialog and persisted to `System Folder:Preferences:ScimitarHarness Prefs`.
  - Do **not** split configurable preferences into separate menu items or standalone dialogs.
- **Short model display in the main window:**
  - Hide full model/quantization IDs in the main chat UI (status bar, Working/Streaming messages) by showing only the leading segment via `Prefs_ShortModelName()`. Keep the full model string inside **Settings...** and outgoing API requests.
- **Target viewport:** All windows and dialogs (`WIND 128`, `ALRT 128`, `DLOG 129` Settings, `DLOG 130` Tool Approval, `DLOG 131` Archived Chats) must fit cleanly inside `640×360` below the 20px Mac OS menu bar (`y = 20..360`).
- **Color QuickDraw dialogs:** Keep empty `actb` / `dctb` resources where needed so dialogs get a full `CGrafPort` for Color QuickDraw rendering (`cicn` icons, tinted accents).

---

## 2. Classic 68k, MacTCP & Storage Constraints

- **Single-stream MacTCP reuse (`src/mactcp.c`):** Create one `TCPCreate` stream and reuse it across turns (`TCPClose` + `TCPAbort` after each turn, `TCPRelease` on shutdown) so Open Transport's MacTCP compatibility layer does not exhaust stream slots (`-23009`). On `TCPActiveOpen` `openFailed` (`-23015`), cleanly reset/recreate the stream so it is never left poisoned.
- **NAT router pacing:** Embedded Basilisk II NAT routers can send optimistic `SYN+ACK` and have small RX queues without full window flow control. Pause ~250 ms after `TCPActiveOpen` and send multi-segment POST bodies in paced ≤480-byte `TCPSend` chunks.
- **Keep application heap free for Open Transport:** Allocate offscreen `GWorld`s with `useTempMem` (falling back to app heap only if needed), store active chat sessions in Mac OS Temporary Memory (`TempNewHandle`), share large HTTP request scratch buffers, and maintain generous `SIZE (-1)` partition headroom (`2048 KB` preferred / `1536 KB` minimum).
- **Persistence & archiving (`src/chatstore.c`, `src/memory.c`, `src/skills.c`):**
  - Active chats (up to 8) persist to `System Folder:Preferences:ScimitarHarness Chats`; archived chats (up to 32 disk-backed sessions, zero RAM overhead) persist to `System Folder:Preferences:ScimitarHarness Archive` and are browsed via `DLOG 131`.
  - Long-term memory persists to `System Folder:Preferences:ScimitarHarness Memory` (plain text, SimpleText-editable).
  - Skills live in `System Folder:Preferences:ScimitarHarness Skills` using progressive disclosure (catalog only in system prompt; full skill loaded via `load_skill` or `/skill <name>`).
  - Mutating tools (`write_file`, `write_clipboard`) require explicit approval via `DLOG 130` unless **Auto-approve writes** is enabled.
- **Harness prompt, coaching & compaction contract:**
  - Send the configured Harness Prompt along with the first user message of a fresh/cleared session, and re-arm it immediately after every compaction so it is sent again with the first post-compaction message.
  - Auto-compaction triggers when context usage reaches `compact_pct` (`10–95%`, `0` disables); manual compaction is available via **File → Compact Context** (`⌘M`).
  - Send `X-Scimitar-Mode` (`coach|socratic|sparring|reference`), `X-Scimitar-Op` (`chat|title|compact|check`), and `X-Scimitar-Evidence` (`1|0`) on outgoing requests.
  - Keep assistant output plain-text English with zero inline markdown syntax (`**bold**`, `*italics*`, bullets, code fences) and avoid self-spoiling hints in follow-up questions.
  - `/check [claim]` streams into an amber `CHAT_ROLE_VERIFY` bubble and is saved/exported with the chat, but must **not** be appended to normal conversation history.

---

## 3. LAN Relay (`relay/scimitar_relay.py`) Conventions

- **Zero third-party dependencies:** `relay/scimitar_relay.py` and `relay/test_scimitar_relay.py` must run on Python 3 standard library only (`http.server`, `urllib`/`http.client`, `sqlite3`, `ssl`, `unittest`).
- **Policy & critic isolation:**
  - Enforce `--coach-policy` / `--coach-policy-file` / `--coach-policy-lock` server-side so locked clients cannot weaken coaching rules via `X-Scimitar-Mode` or custom system prompts.
  - On `X-Scimitar-Op: check` and `POST /v1/scimitar/check`, strip client `system`/`developer`/`tool` messages and tool definitions so the relay's critic prompt is the sole system instruction.
- **Classic Mac browser compatibility & conversation review UI:**
  - When `--log-db` is enabled, serve the read-only conversation review UI at `/` and `/conversations` (with `/api/conversations`, `/api/conversations/<id>`, `/api/conversations/<id>/export`, `/api/turns`, `/api/status`).
  - When combined with `--serve-bin`, automatically serve the lightweight HTML MacBinary II download page at `/` to classic Mac browsers (IE 3.x/4.x, Netscape 68k/PPC) while modern browsers get the review UI (with `/download` always available directly).
  - Pace SSE lines (`--pace-ms`, default `15` ms) and MacBinary downloads (`1 KiB / 60 ms`) for embedded NAT RX queues.
- **Test before committing:** Always run the full relay test suite after modifying `relay/`:
  ```sh
  python3 -m unittest discover -s relay -p 'test_*.py'
  ```

---

## 4. Build, Deploy & Privacy Hygiene

- **No secrets or PII in git:** Never commit API keys, tokens, personal LAN IPs, usernames, hostnames, Wi-Fi names, or private model identifiers anywhere in code, scripts, tests, or docs. Keep `scripts/deploy_relay.sh` fully parameterized via CLI flags and `SCIMITAR_*` environment variables.
- **Build 68k app:** `./scripts/build.sh` (Retro68 Docker image; produces `build/ScimitarHarness.bin` and `build/ScimitarHarness.dsk`).
- **Test relay:** `python3 -m unittest discover -s relay -p 'test_*.py'`
