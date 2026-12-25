#!/usr/bin/env bash
# The relay against the real vimp-server: relay_integration.sh <relay-check> <helper> <vimp-server>
set -euo pipefail
[ "$#" -eq 3 ] || { echo "usage: $0 <relay-check> <helper> <vimp-server>" >&2; exit 2; }
check=$1; helper=$2; server_bin=$3
tmp=$(mktemp -d "${TMPDIR:-/tmp}/vimp-relay-test.XXXXXX")
port=$(python3 -c 'import socket;s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM);s.bind(("127.0.0.1",0));print(s.getsockname()[1])')
server_pid=
cleanup() {
  [ -n "${server_pid:-}" ] && kill "$server_pid" 2>/dev/null && wait "$server_pid" 2>/dev/null || true
  rm -rf "$tmp"
}
trap cleanup EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
(cd "$tmp" && exec "$server_bin" --bind "127.0.0.1:$port") >"$tmp/server.log" 2>&1 &
server_pid=$!
for _ in $(seq 1 100); do grep -q "VI:MP server" "$tmp/server.log" 2>/dev/null && break; sleep 0.05; done
grep -q "VI:MP server" "$tmp/server.log" || fail "server did not report startup"
out=$("$check" "$helper" "127.0.0.1:$port") || { echo "$out" >&2; cat "$tmp/server.log" >&2; fail "relay check"; }
echo "$out"
grep -q "relay check OK" <<<"$out" || fail "relay check did not finish OK"
sleep 0.3
grep -q "join: RelayCheck" "$tmp/server.log" || fail "server did not log the join"
grep -q "leave: RelayCheck" "$tmp/server.log" || fail "server did not log the leave"
echo "RELAY TEST PASSED"
