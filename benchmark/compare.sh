#!/bin/bash
# Checks that two builds of 3D-ICE-Emulator write the same results.
#
#   ./compare.sh reference_emulator [new_emulator [case ...]]
#
# Every number of every output file is compared. Files are "identical" if equal
# byte by byte; otherwise the largest difference is shown, and the check fails
# if it exceeds TOL (default 1e-9 K). Set TOL=0 to require identical files.
here=$(cd "$(dirname "$0")" && pwd)
[ $# -ge 1 ] || { sed -n '2,8p' "$0"; exit 2; }
ref=$(realpath "$1"); new=$(realpath "${2:-$here/../bin/3D-ICE-Emulator}"); shift; shift
work=$(mktemp -d) ; trap 'rm -rf "$work"' EXIT
cpus=$(nproc)
export OMP_NUM_THREADS=1 OPENBLAS_NUM_THREADS=1 TOL=${TOL:-1e-9} ref new here work
cases=("$@") ; [ $# -eq 0 ] && cases=($(cd "$here/cases"; ls *.stk | sed 's/\.stk$//'))
check() {
  c=$1
  for k in ref new; do
    mkdir -p "$work/$c/$k"; cp "$here"/cases/* "$work/$c/$k"; cd "$work/$c/$k" || exit 1
    "${!k}" "$c.stk" > log 2>&1 || { echo "FAILED TO RUN $c ($k)"; exit 1; }
    rm -- log *.stk *.flp
  done
  [ "$(ls ../ref)" = "$(ls ../new)" ] && [ -n "$(ls)" ] || { echo "FAILED $c: different files"; exit 1; }
  status=0
  for f in *; do
    if cmp -s "../ref/$f" "$f"; then printf 'identical            %s\n' "$f"; continue; fi
    paste -d '\n' "../ref/$f" "$f" | awk -v tol="$TOL" -v f="$f" '
      NR % 2 { n = split($0, a); next }
      { if (NF != n) bad = 1
        for (i = 1; i <= NF; i++) if ($i != a[i]) {
          if ($i !~ /^[-+0-9.eE]+$/) bad = 1
          d = $i - a[i]; if (d < 0) d = -d; if (d > max) max = d } }
      END { ok = !bad && max <= tol
            printf "%s max diff %.1e K  %s\n", ok ? "ok       " : "DIFFERENT", max, f; exit !ok }' || status=1
  done
  exit $status
}
export -f check
printf '%s\n' "${cases[@]}" | xargs -P "$cpus" -I{} bash -c 'check {}'
