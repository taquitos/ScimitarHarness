#!/usr/bin/env bash
# Deploy scimitar_relay.py (and optional ScimitarHarness.bin OTA payload) to a
# remote Linux (systemd --user) or macOS (launchd) LAN host over SSH.
#
# Keeps all hostnames, LAN IPs, model names, and key-file paths out of git:
# pass them via CLI flags or SCIMITAR_DEPLOY_* environment variables.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

TARGET="${SCIMITAR_DEPLOY_HOST:-}"
REMOTE_DIR="${SCIMITAR_DEPLOY_DIR:-~/.local/share/scimitar-relay}"
PORT="${SCIMITAR_PORT:-18006}"
UPSTREAM="${SCIMITAR_UPSTREAM_URL:-http://127.0.0.1:11434}"
API_KEY_FILE="${SCIMITAR_API_KEY_FILE:-}"
COPY_KEY_FILE=""
DEFAULT_MODEL="${SCIMITAR_DEFAULT_MODEL:-}"
COACH_POLICY="${SCIMITAR_COACH_POLICY:-coach}"
COACH_LOCK="${SCIMITAR_COACH_POLICY_LOCK:-1}"
WITH_BIN=1

usage() {
  cat <<'EOF'
Usage: ./scripts/deploy_relay.sh --host <[user@]host> [options]

Options:
  --host <[user@]host>       Target SSH host (required)
  --remote-dir <path>        Remote install dir (default: ~/.local/share/scimitar-relay)
  --port <port>              Relay listen port (default: 18006)
  --upstream <url>           Upstream OpenAI-compatible URL on target host
  --api-key-file <path>      Path to API key file ON the remote host
  --copy-key-file <path>     Optional local API key file to copy (0600) to remote dir
  --default-model <model>    Default upstream model override
  --coach-policy <preset>    off|coach|socratic|sparring|reference (default: coach)
  --no-lock                  Disable --coach-policy-lock (enabled by default)
  --no-bin                   Do not upload build/ScimitarHarness.bin for OTA
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --host)           TARGET="$2"; shift 2 ;;
    --remote-dir)     REMOTE_DIR="$2"; shift 2 ;;
    --port)           PORT="$2"; shift 2 ;;
    --upstream)       UPSTREAM="$2"; shift 2 ;;
    --api-key-file)   API_KEY_FILE="$2"; shift 2 ;;
    --copy-key-file)  COPY_KEY_FILE="$2"; shift 2 ;;
    --default-model)  DEFAULT_MODEL="$2"; shift 2 ;;
    --coach-policy)   COACH_POLICY="$2"; shift 2 ;;
    --no-lock)        COACH_LOCK="0"; shift ;;
    --no-bin)         WITH_BIN=0; shift ;;
    -h|--help)        usage; exit 0 ;;
    *) echo "Unknown argument: $1" >&2; usage >&2; exit 2 ;;
  esac
done

if [[ -z "$TARGET" ]]; then
  echo "Error: --host <[user@]host> is required." >&2
  usage >&2
  exit 2
fi

ssh "$TARGET" "mkdir -p $REMOTE_DIR && chmod 700 $REMOTE_DIR"
scp -q "$ROOT_DIR/relay/scimitar_relay.py" "$ROOT_DIR/relay/test_scimitar_relay.py" "$TARGET:$REMOTE_DIR/"

SERVE_BIN_REMOTE=""
if [[ "$WITH_BIN" -eq 1 && -f "$ROOT_DIR/build/ScimitarHarness.bin" ]]; then
  scp -q "$ROOT_DIR/build/ScimitarHarness.bin" "$TARGET:$REMOTE_DIR/ScimitarHarness.bin"
  SERVE_BIN_REMOTE="ScimitarHarness.bin"
fi

if [[ -n "$COPY_KEY_FILE" ]]; then
  if [[ ! -f "$COPY_KEY_FILE" ]]; then
    echo "Error: local --copy-key-file not found: $COPY_KEY_FILE" >&2
    exit 2
  fi
  scp -q "$COPY_KEY_FILE" "$TARGET:$REMOTE_DIR/.api-key"
  ssh "$TARGET" "chmod 600 $REMOTE_DIR/.api-key"
  API_KEY_FILE=".api-key"
fi

ssh "$TARGET" bash -s -- \
  "$REMOTE_DIR" "$PORT" "$UPSTREAM" "$API_KEY_FILE" "$DEFAULT_MODEL" "$COACH_POLICY" "$COACH_LOCK" "$SERVE_BIN_REMOTE" <<'REMOTE_EOF'
set -euo pipefail
RDIR_RAW="$1"
PORT="$2"
UPSTREAM="$3"
API_KEY_FILE="$4"
DEFAULT_MODEL="$5"
COACH_POLICY="$6"
COACH_LOCK="$7"
SERVE_BIN_REL="$8"

RDIR="$(eval echo "$RDIR_RAW")"
chmod 755 "$RDIR/scimitar_relay.py"

if [[ -n "$API_KEY_FILE" && "$API_KEY_FILE" != /* && "$API_KEY_FILE" != ~* ]]; then
  API_KEY_FILE="$RDIR/$API_KEY_FILE"
elif [[ "$API_KEY_FILE" == ~* ]]; then
  API_KEY_FILE="$(eval echo "$API_KEY_FILE")"
fi

SERVE_BIN=""
if [[ -n "$SERVE_BIN_REL" ]]; then
  SERVE_BIN="$RDIR/$SERVE_BIN_REL"
fi

if [[ -x "/opt/homebrew/bin/python3" ]]; then
  PY_BIN="/opt/homebrew/bin/python3"
elif [[ -x "/usr/local/bin/python3" ]]; then
  PY_BIN="/usr/local/bin/python3"
else
  PY_BIN="$(command -v python3)"
fi
"$PY_BIN" -m unittest discover -s "$RDIR" -p "test_*.py" >/dev/null

UNAME_S="$(uname -s)"
if [[ "$UNAME_S" == "Linux" ]] && command -v systemctl >/dev/null 2>&1; then
  mkdir -p "$HOME/.config/systemd/user"
  UNIT="$HOME/.config/systemd/user/scimitar-relay.service"
  {
    echo "[Unit]"
    echo "Description=ScimitarHarness LAN Relay"
    echo "After=network-online.target"
    echo ""
    echo "[Service]"
    echo "Type=simple"
    echo "WorkingDirectory=$RDIR"
    echo "Environment=SCIMITAR_BIND=0.0.0.0"
    echo "Environment=SCIMITAR_PORT=$PORT"
    echo "Environment=SCIMITAR_UPSTREAM_URL=$UPSTREAM"
    [[ -n "$API_KEY_FILE" ]]  && echo "Environment=SCIMITAR_API_KEY_FILE=$API_KEY_FILE"
    [[ -n "$DEFAULT_MODEL" ]] && echo "Environment=SCIMITAR_DEFAULT_MODEL=$DEFAULT_MODEL"
    echo "Environment=SCIMITAR_COACH_POLICY=$COACH_POLICY"
    echo "Environment=SCIMITAR_COACH_POLICY_LOCK=$COACH_LOCK"
    [[ -n "$SERVE_BIN" ]]     && echo "Environment=SCIMITAR_SERVE_BIN=$SERVE_BIN"
    echo "ExecStart=$PY_BIN $RDIR/scimitar_relay.py"
    echo "Restart=always"
    echo "RestartSec=2"
    echo ""
    echo "[Install]"
    echo "WantedBy=default.target"
  } > "$UNIT"
  chmod 600 "$UNIT"
  systemctl --user daemon-reload
  systemctl --user enable --now scimitar-relay.service
  systemctl --user restart scimitar-relay.service
  loginctl enable-linger "$USER" >/dev/null 2>&1 || true
  sleep 1
  systemctl --user --no-pager --full status scimitar-relay.service | head -n 18
elif [[ "$UNAME_S" == "Darwin" ]]; then
  mkdir -p "$HOME/Library/LaunchAgents"
  PLIST="$HOME/Library/LaunchAgents/com.scimitarharness.relay.plist"
  LOCK_ARG=""
  [[ "$COACH_LOCK" == "1" || "$COACH_LOCK" == "true" ]] && LOCK_ARG="<string>--coach-policy-lock</string>"
  KEY_ARGS=""
  [[ -n "$API_KEY_FILE" ]] && KEY_ARGS="<string>--api-key-file</string><string>$API_KEY_FILE</string>"
  MODEL_ARGS=""
  [[ -n "$DEFAULT_MODEL" ]] && MODEL_ARGS="<string>--default-model</string><string>$DEFAULT_MODEL</string>"
  BIN_ARGS=""
  [[ -n "$SERVE_BIN" ]] && BIN_ARGS="<string>--serve-bin</string><string>$SERVE_BIN</string>"
  cat > "$PLIST" <<PLIST_EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Label</key><string>com.scimitarharness.relay</string>
  <key>ProgramArguments</key>
  <array>
    <string>$PY_BIN</string>
    <string>$RDIR/scimitar_relay.py</string>
    <string>--port</string><string>$PORT</string>
    <string>--upstream</string><string>$UPSTREAM</string>
    <string>--coach-policy</string><string>$COACH_POLICY</string>
    $LOCK_ARG
    $KEY_ARGS
    $MODEL_ARGS
    $BIN_ARGS
  </array>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><true/>
  <key>ThrottleInterval</key><integer>5</integer>
  <key>ProcessType</key><string>Background</string>
  <key>StandardOutPath</key><string>$RDIR/relay.log</string>
  <key>StandardErrorPath</key><string>$RDIR/relay.log</string>
</dict>
</plist>
PLIST_EOF
  launchctl unload "$PLIST" >/dev/null 2>&1 || true
  launchctl load -w "$PLIST"
  sleep 1
  tail -n 10 "$RDIR/relay.log" || true
else
  echo "Unsupported remote OS for service manager: $UNAME_S" >&2
  exit 1
fi
REMOTE_EOF
