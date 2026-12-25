#!/usr/bin/env bash
# Stage 3 step 3 proof: the SpikeClient frame loop against the real Rust vimp-server.
#   spike_client_integration.sh <vimp-linux-client> <vimp-server>
set -euo pipefail
[ "$#" -ge 2 ] || { echo "usage: $0 <vimp-linux-client> <vimp-server> [<vimp-linux-pose-check> [<vimp-linux-helper-check> <vimp-linux-helper>]]" >&2; exit 2; }
client=$1
server_bin=$2
pose_check=${3:-}
helper_check=${4:-}
helper_bin=${5:-}
tmp=$(mktemp -d "${TMPDIR:-/tmp}/vimp-spike-test.XXXXXX")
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
fail() { echo "FAIL: $*" >&2; exit 1; }

(cd "$tmp" && exec "$server_bin" --bind "127.0.0.1:$port") >"$tmp/server.log" 2>&1 &
server_pid=$!
for _ in $(seq 1 100); do
  grep -q "VI:MP server" "$tmp/server.log" 2>/dev/null && break
  kill -0 "$server_pid" 2>/dev/null || { cat "$tmp/server.log" >&2; fail "server exited during startup"; }
  sleep 0.05
done
grep -q "VI:MP server" "$tmp/server.log" || fail "server did not report startup"

printf '# spike settings\nserver = 127.0.0.1:%s\nname = SpikeFrame\n' "$port" >"$tmp/ok.ini"
out=$("$client" "$tmp/ok.ini" 8) || { echo "$out" >&2; cat "$tmp/server.log" >&2; fail "client did not reach welcome and clock sync"; }
echo "$out"
grep -q "welcomed: id" <<<"$out" || fail "no welcome line"
grep -q "clock synced" <<<"$out" || fail "no clock line"
grep -q "join: SpikeFrame" "$tmp/server.log" || { cat "$tmp/server.log" >&2; fail "server did not log the join"; }
sleep 0.3
grep -q "leave: SpikeFrame" "$tmp/server.log" || { cat "$tmp/server.log" >&2; fail "server did not log the leave"; }

printf 'server = 127.0.0.1:notaport\n' >"$tmp/bad.ini"
if "$client" "$tmp/bad.ini" 1 >/dev/null 2>"$tmp/bad.err"; then fail "a bad port was accepted"; fi
grep -q "bad port" "$tmp/bad.err" || fail "bad port not reported"
if [ -n "$pose_check" ]; then
  pose_out=$("$pose_check" "127.0.0.1:$port") || { echo "$pose_out" >&2; cat "$tmp/server.log" >&2; fail "local pose check"; }
  echo "$pose_out"
  grep -q "pose check OK" <<<"$pose_out" || fail "pose check did not finish OK"
fi
if [ -n "$helper_check" ]; then
  helper_out=$("$helper_check" "$helper_bin" "127.0.0.1:$port") || { echo "$helper_out" >&2; cat "$tmp/server.log" >&2; fail "helper check"; }
  echo "$helper_out"
  grep -q "helper check OK" <<<"$helper_out" || fail "helper check did not finish OK"
  sleep 0.3
  grep -q "join: HelperA" "$tmp/server.log" || fail "server did not log the helper's join"
  grep -q "leave: HelperA" "$tmp/server.log" || fail "server did not log the helper's leave"
fi
echo "ALL SPIKE CLIENT TESTS PASSED"
