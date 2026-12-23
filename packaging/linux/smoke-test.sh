#!/bin/bash
# Quick check of a finished build without a screen or a graphics card: starts it under Xvfb and talks to it on 127.0.0.1.
#   packaging/linux/smoke-test.sh [folder with bin/playnowhost]
set -euo pipefail
cd "$(dirname "$0")/../.."
here=${1:-$PWD/build-linux/stage}
bin=$here/bin/playnowhost
tmp=$(mktemp -d)
export HOME=$tmp XDG_CONFIG_HOME=$tmp/config XDG_RUNTIME_DIR=$tmp/run
unset WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS
mkdir -m700 "$XDG_RUNTIME_DIR"
pid='' xpid=''
finish() {
  [ -n "$pid" ] && kill "$pid" 2>/dev/null && wait "$pid" 2>/dev/null
  [ -n "$xpid" ] && kill "$xpid" 2>/dev/null
  rm -rf "$tmp"
}
trap finish EXIT
fail() { echo "FAILED: $1"; tail -40 "$XDG_CONFIG_HOME/playnowhost/sunshine.log" 2>/dev/null; exit 1; }

"$bin" version
"$bin" selftest || fail selftest
LANG=ko_KR.UTF-8 "$bin" help | grep -q '처음 설정' || fail 'Korean help'
"$bin" p2p on --json | grep -q '"on": true' || fail 'p2p on'
"$bin" p2p code | grep -Eq '^([A-Z2-7]{4}-){5}[A-Z2-7]{4}$' || fail 'p2p code'
"$bin" p2p off --json | grep -q '"on": false' || fail 'p2p off'
echo 'pass-1234' | "$bin" login tester >/dev/null || fail login
desktop-file-validate "$here/share/applications/com.namulabs.PlayNowHost.desktop" || fail desktop
! command -v systemd-analyze >/dev/null || sed 's#/usr/bin/playnowhost#/bin/true#' "$here/share/playnowhost/linux/playnowhost.service" > "$tmp/playnowhost.service"
! command -v systemd-analyze >/dev/null || systemd-analyze verify --user --man=no "$tmp/playnowhost.service" || fail unit

Xvfb :87 -screen 0 1280x720x24 -nolisten tcp >/dev/null 2>&1 & xpid=$!
export DISPLAY=:87
sleep 2
cd /
"$bin" encoder=software port=48989 >"$tmp/out.log" 2>&1 & pid=$!
for i in $(seq 60); do
  kill -0 "$pid" 2>/dev/null || { cat "$tmp/out.log"; fail 'the host ended'; }
  curl -fsk -o /dev/null https://127.0.0.1:48990/login && break
  sleep 0.5
done
curl -fsk https://127.0.0.1:48990/login | grep -q 'PlayNow Host' || fail 'settings page'
info=$(curl -fs http://127.0.0.1:48989/serverinfo) || fail serverinfo
echo "$info" | grep -q '<PlayNowHost>1</PlayNowHost>' || fail 'serverinfo: PlayNowHost'
code=$(curl -sk -o /dev/null -w '%{http_code}' https://127.0.0.1:48990/api/config)
[ "$code" = 401 ] || [ "$code" = 307 ] || fail "settings without sign-in: $code"
status=$XDG_CONFIG_HOME/playnowhost/playnow-status.json
for i in $(seq 40); do grep -q '"capture": "x11"' "$status" && break; sleep 0.5; done
grep -E '"(state|capture|encoder)"' "$status"
grep -q '"capture": "x11"' "$status" || fail capture
grep -q '"encoder": "software"' "$status" || fail encoder
kill "$pid"; wait "$pid" && code=0 || code=$?; pid=''
[ "$code" = 0 ] || fail "exit code $code"
grep -q '"state": "stopped"' "$status" || fail 'state after stopping'
echo "smoke test: ok"
