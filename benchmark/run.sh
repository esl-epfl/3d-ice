#!/bin/bash
# Single-threaded end-to-end benchmark of 3D-ICE-Emulator.
#
#   ./run.sh [-n repeats] [-e emulator] [-o results.csv] [case ...]
#
# Cases run one at a time, pinned to one CPU. The reported time is the
# minimum wall-clock time (parse + assembly + factorization + solve + output).
here=$(cd "$(dirname "$0")" && pwd)
emu=$here/../bin/3D-ICE-Emulator ; reps=3 ; out=
while getopts n:e:o: f; do case $f in
  n) reps=$OPTARG;; e) emu=$(realpath "$OPTARG");; o) out=$(realpath -m "$OPTARG");; *) exit 2;; esac; done
shift $((OPTIND-1))
export OMP_NUM_THREADS=1 OPENBLAS_NUM_THREADS=1
cpu=${BENCH_CPU:-0}
work=$(mktemp -d) ; trap 'rm -rf "$work"' EXIT
cp "$here"/cases/* "$work" ; cd "$work" || exit 1
cases=("$@") ; [ $# -eq 0 ] && cases=($(ls ./*.stk | xargs -n1 basename -s .stk))
[ -n "$out" ] && echo "case,seconds" > "$out"
total=0
for c in "${cases[@]}"; do
  best=
  for ((i=0; i<reps; i++)); do
    s=$(date +%s.%N)
    taskset -c "$cpu" "$emu" "$c.stk" > log.txt 2>&1 || { echo "FAILED: $c"; tail -5 log.txt; exit 1; }
    e=$(date +%s.%N)
    best=$(awk -v s="$s" -v e="$e" -v b="$best" 'BEGIN{t=e-s; print (b==""||t<b)?t:b}')
  done
  printf '%-18s %8.3f s\n' "$c" "$best"
  [ -n "$out" ] && printf '%s,%.4f\n' "$c" "$best" >> "$out"
  total=$(awk -v a="$total" -v b="$best" 'BEGIN{print a+b}')
done
printf '%-18s %8.3f s\n' TOTAL "$total"
