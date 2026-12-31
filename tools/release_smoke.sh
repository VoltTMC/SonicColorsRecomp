#!/bin/bash
# Release gate: runs a packaged build the way a new player gets it (no config.ini, no saves,
# default settings) and fails on what v0.5.8 shipped with. Run it on every package BEFORE
# publishing. About 120 s; opens three game windows.
#
#   tools/release_smoke.sh dist/SonicColorsRecomp-vX-linux-x86_64.AppImage
#   tools/release_smoke.sh dist/SonicColorsRecomp-vX-windows-x86_64.zip      (needs wine)
#
# Checks: 1. the opening movie decodes at full speed at the default FPS limit (the development
#            config is uncapped, which hid a starved decoder)
#         2. the HOME Menu opens in a stage without a crash (issue 29), its Reconnect button comes
#            back and the stage goes on after closing it; its Reset button restarts the game
#         3. the stage is reached, with no crash, hang or early exit
#         4. online play is in the package but stays off until the player turns it on
#         5. no local branch holds a commit missing from HEAD (backup/* is ignored; set
#            SCR_ALLOW_UNMERGED=1 after looking at the list)
# Needs a desktop session and the game's data (SCR_DATA, default game/SNCP8P).
# Not covered: a real Windows PC, other GPUs, sound, and anything only a person would notice.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
target=$(readlink -f "${1:?usage: release_smoke.sh <AppImage or Windows zip>}")
data=${SCR_DATA:-$root/game/SNCP8P}
[ -f "$target" ] || { echo "no such file: $target"; exit 2; }
[ -d "$data/files" ] || { echo "no game data at $data (set SCR_DATA)"; exit 2; }
work=$(mktemp -d "${TMPDIR:-/tmp}/scr-smoke.XXXXXX")
fail=0
ok()  { echo "PASS  $*"; }
bad() { echo "FAIL  $*"; fail=1; }

case $target in
    *.AppImage) windows=0; (cd "$work" && "$target" --appimage-extract >/dev/null) || exit 2
                main=$work/squashfs-root/usr/bin/SonicColorsRecomp ;;
    *.zip)      windows=1; command -v wine >/dev/null || { echo "wine is required"; exit 2; }
                for n in movie home reset; do mkdir "$work/$n"; python3 -m zipfile -e "$target" "$work/$n" || exit 2; done
                main=$(find "$work/movie" -name SonicColorsRecomp.exe | head -1) ;;
    *)          echo "expected an .AppImage or a .zip"; exit 2 ;;
esac
[ -f "$main" ] || { echo "no game program in the package"; exit 2; }

run() {   # run <name> <seconds> <input script>
    local dir=$work/$1 envs cmd
    mkdir -p "$dir/user"
    envs=(PATH="$PATH" LANG=C.UTF-8 SCR_CUTSCENE_DIAG=1)
    for v in XDG_RUNTIME_DIR DISPLAY WAYLAND_DISPLAY XAUTHORITY VK_ICD_FILENAMES SDL_VIDEODRIVER; do
        [ -n "${!v:-}" ] && envs+=("$v=${!v}")
    done
    if [ $windows = 1 ]; then
        envs+=(HOME="$dir/user" WINEPREFIX="$dir/pfx" WINEDEBUG=-all WINEDLLOVERRIDES="mscoree,mshtml=")
        env -i "${envs[@]}" wineboot -i >/dev/null 2>&1
        cmd=(wine "$(find "$dir" -name SonicColorsRecomp.exe | head -1)")
        cd "$(dirname "${cmd[1]}")" || return
    else
        envs+=(HOME="$dir/user" XDG_DATA_HOME="$dir/user/data")
        cmd=("$work/squashfs-root/AppRun")
    fi
    env -i "${envs[@]}" timeout "$2" "${cmd[@]}" --skip-launcher --no-vsync --nobox --data "$data" \
        --input-script "$3" >"$work/$1.log" 2>&1
    echo $? >"$work/$1.exit"
    if [ $windows = 1 ]; then
        # A restart on Windows is a new process, and the old one exits with 0: the new one must
        # still be running a while later. (On Linux the process replaces itself.)
        if [ "$1" = reset ] && [ "$(cat "$work/$1.exit")" = 0 ]; then
            sleep 15
            ps -eo args | grep -F "$(basename "$work")\\reset\\" | grep -qF 'SonicColorsRecomp.exe' && touch "$work/reset.again"
        fi
        env -i "${envs[@]}" wineserver -k 2>/dev/null
    fi
}

echo "0.5 0.1 NONE" >"$work/idle.txt"
# Title screen to Tropical Resort Act 1, then the HOME Menu at 62 s.
awk '/^#/ || NF == 0 || $1 < 60' "$root/tools/a5q_tr1_enter.txt" >"$work/home.txt"
echo '62.0 0.15 HOME' >>"$work/home.txt"
cp "$work/home.txt" "$work/reset.txt"
click() { printf '%s 0.7 PX=%s+PY=%s\n%s 0.15 A+PX=%s+PY=%s\n%s 0.9 PX=%s+PY=%s\n' "$1" "$4" "$5" "$2" "$4" "$5" "$3" "$4" "$5"; }
{ click 64.0 64.7 64.85 .5 .87      # Wii Remote Settings
  click 66.5 67.2 67.35 .615 .6     # Reconnect: the menu takes no input for up to 30 s
  printf '100.0 0.15 HOME\n104.0 0.15 HOME\n'; } >>"$work/home.txt"   # back, close
{ click 64.0 64.7 64.85 .74 .49     # Reset
  click 67.0 67.7 67.85 .354 .75; } >>"$work/reset.txt"               # Yes
(run movie 60 "$work/idle.txt") &
(run home 116 "$work/home.txt") &
(run reset 84 "$work/reset.txt") &
wait

starved=$(sed -n 's/.*READY thread starved \([0-9]*\) ms.*movie opening.*/\1/p' "$work/movie.log" |
          awk '{ s += $1; n++ } END { if (n >= 5) printf "%d", s / n }')
if [ -z "$starved" ]; then bad "movie: the opening movie was not seen"
elif [ "$starved" -gt 250 ]; then bad "movie: decoder blocked $starved ms of every second"
else ok "movie: decoder blocked only $starved ms of every second"; fi

for n in movie home reset; do
    code=$(cat "$work/$n.exit")
    [ $n = reset ] && [ -f "$work/reset.again" ] && code=124
    if [ "$code" != 124 ] || grep -qE 'host exception|FATAL|watchdog stall' "$work/$n.log"; then
        bad "$n run: crashed, hung or quit early (exit $code)"
        grep -m4 -E 'host exception|in guest function|FATAL|watchdog stall|^\[E\]' "$work/$n.log" | sed 's/^/        /'
    else ok "$n run: no crash, hang or early exit"; fi
done
# The HOME Menu asks for the controller's extension again only when it really opened.
if grep -q 'reporting Nunchuk on controller 0' "$work/home.log"; then ok "HOME Menu opened in the stage"
else bad "HOME Menu did not open"; fi
if grep -q 'reconnect finished' "$work/home.log"; then ok "HOME Menu: Reconnect finishes"
else bad "HOME Menu: Reconnect never finishes"; fi
last=$(sed -n 's/.*draws\/xfb \([0-9]*\).*/\1/p' "$work/home.log" | tail -1)
if [ "${last:-0}" -gt 1000 ]; then ok "back in the stage after the HOME Menu ($last draws in a frame)"
else bad "not back in the stage after the HOME Menu (${last:-0} draws in a frame)"; fi
draws=$(sed -n 's/.*draws\/xfb \([0-9]*\).*/\1/p' "$work/home.log" | sort -n | tail -1)
if [ "${draws:-0}" -gt 1500 ]; then ok "stage reached ($draws draws in a frame)"
else bad "stage not reached (at most ${draws:-0} draws in a frame)"; fi

if grep -q 'game requested reset: restarting' "$work/reset.log" &&
   { [ -f "$work/reset.again" ] || [ "$(grep -c 'WPAD: init' "$work/reset.log")" -ge 2 ]; }; then ok "HOME Menu: Reset restarts the game"
else bad "HOME Menu: Reset does not restart the game"; fi

if ! grep -aq SCR_NET_MODE "$main"; then bad "online play is missing from the package"
elif grep -q '\[NET\]' "$work"/{movie,home,reset}.log; then bad "online play started without being turned on"
else ok "online play is included and off by default"; fi

unmerged=""
while read -r b; do
    case $b in backup/*) continue ;; esac
    n=$(git -C "$root" cherry HEAD "$b" 2>/dev/null | grep -c '^+')
    [ "$n" -gt 0 ] && unmerged+=" $b($n)"
done < <(git -C "$root" for-each-ref --format='%(refname:short)' refs/heads)
if [ -z "$unmerged" ]; then ok "no unmerged branches"
elif [ "${SCR_ALLOW_UNMERGED:-0}" = 1 ]; then echo "NOTE  unmerged branches allowed:$unmerged"
else bad "commits not in this release:$unmerged"; fi

rm -rf "$work"/{squashfs-root,movie,home,reset}   # unpacked copies only; the logs stay on a failure
if [ $fail = 0 ]; then echo "release smoke: OK"; rm -rf "$work"
else echo "release smoke: FAILED, do not publish (logs in $work)"; fi
exit $fail
