#!/usr/bin/env bash
# Stage 1 integration proof: Linux handshake client against the real Rust vimp-server.
#   handshake_integration.sh <vimp-linux-handshake> <vimp-server>
set -euo pipefail

if [ "$#" -ne 2 ]; then
  echo "usage: $0 <vimp-linux-handshake> <vimp-server>" >&2
  exit 2
fi

client=$1
server_bin=$2
tmp=$(mktemp -d "${TMPDIR:-/tmp}/vimp-handshake-test.XXXXXX")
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

expect_success() {
  local label=$1
  shift
  local out rc
  set +e
  out=$("$@" 2>&1)
  rc=$?
  set -e
  if [ "$rc" -ne 0 ]; then
    printf '%s\n' "$out" >&2
    fail "$label: exit $rc, expected 0"
  fi
  case "$out" in
    *"handshake OK:"*"session_echo=1"*) ;;
    *)
      printf '%s\n' "$out" >&2
      fail "$label: missing handshake OK / session_echo=1"
      ;;
  esac
  printf 'ok: %s: %s\n' "$label" "$out"
}

expect_refused() {
  local label=$1 expected=$2
  shift 2
  local out rc
  set +e
  out=$("$@" 2>&1)
  rc=$?
  set -e
  if [ "$rc" -ne 2 ]; then
    printf '%s\n' "$out" >&2
    fail "$label: exit $rc, expected 2 (REFUSE)"
  fi
  case "$out" in
    *"refused:"*"$expected"*) ;;
    *)
      printf '%s\n' "$out" >&2
      fail "$label: missing refused reason/detail '$expected'"
      ;;
  esac
  printf 'ok: %s: %s\n' "$label" "$out"
}

# 1. Clean server: WELCOME + session echo + PING/PONG; an older client version is refused.
start_server "$tmp/server-basic.log"
expect_success "normal handshake" \
  "$client" "127.0.0.1:$port" --name LinuxProbe --session 0x123456789 --timeout-ms 2000
expect_refused "old client version" "Update VI:MP to" \
  "$client" "127.0.0.1:$port" --name OldProbe --client-version 0.3.3 --timeout-ms 2000
stop_server
grep -q "join: LinuxProbe" "$tmp/server-basic.log" || {
  cat "$tmp/server-basic.log" >&2
  fail "server did not log the joined LinuxProbe"
}

# 2. Password server: correct password joins, wrong password is refused.
start_server "$tmp/server-pw.log" --password hunter2
expect_success "password handshake" \
  "$client" "127.0.0.1:$port" --name PwProbe --password hunter2 --timeout-ms 2000
expect_refused "wrong password" "wrong password" \
  "$client" "127.0.0.1:$port" --name PwProbe --password nope --timeout-ms 2000
stop_server
grep -q "join: PwProbe" "$tmp/server-pw.log" || {
  cat "$tmp/server-pw.log" >&2
  fail "server did not log the joined PwProbe"
}

echo "ALL HANDSHAKE TESTS PASSED"
