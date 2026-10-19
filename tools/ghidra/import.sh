#!/bin/sh
# Usage: tools/ghidra/import.sh <elf name>   (front.elf, level01.elf ... from tools/disc/rac2disc.py ghidra-elfs)
# Imports work/ghidra/elfs/<elf> into its own Ghidra project work/ghidra/projects/<stem> (one project per image, so
# several can be analysed at once), applies tools/ghidra/names/*.csv before auto-analysis, and exports the decompiled
# C to work/decomp/<stem>/. Everything written stays under work/ (git-ignored: it is game code).
# Needs GHIDRA_HOME (default ~/Applications/ghidra_12.1.3_PUBLIC) with ghidra-emotionengine-reloaded installed.
set -eu
cd "$(dirname "$0")/../.."
GHIDRA_HOME="${GHIDRA_HOME:-$HOME/Applications/ghidra_12.1.3_PUBLIC}"
NAME="${1:-front.elf}"
STEM="${NAME%.elf}"
ELF="work/ghidra/elfs/$NAME"
OUT="work/decomp/$STEM"
JAVA_HOME="${JAVA_HOME:-$(/usr/libexec/java_home -v 21 2>/dev/null || echo /opt/homebrew/opt/openjdk@21/libexec/openjdk.jdk/Contents/Home)}"
export JAVA_HOME PATH="$JAVA_HOME/bin:$PATH"
GP="${GP:-0x001aeff0}"   # .reginfo's gp (the same in every overlay: each .lit starts at 0x1a7c80)
case "$NAME" in
  level[0-9][0-9].elf) SCOPES="core,ovl,l${STEM#level}" ;;
  *) SCOPES=core,front ;;
esac
[ -f "$ELF" ] || { echo "no $ELF: run tools/disc/rac2disc.py <iso> ghidra-elfs work/ghidra/elfs first" >&2; exit 1; }
mkdir -p "work/ghidra/projects/$STEM" "$OUT"
"$GHIDRA_HOME/support/analyzeHeadless" "work/ghidra/projects/$STEM" rac2 \
  -import "$ELF" -overwrite \
  -processor r5900:LE:32:default -cspec default \
  -scriptPath tools/ghidra/scripts \
  -preScript ApplyNames.java tools/ghidra/names/rac2.csv "$SCOPES" "$GP" \
  -postScript ExportDecomp.java "$OUT" \
  -log "work/ghidra/headless_$STEM.log" > "work/ghidra/headless_$STEM.out" 2>&1
echo "done $STEM: $(wc -l < "$OUT/functions.tsv") functions"
