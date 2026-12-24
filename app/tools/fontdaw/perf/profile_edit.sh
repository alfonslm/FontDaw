#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# FontDaw - Copyright (C) 2026 FontDaw contributors
#
# Profiles one benchmark action in line view with perf and prints where the time of an edit and
# of the repaint goes (the table of TR-005). Every sub-step of the update window reports this
# table before and after (docs/fontdaw/design/fsharp-rewrite/11-update-window.md).
#
# usage: profile_edit.sh <release fontdaw> <score.mscz> <A2|A3|A4|...> <open|closed> [out dir]
#   <score.mscz>: from gen_benchmark_score.py; "closed" needs a file made with
#                 --part-tabs production-but-full, "open" one made with --part-tabs production.
# Needs: a release build with -fno-omit-frame-pointer (frame pointers are not required with
# --call-graph dwarf, but keep the stacks short), perf (linux-tools), Xvfb, PulseAudio.
set -euo pipefail

APP=$(readlink -f "$1"); SCORE=$(readlink -f "$2"); ACTION=$3; PART=$4; OUT=${5:-$(mktemp -d)}
HERE=$(cd "$(dirname "$0")" && pwd)
PERF=${PERF:-$(command -v perf || ls /usr/lib/linux-tools*/*/perf 2>/dev/null | head -1)}
[ -x "$PERF" ] || { echo "perf not found (apt-get install linux-tools-generic)" >&2; exit 2; }
mkdir -p "$OUT"

# perf_bench.py starts "the app"; give it a wrapper that starts the real app under perf
WRAP="$OUT/perfwrap.sh"
cat > "$WRAP" <<WRAPPER
#!/usr/bin/env bash
exec "$PERF" record -e cpu-clock -F 499 --call-graph dwarf,16384 -o "$OUT/perf.data" -- "$APP" "\$@"
WRAPPER
chmod +x "$WRAP"

if [ "$PART" = closed ]; then SCORE_ARGS=(--score "$SCORE" --score-closed "$SCORE"); else SCORE_ARGS=(--score "$SCORE"); fi
python3 "$HERE/../perf_bench.py" --app "$WRAP" "${SCORE_ARGS[@]}" --actions "$ACTION" --view line \
    --fullscore-part "$PART" --keep-logs "$OUT/logs" --out-md "$OUT/bench.md" | grep "^| A" || true

# DEBUGINFOD_URLS unset and --no-inline: otherwise perf script waits on symbol servers and inline lookups
env -u DEBUGINFOD_URLS "$PERF" script --no-inline -i "$OUT/perf.data" 2>/dev/null | python3 "$HERE/profile_classify.py"
echo "data and logs: $OUT"
