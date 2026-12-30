#!/bin/bash
# Release gate: runs a packaged build the way a new player gets it (no config.ini, no saves,
# default settings) and fails on what v0.5.8 shipped with. Run it on every package BEFORE
# publishing. About 95 s; opens two game windows.
#
#   tools/release_smoke.sh dist/SonicColorsRecomp-vX-linux-x86_64.AppImage
#   tools/release_smoke.sh dist/SonicColorsRecomp-vX-windows-x86_64.zip      (needs wine)
#
# Checks: 1. the opening movie decodes at full speed at the default FPS limit (the development
#            config is uncapped, which hid a starved decoder)
#         2. the HOME Menu opens and closes in a stage without a crash (issue 29)
#         3. the stage is reached, with no crash, hang or early exit
#         4. online multiplayer is not in the package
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
                for n in movie home; do mkdir "$work/$n"; python3 -m zipfile -e "$target" "$work/$n" || exit 2; done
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
    [ $windows = 0 ] || env -i "${envs[@]}" wineserver -k 2>/dev/null
}

echo "0.5 0.1 NONE" >"$work/idle.txt"
# Title screen to Tropical Resort Act 1, then HOME at 62 s (open) and 72 s (close).
awk '/^#/ || NF == 0 || $1 < 60' "$root/tools/a5q_tr1_enter.txt" >"$work/home.txt"
printf '62.0 0.15 HOME\n72.0 0.15 HOME\n' >>"$work/home.txt"
(run movie 60 "$work/idle.txt") &
(run home 92 "$work/home.txt") &
wait

starved=$(sed -n 's/.*READY thread starved \([0-9]*\) ms.*movie opening.*/\1/p' "$work/movie.log" |
          awk '{ s += $1; n++ } END { if (n >= 5) printf "%d", s / n }')
if [ -z "$starved" ]; then bad "movie: the opening movie was not seen"
elif [ "$starved" -gt 250 ]; then bad "movie: decoder blocked $starved ms of every second"
else ok "movie: decoder blocked only $starved ms of every second"; fi

for n in movie home; do
    code=$(cat "$work/$n.exit")
    if [ "$code" != 124 ] || grep -qE 'host exception|FATAL|watchdog stall' "$work/$n.log"; then
        bad "$n run: crashed, hung or quit early (exit $code)"
        grep -m4 -E 'host exception|in guest function|FATAL|watchdog stall|^\[E\]' "$work/$n.log" | sed 's/^/        /'
    else ok "$n run: no crash, hang or early exit"; fi
done
# The HOME Menu asks for the controller's extension again only when it really opened.
if grep -q 'reporting Nunchuk on controller 0' "$work/home.log"; then ok "HOME Menu opened in the stage"
else bad "HOME Menu did not open"; fi
draws=$(sed -n 's/.*draws\/xfb \([0-9]*\).*/\1/p' "$work/home.log" | sort -n | tail -1)
if [ "${draws:-0}" -gt 1500 ]; then ok "stage reached ($draws draws in a frame)"
else bad "stage not reached (at most ${draws:-0} draws in a frame)"; fi

if grep -aq SCR_NET_MODE "$main"; then bad "online multiplayer is in the package"
else ok "no online multiplayer"; fi

unmerged=""
while read -r b; do
    case $b in backup/*) continue ;; esac
    n=$(git -C "$root" cherry HEAD "$b" 2>/dev/null | grep -c '^+')
    [ "$n" -gt 0 ] && unmerged+=" $b($n)"
done < <(git -C "$root" for-each-ref --format='%(refname:short)' refs/heads)
if [ -z "$unmerged" ]; then ok "no unmerged branches"
elif [ "${SCR_ALLOW_UNMERGED:-0}" = 1 ]; then echo "NOTE  unmerged branches allowed:$unmerged"
else bad "commits not in this release:$unmerged"; fi

rm -rf "$work"/{squashfs-root,movie,home}   # unpacked copies only; the logs stay on a failure
if [ $fail = 0 ]; then echo "release smoke: OK"; rm -rf "$work"
else echo "release smoke: FAILED, do not publish (logs in $work)"; fi
exit $fail
