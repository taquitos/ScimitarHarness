# ScimitarHarness

<p>
  <a href="LICENSE"><img src="https://img.shields.io/badge/License-MIT-blue.svg" alt="License: MIT" height="20"></a>
  <a href="#quick-start"><img src="https://img.shields.io/badge/Mac%20OS-7.x%20%E2%80%93%208.1-6b7280.svg" alt="Platform: 68k Mac" height="20"></a><br>
  <a href="https://mydoghatestechnology.com/"><img src="https://img.shields.io/badge/by-My%20Dog%20Hates%20Technology-111827.svg" alt="My Dog Hates Technology" height="20"></a>
  <a href="https://x.com/taquitos"><img src="https://img.shields.io/badge/X-@taquitos-000000.svg?logo=x&logoColor=white" alt="X @taquitos" height="20"></a>
</p>

A lightweight, native 68k classic Macintosh AI chat harness (System 7 / Mac OS 8.1) built with [Retro68](https://github.com/autc04/Retro68), paired with a zero-dependency Python 3 **LAN Harness Relay** ([`relay/scimitar_relay.py`](relay/scimitar_relay.py)).

ScimitarHarness talks over classic **MacTCP (`.IPP`)** to any OpenAI-compatible HTTP/1.0 Server-Sent Events (`text/event-stream`) endpoint (`POST /v1/chat/completions`) and streams responses live into a flicker-free, double-buffered Color QuickDraw chat bubble view.

Tested on Mac OS 8.1 running on an M5Stack Tab5 (`M5Tab-Macintosh` / Basilisk II) and designed to work on any 68k Mac or emulator with MacTCP or Open Transport TCP/IP.

| ScimitarHarness on Mac OS 8.1 | Harness Relay — Conversation Review UI |
| --- | --- |
| ![ScimitarHarness running on Mac OS 8.1 showing evidence-tagged Socratic coaching bubbles](screenshots/scimitar-chat.png) | ![ScimitarHarness LAN Relay web UI reviewing logged conversations, thinking traces, and evidence tags](screenshots/scimitar-relay-ui.png) |

## Why the Harness Relay (`relay/scimitar_relay.py`) Is Needed

In practice, you should run the included [**Harness Relay (`relay/scimitar_relay.py`)**](relay/scimitar_relay.py) on a modern host on your LAN (macOS, Linux, or Raspberry Pi) between your classic Mac and your LLM backend. Classic 68k Macintosh networking cannot safely or reliably talk directly to modern AI endpoints on its own—the relay provides five essential capabilities:

1. **TLS / HTTPS termination:** Classic MacTCP / Open Transport on 68k Macs cannot negotiate modern TLS 1.2/1.3 HTTPS. The relay accepts plain HTTP/1.0 from the classic Mac and forwards over HTTPS (or to loopback/SSH-tunneled local servers).
2. **Server-side API key isolation:** Keeps Bearer API keys on the modern LAN host (`--api-key-file` or `SCIMITAR_API_KEY`) instead of storing credentials in plaintext on a classic Mac disk.
3. **Embedded NAT & MacTCP stream pacing:** Gently paces SSE lines (`--pace-ms`, default `15` ms) and over-the-air MacBinary downloads (`1 KiB / 60 ms`) so small embedded NAT RX queues (such as `M5Tab-Macintosh`'s ESP32-P4 Wi-Fi router) do not drop packets.
4. **Server-enforced coaching policies, evidence tags & `/check` critic:** Enforces `--coach-policy` / `--coach-policy-lock`, injects the `[FACT]`/`[STEP]`/`[ASSUMPTION]`/`[CHECK]` tagging contract (`--evidence-tags`), and runs isolated `/check` verification passes with an optional `--critic-model`.
5. **Conversation logging, review web UI & OTA deployment:** `--log-db` records conversations, thinking traces, tool calls, and `/check` audits to SQLite and serves the read-only review webpage (pictured above) with Markdown export, while `--serve-bin` lets classic Mac browsers download updated `ScimitarHarness.bin` builds directly over plain HTTP.

> Only an unauthenticated, plain-HTTP local LAN LLM server (for example, Ollama or `llama-server` bound directly to `0.0.0.0` without coaching-policy enforcement, `/check` critic isolation, or conversation logging) can be targeted directly from **File → Settings...** without the relay.

## Features

- **Classic Macintosh Tool Calling & Multi-Step Agent Loop (`src/tools.c`, `src/mactcp.c`)**:
  - Streams OpenAI `delta.tool_calls` (including parallel tool calls), executes native 68k Macintosh tools locally, displays compact teal inline **Tool** cards + an animated spinning gear indicator, and feeds `role: "tool"` results back into the LLM up to a configurable `max_turns` cap (`1–20`).
  - Built-in classic Mac tools:
    - `get_mac_info` — current Mac local date/time, Mac OS version (`Gestalt`), free app/temp RAM, and mounted volumes.
    - `list_files` — lists mounted volumes or classic HFS folder contents with sizes and 4-char Mac file types.
    - `read_file` — reads plain text from any classic Mac HFS path.
    - `write_file` — creates/appends SimpleText (`ttxt`/`TEXT`) files on the Mac disk with native `\r` line endings.
    - `read_clipboard` / `write_clipboard` — reads from or writes to the classic Mac Clipboard (`Scrap Manager`).
    - `memory` — reads, appends, replaces, or clears persistent cross-chat long-term memory (`System Folder:Preferences:ScimitarHarness Memory`).
    - `load_skill` — loads full instructions for any skill in `System Folder:Preferences:ScimitarHarness Skills` on demand.
  - **Tool Approval dialog (`DLOG 130`)**: mutating disk/clipboard tools (`write_file`, `write_clipboard`) prompt **Allow Once / Allow Session / Deny** unless **Auto-approve writes** is checked in **Settings...**.
- **Skills with Progressive Disclosure & `/slash` Commands (`src/skills.c`, `src/main.c`)**:
  - Auto-creates `System Folder:Preferences:ScimitarHarness Skills` and seeds 3 SimpleText starter skills (`mac-organizer`, `retro-coder`, `note-taker`). Drop any `.txt`/`.md` skill file (with optional `---` `name:`/`description:` frontmatter) into that folder and run `/skills` to reload.
  - Only the compact name + 1-line description catalog is advertised in the system prompt; full skill instructions are loaded on demand via `load_skill(name)` or `/skill <name> [prompt]` (or `/<skill-name> [prompt]`).
  - Built-in slash commands: `/help`, `/skills`, `/skill <name> [prompt]`, `/memory`, `/remember <fact>`, `/forget`, `/new`, `/archive`, `/archived`, `/unarchive <n>`, `/clear`, `/compact`, `/export`, `/reasoning <effort>`, `/mode [coach|socratic|sparring|reference]`, `/check [claim]`.
- **Persistent Chat Sessions, Archiving, Export & Long-Term Memory (`src/chatstore.c`, `src/memory.c`)**:
  - Automatically saves active chats (titles, conversation history, bubbles, and context stats) to `System Folder:Preferences:ScimitarHarness Chats` and restores them across quits and reboots.
  - **Chat Archiving**: move completed chats out of the active sidebar into `System Folder:Preferences:ScimitarHarness Archive` (up to 32 disk-backed sessions with zero RAM overhead) via the sidebar **Archive** button, **File → Archive Chat** (`⌘R`), or `/archive`. Creating a 9th active chat also auto-archives the oldest active chat instead of discarding it.
  - **Archived Chats Browser (`DLOG 131`)**: click **Archived (N)** in the sidebar footer, choose **File → Archived Chats...** (`⌘L`), or run `/archived` to browse archived chats with timestamps, message counts, and prompt previews, then **Unarchive** (or double-click) to restore, **Export...** to SimpleText on the Desktop, or **Delete** permanently.
  - **Long-term memory** (`System Folder:Preferences:ScimitarHarness Memory`, editable in SimpleText) is automatically injected into new chats when **Long-term memory** is enabled in **Settings...**.
  - **File → Export Chat...** (`⌘E` or `/export`) saves the active conversation as a SimpleText `.txt` file on the Desktop.
- **Multiple independent chats with LLM auto-naming (`src/chatstore.c`, `src/chatview.c`)**:
  - Left-hand Platinum **Chats** sidebar (`+ New` button or `File → New Chat` / `⌘N`, up to 8 concurrent chats stored in Mac OS Temporary Memory via `TempNewHandle`).
  - After the first exchange in a new chat, the LLM automatically generates a concise **5–8 word title** describing the initial prompt (displayed in both the sidebar and the window title bar).
  - Click any chat in the sidebar to switch instantly with isolated conversation history, chat bubbles, harness prompt state, and context meter (`File → Delete Chat` / `⌘D` removes the active chat).
- **Color QuickDraw chat bubbles (`src/chatview.c`)**: double-buffered offscreen `GWorld` viewport with user messages in right-aligned cobalt-blue bubbles, LLM responses in left-aligned Platinum gray bubbles, centered system status pills, and soft-red error bubbles.
- **Live state animations**:
  - **Ready**: gently breathing green status orb.
  - **Connecting**: rotating 8-dot radar spinner in the status bar + 3 bouncing dots in a pending left bubble.
  - **Working**: classic Mac sliding blue barber-pole progress capsule in both the status bar and pending bubble while waiting for first tokens.
  - **Thinking**: pulsing golden 4-point sparkle + warm cream `Assistant (thinking)` bubble with live character counter whenever reasoning models emit `delta.reasoning_content` or `delta.reasoning`.
  - **Streaming**: 4-bar live token equalizer wave in the status bar + blinking blue caret at the tip of the growing assistant bubble.
  - **Compacting**: animated inward-compressing indigo chevrons (`>▪<`) in both the status bar and a lavender `ScimitarHarness (compacting)` bubble while summarizing conversation context.
  - **Naming**: animated sparkle in the status bar and sidebar while the LLM generates a 5–8 word chat title.
  - **Error**: crisp red `!` badge + soft-red error bubble.
- **Short model badge & live context meter**: hides long model/quantization suffixes in the main UI (showing only the leading model family token, e.g., `GLM` or `Qwen3`) and renders a color-coded status-bar context gauge with an auto-compact threshold tick plus live `Ctx used/total (free)` counts (using exact SSE `usage` when reported, with automatic local token estimation fallback).
- **Harness prompt & automatic context compaction**:
  - Configurable **Harness Prompt** (in **File → Settings...** / `⌘,`) injected automatically along with the first user message of a session and re-injected right after every compaction.
  - **Auto-compaction** triggers automatically when context usage reaches a configurable percentage of the context window (`compact_pct`, `10–95%`, or `0` to disable), summarizing prior turns into a compact memory block and resetting the context meter; also triggerable manually via **File → Compact Context** (`⌘M`).
- **Native 68k async MacTCP client** (`PBControlAsync` on `.IPP`): reuses a single MacTCP stream cleanly across turns (`TCPClose` + `TCPAbort` between turns, `TCPRelease` on quit); UI stays responsive while connecting and streaming; press `⌘.` or click **Stop** to cancel mid-stream.
- **Real-time SSE token streaming**: parses `data: {...}` `choices[0].delta.content` and `delta.reasoning_content` / `delta.reasoning` chunks incrementally, decoding JSON escapes and common UTF-8 punctuation cleanly into classic Mac text (`\r` line breaks, MacRoman/ASCII).
- **Multi-turn conversation history**: keeps recent turns in memory; `Edit → Copy` (`⌘C`) copies selected input or the latest assistant reply, and `File → Clear Chat` (`⌘K`) resets the thread.
- **Unified configuration & persistent preferences**: all configurable options live together in **File → Settings...** (`⌘,`) and save as plain text in `System Folder:Preferences:ScimitarHarness Prefs` (also editable directly in SimpleText):
  - Host IPv4 address & TCP port
  - Endpoint path (default `/v1/chat/completions`)
  - Model ID
  - Optional Bearer API key
  - Optional `reasoning_effort` parameter (omitted when blank)
  - `max_tokens` limit (`0` = omit / server default, or `16–1,000,000`)
  - `context_window` size & `compact_pct` auto-compaction threshold (`0` = off, `10–95%`)
  - `tools` enable toggle, `max_turns` agent loop cap (`1–20`), `auto_approve_writes` toggle, and `memory` (long-term memory) toggle
  - Default coaching **Mode** (click-to-cycle: Coach / Socratic / Sparring / Reference; saved as `default_mode=`)
  - **Evidence tags** checkbox (on by default; saved as `evidence_tags=1|0`; missing in older prefs files = on)
  - Custom system prompt & harness prompt
- **Coaching modes (`/mode`)**: each chat has its own mode, shown as a tag in the status bar and sent on every request as `X-Scimitar-Mode: <coach|socratic|sparring|reference>` plus `X-Scimitar-Op: <chat|title|compact|check>` and `X-Scimitar-Evidence: <1|0>` (the **Evidence tags** Settings toggle). Use `/mode` to show the current mode or `/mode <coach|socratic|sparring|reference>` (`ref` is accepted as an alias) to change it for the active chat; new chats start from the **Settings...** default. The mode is stored with the chat, and existing chat/archive files from older builds load unchanged using the default mode. The relay turns the mode into a coaching system prompt (see below).
- **Evidence tags**: when **Evidence tags** is enabled in **Settings...**, every request carries `X-Scimitar-Evidence: 1` so a relay running with `--evidence-tags auto|on` can ask the model to start paragraphs with `[FACT]`, `[STEP]`, `[ASSUMPTION]`, or `[CHECK]`. Assistant and Verification bubbles render each tagged paragraph with a tinted row, a 3px left accent bar, and a colored tag prefix (`[FACT]` blue, `[STEP]` indigo, `[ASSUMPTION]` amber, `[CHECK]` green). Tags are plain text, matched case-insensitively at the start of a paragraph; untagged text and models that ignore the tags render exactly as before.
- **Verification (`/check [claim]`)**: runs a skeptical second pass over the latest assistant reply and streams the result into an amber **Verification** bubble. `/check` verifies the whole reply; `/check <claim>` focuses the verifier on one specific claim. The request is sent with `X-Scimitar-Op: check` and carries the original question plus the reply (and optional claim). With `scimitar_relay.py` the relay swaps in its critic prompt and optional `--critic-model`; without a relay a built-in fallback verifier prompt is used. The verification is shown and saved/exported with the chat (as `Verification`) but is **not** added to the conversation history, so normal chat context and repeated `/check` calls keep referencing the real assistant reply. With no assistant reply yet, `/check` explains that nothing is available to check.
- **Harness Relay (`relay/scimitar_relay.py`)**: zero-dependency Python 3 LAN bridge providing HTTPS termination, server-side API key storage, NAT/MacTCP SSE pacing, enforced coaching policies, `/check` critic isolation, SQLite conversation logging with a modern review webpage, and over-the-air MacBinary deployment.

## Quick Start

### 1. Build the 68k Mac Application

Requires Docker (`--platform linux/amd64` is used automatically for Apple Silicon hosts via Rosetta):

```sh
./scripts/build.sh
```

Outputs:
- `build/ScimitarHarness.bin` — MacBinary II application (`APPL`)
- `build/ScimitarHarness.dsk` — 800K HFS disk image containing `ScimitarHarness`

### 2. Run the Harness Relay (`relay/scimitar_relay.py`)

Run [`relay/scimitar_relay.py`](relay/scimitar_relay.py) on a modern machine on the same LAN as your classic Mac. See [Why the Harness Relay Is Needed](#why-the-harness-relay-relayscimitar_relaypy-is-needed) above — it is required for HTTPS endpoints, API key isolation, NAT stream pacing, server-enforced coaching policies, `/check` critic passes, and conversation logging (only unauthenticated plain-HTTP LAN servers can be connected directly without it).

```sh
# Local Ollama
python3 relay/scimitar_relay.py --upstream http://127.0.0.1:11434 --default-model llama3.2

# Authenticated local or SSH-tunneled server (key loaded from file at runtime)
python3 relay/scimitar_relay.py \
  --upstream http://127.0.0.1:8080 \
  --api-key-file ~/.config/llm/api-key \
  --reasoning-effort none

# Remote HTTPS OpenAI-compatible endpoint
SCIMITAR_API_KEY="sk-..." python3 relay/scimitar_relay.py \
  --upstream https://api.openai.com \
  --default-model gpt-4o-mini
```

All relay options can also be passed via environment variables:
`SCIMITAR_BIND`, `SCIMITAR_PORT`, `SCIMITAR_UPSTREAM_URL`, `SCIMITAR_API_KEY`, `SCIMITAR_API_KEY_FILE`, `SCIMITAR_DEFAULT_MODEL`, `SCIMITAR_REASONING_EFFORT`, `SCIMITAR_PACE_MS`, `SCIMITAR_SERVE_BIN`, `SCIMITAR_LOG_DB`.

Conversation logging & review webpage:

- `--log-db <path>` (`SCIMITAR_LOG_DB`): persist relayed conversations, turns, thinking traces, tool calls, `/check` verifications, and compactions to a local SQLite database and serve a read-only conversation review webpage at `http://<host-lan-ip>:<port>/` (also available at `/conversations`, with Markdown export at `/api/conversations/<id>/export`).
- When combined with `--serve-bin`, modern browsers see the conversation review UI (with a download link in the header), while classic Mac browsers (e.g., Internet Explorer 3.x/4.x or Netscape on 68k/PPC) automatically receive the lightweight HTML download page at `/` (also available directly at `/download`).

Coaching policy options (applied by the relay using the client's `X-Scimitar-Mode` header):

- `--coach-policy <off|coach|socratic|sparring|reference>` (`SCIMITAR_COACH_POLICY`): base policy preset injected as a system message (`off` disables injection unless the client selects a mode).
- `--coach-policy-file <path>` (`SCIMITAR_COACH_POLICY_FILE`): load a custom policy text from a file instead of a preset.
- `--coach-policy-lock` (`SCIMITAR_COACH_POLICY_LOCK`): prevent clients from weakening the relay's base policy via `X-Scimitar-Mode`.

Evidence and verification options:

- `--evidence-tags <auto|on|off>` (`SCIMITAR_EVIDENCE_TAGS`): `auto` (default) adds the `[FACT]`/`[STEP]`/`[ASSUMPTION]`/`[CHECK]` tagging contract only when the client sends `X-Scimitar-Evidence: 1`; `on` adds it unless the client opts out (or the policy is locked); `off` never adds it.
- `--critic-model <model>` (`SCIMITAR_CRITIC_MODEL`): optional model override for `/check` verification requests (`X-Scimitar-Op: check`); defaults to the request's model.
- `POST /v1/scimitar/check` is also accepted (even under `--coach-policy-lock`) with either OpenAI `messages` or `{"user_prompt", "assistant_reply", "claim"}` and is forwarded to the upstream chat completions endpoint. On every check request the relay drops client `system`/`developer`/`tool` messages and `tools`/`tool_choice`/`functions`, so its critic prompt is the only system message. The critic only audits an existing reply and won't solve new questions. With `--coach-policy-lock` and an active policy, the client's turns are also flattened into one labelled "material to audit" user message.

Relay tests and service deployment:

```sh
# Run the relay test suite (Python 3 stdlib only)
python3 -m unittest discover -s relay -p 'test_*.py'

# Deploy as a background service (systemd --user on Linux or LaunchAgent on macOS) over SSH
./scripts/deploy_relay.sh --host user@lan-host --upstream http://127.0.0.1:11434
```

### 3. Deploy to Your Classic Mac

**Option A — Over-the-air via a classic Mac web browser (no disk/SD swap):**

Start the relay with `--serve-bin build/ScimitarHarness.bin`:

```sh
python3 relay/scimitar_relay.py \
  --upstream http://127.0.0.1:11434 \
  --serve-bin build/ScimitarHarness.bin
```

Open `http://<host-lan-ip>:18006/` in Internet Explorer 3.x/4.x or Netscape on your classic Mac and click **Download ScimitarHarness.bin**. The browser automatically decodes MacBinary II into a runnable `ScimitarHarness` application on your Desktop.

**Option B — Copy directly into an HFS disk image (`hfsutils`):**

```sh
hmount YourMacDisk.dsk
hcopy -m build/ScimitarHarness.bin ":ScimitarHarness"
humount
```

### 4. Configure Inside Mac OS

1. Ensure the Mac's **TCP/IP** control panel is active (`Connect via: Ethernet`, DHCP or static IP). Under Open Transport (Mac OS 7.5.3–9.x), switch TCP/IP to **Advanced** user mode (`Edit → User Mode...`), click **Options...**, and uncheck **Load only when needed** so `.IPP` MacTCP compatibility is always ready without launching a browser first.
2. Launch **ScimitarHarness**.
3. Open **File → Settings...** (`⌘,`) and configure your LAN host IP (or relay IP), port, endpoint path, model name, optional API key / reasoning effort, max tokens (`0` omits `max_tokens` to use the server default, or `16–1,000,000`), context window (`256–2,000,000`), auto-compact % (`0` = off, `10–95`), system prompt, and harness prompt, then click **Save**.
4. Type a message in the bottom box and press **Return** to stream a response (or press `⌘M` / **File → Compact Context** to compact manually).

Preferences are stored in plain text at `System Folder:Preferences:ScimitarHarness Prefs`:

```ini
# ScimitarHarness Preferences
host=192.168.1.100
port=18006
path=/v1/chat/completions
model=local-model
api_key=
reasoning_effort=
max_tokens=512
context_window=32768
compact_pct=75
default_mode=coach
evidence_tags=1
system_prompt=You are a concise, thoughtful assistant in a classic Macintosh app (640x360 screen). Reply in plain English text with zero markdown (no **bold** or bullets), stay under 65 words by default, and favor real insight over filler.
harness_prompt=Session context: ScimitarHarness on a classic 68k Macintosh (640x360 screen). Default to high-signal brevity: answer directly in 2-3 short plain-text English sentences (under 65 words total, zero markdown -- no **bold**, *italics*, tables, or code fences -- and no preamble fluff, unrequested lists, or sign-off filler) unless asked for depth. Ask at most one short follow-up question when natural (without spoiling it in a hint), and make it count: spark a teaching moment, cause-and-effect insight, transfer prediction, or non-obvious connection across ideas -- never ask about personal preferences, favorites, opinions, topic menus, or rote recall. If the user doesn't know, bridge to the insight in 2-3 clear sentences without tacking on a new question. Track key facts across turns.
```

## Architecture & Compatibility Notes

- **Classic 68k MacTCP (`.IPP`)**: Uses `OpenDriver("\p.IPP")` and `PBControlAsync` with compile-time `_Static_assert` checks against Universal Interfaces `TCPiopb` offsets. Works under both native MacTCP and Open Transport's MacTCP compatibility layer.
- **NAT router pacing**: Embedded Basilisk II NAT routers (such as `M5Tab-Macintosh`'s `net_router.cpp`) send an optimistic `SYN+ACK` before non-blocking `connect()` completes and have small RX queues without TCP window flow control. ScimitarHarness waits ~250 ms after `TCPActiveOpen` and sends POST bodies in paced 480-byte chunks, while `scimitar_relay.py` gently paces SSE lines (`--pace-ms`, default 15 ms) and MacBinary downloads (1 KiB / 60 ms).
- **Offscreen Color QuickDraw (`src/chatview.c`)**: Renders chat bubbles and status animations into offscreen `GWorld`s allocated in Mac OS Temporary Memory (`useTempMem`, keeping the application heap free for Open Transport) and blits with `CopyBits` for smooth ~10 FPS animations without flicker on 68k hardware.
- **Single-stream MacTCP reuse (`src/mactcp.c`)**: Keeps one `TCPCreate` stream across turns and resets it with `TCPClose` + `TCPAbort` after each response so Open Transport's MacTCP compatibility layer never exhausts stream slots (`-23009`).

## Author

Built by [My Dog Hates Technology](https://mydoghatestechnology.com/) · [@taquitos on X](https://x.com/taquitos)

## License

[MIT](LICENSE) — Copyright (c) 2026 MyDogHatesTechnology LLC
