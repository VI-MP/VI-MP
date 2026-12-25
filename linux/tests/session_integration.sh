#!/usr/bin/env bash
# Stage 2 integration proof: two Linux protocol clients against the real Rust vimp-server.
#   session_integration.sh <vimp-linux-probe> <vimp-server>
set -euo pipefail

if [ "$#" -ne 2 ]; then
  echo "usage: $0 <vimp-linux-probe> <vimp-server>" >&2
  exit 2
fi

probe=$1
server_bin=$2
tmp=$(mktemp -d "${TMPDIR:-/tmp}/vimp-session-test.XXXXXX")
port=$(python3 - <<'PY'
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(("127.0.0.1", 0))
print(s.getsockname()[1])
s.close()
PY
)
server_pid=
cleanup() {
  if [ -n "${server_pid:-}" ] && kill -0 "$server_pid" 2>/dev/null; then
    kill "$server_pid" 2>/dev/null || true
    wait "$server_pid" 2>/dev/null || true
  fi
  rm -rf "$tmp"
}
trap cleanup EXIT

fail() {
  echo "FAIL: $*" >&2
  exit 1
}

start_server() {
  local log=$1
  shift
  (cd "$tmp" && exec "$server_bin" --bind "127.0.0.1:$port" "$@") >"$log" 2>&1 &
  server_pid=$!
  for _ in $(seq 1 100); do
    if grep -q "VI:MP server" "$log" 2>/dev/null; then
      return 0
    fi
    if ! kill -0 "$server_pid" 2>/dev/null; then
      cat "$log" >&2
      fail "server exited during startup"
    fi
    sleep 0.05
  done
  cat "$log" >&2
  fail "server did not report startup"
}

stop_server() {
  if [ -n "${server_pid:-}" ] && kill -0 "$server_pid" 2>/dev/null; then
    kill "$server_pid" 2>/dev/null || true
    wait "$server_pid" 2>/dev/null || true
  fi
  server_pid=
}

check_server_log() {
  local label=$1 log=$2 who
  for who in LinuxProbeA LinuxProbeB; do
    grep -q "join: $who" "$log" || {
      cat "$log" >&2
      fail "$label: server did not log joined $who"
    }
    grep -q "leave: $who" "$log" || {
      cat "$log" >&2
      fail "$label: server did not log $who leaving"
    }
  done
}

run_probe() {
  local label=$1 expected_mode=$2
  shift 2
  local out rc
  set +e
  out=$("$probe" "127.0.0.1:$port" --timeout-ms 8000 "$@" 2>&1)
  rc=$?
  set -e
  if [ "$rc" -ne 0 ]; then
    printf '%s\n' "$out" >&2
    fail "$label: exit $rc, expected 0"
  fi
  case "$out" in
    *"probe OK: mode=$expected_mode"*"gone=1"*) ;;
    *)
      printf '%s\n' "$out" >&2
      fail "$label: missing probe OK / gone evidence"
      ;;
  esac
  printf 'ok: %s:\n%s\n' "$label" "$out"
}

# 1. Plain protocol: SNAPSHOT (unquantized), REL/ACK, entity/node/event and GONE.
start_server "$tmp/server-plain.log"
run_probe "plain protocol" plain
stop_server
check_server_log "plain protocol" "$tmp/server-plain.log"

# 2. Negotiated mode: NET_BATCH + NET_QUANT + NET_TOKEN, so REL_BATCH/ACK piggyback,
#    SNAPSHOT_QUANT and TOKEN_WRAP datagrams are exercised too.
start_server "$tmp/server-net.log"
run_probe "negotiated net protocol" net --net
stop_server
check_server_log "negotiated net protocol" "$tmp/server-net.log"

echo "ALL SESSION TESTS PASSED"
