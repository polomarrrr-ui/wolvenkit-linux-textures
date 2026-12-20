#!/usr/bin/env bash
# Runs the same texture import/export cases with a given WolvenKit CLI (Linux or Windows/Git Bash).
# Usage: run_cases.sh <WolvenKit CLI executable> <synthetic input dir> <results dir>
# Writes <results>/results.tsv (case, step, exit code, seconds) and every output file under <results>/.
set -u
CLI=$1; IN=$2; RES=$3
abs() { if command -v cygpath >/dev/null 2>&1; then cygpath -m "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; else realpath -m "$1"; fi; }
mkdir -p "$RES"; TSV="$RES/results.tsv"; printf 'case\tstep\texit\tseconds\n' > "$TSV"
run() { # case step cmd...
  local c=$1 s=$2; shift 2
  local t0=$(date +%s.%N)
  "$@" > "$RES/logs/${c}_${s}.log" 2>&1; local rc=$?
  local t1=$(date +%s.%N)
  awk -v c="$c" -v s="$s" -v r="$rc" -v a="$t0" -v b="$t1" 'BEGIN{printf "%s\t%s\t%s\t%.2f\n", c, s, r, b-a}' >> "$TSV"
}
mkdir -p "$RES/logs"
# case | input file | Compression | RawFormat | IsGamma
CASES="
none|grad.png|TCM_None|TRF_TrueColor|false
bc1|grad.png|TCM_DXTNoAlpha|TRF_TrueColor|false
bc3|grad.png|TCM_DXTAlpha|TRF_TrueColor|false
bc4|grad.png|TCM_QualityR|TRF_Grayscale|false
bc5|gradnormal_n.png|TCM_Normalmap|TRF_TrueColor|false
bc7|grad.png|TCM_QualityColor|TRF_TrueColor|false
bc7srgb|grad.png|TCM_QualityColor|TRF_TrueColor|true
bc6h|grad.png|TCM_HalfHDR_Unsigned|TRF_HDRFloat|false
fromtga|grad.tga|TCM_None|TRF_TrueColor|false
fromtiff|grad.tiff|TCM_None|TRF_TrueColor|false
frombmp|grad.bmp|TCM_None|TRF_TrueColor|false
fromjpg|grad.jpg|TCM_None|TRF_TrueColor|false
fromdds|grad.dds|TCM_None|TRF_TrueColor|false
bc7big|big1k.png|TCM_QualityColor|TRF_TrueColor|false
"
for line in $CASES; do
  IFS='|' read -r c f comp raw gamma <<< "$line"
  d="$RES/import/$c"; mkdir -p "$d"; cp "$IN/$f" "$d/"
  XbmImportArgs__Compression=$comp XbmImportArgs__RawFormat=$raw XbmImportArgs__IsGamma=$gamma \
    run "$c" import "$CLI" import "$(abs "$d/$f")" -o "$(abs "$d")"
  x="$d/${f%.*}.xbm"
  [ -f "$x" ] || { printf '%s\tnoxbm\t-\t-\n' "$c" >> "$TSV"; continue; }
  for e in png tga dds; do
    o="$RES/export/$c/$e"; mkdir -p "$o"; cp "$x" "$o/"
    # the CLI refuses ANY export without --gamepath while MeshExportArgs.withMaterials is on (its default)
    MeshExportArgs__withMaterials=false run "$c" "export_$e" "$CLI" export "$(abs "$o/$(basename "$x")")" -o "$(abs "$o")" --uext $e
  done
done
echo "done: $TSV"; cat "$TSV"
