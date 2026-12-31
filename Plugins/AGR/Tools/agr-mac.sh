#!/bin/bash
# AGR on macOS. Nanite needs the SM6 Metal path, so every mode passes -sm6.
#   agr-mac.sh build     [project]
#   agr-mac.sh test      [project]
#   agr-mac.sh batch     [project] -Textures=/abs/folder -Report=/abs/out [-Meshes= -Config= -Mode= -TileMm= -Rebuild]
#   agr-mac.sh benchmark [project] /Game/AGR/X/DA_X[,more] /abs/out
# SUBSTRATE=1 or 0 overrides the project's setting for this process only.
set -eu
: "${UE_ENGINE:=/Volumes/Samsung SSD 970 EVO Plus/UE_5.7/Engine}"
here=$(cd "$(dirname "$0")" && pwd)
mode=${1:?choose build, test, batch or benchmark}; shift
project=
if [ "${1##*.}" = uproject ]; then project=$(cd "$(dirname "$1")" && pwd)/$(basename "$1"); shift; fi
if [ -z "$project" ]; then for f in "$here"/../../../*.uproject; do project=$(cd "$(dirname "$f")" && pwd)/$(basename "$f"); done; fi
name=$(basename "$project" .uproject)
common=(-sm6 -unattended -nosplash -nosound -nop4)
if [ -n "${SUBSTRATE:-}" ]; then
  common+=("-ini:Engine:[/Script/Engine.RendererSettings]:r.Substrate=$SUBSTRATE" "-ini:Engine:[/Script/Engine.RendererSettings]:r.Substrate.ProjectGBufferFormat=1")
fi
if [ -n "${AGR_DDC:-}" ]; then export UE_LocalDataCachePath="$AGR_DDC"; common+=(-ddc=InstalledNoZenLocalFallback); fi
# One instance takes about 8 GB. Two at once can stall a small machine.
if [ "$mode" != build ] && ps -axo comm | grep -E "MacOS/UnrealEditor|Mac/UnrealEditor|MacOS/$name" >/dev/null; then
  echo "Unreal is already running. Close it first." >&2; exit 9
fi
cmd="$UE_ENGINE/Binaries/Mac/UnrealEditor-Cmd"
case "$mode" in
  build) exec "$UE_ENGINE/Build/BatchFiles/Mac/Build.sh" "${name}Editor" Mac Development "-Project=$project" -NoHotReload "$@" ;;
  test)
    log="$(dirname "$project")/Saved/Logs/AGRTests.log"
    "$cmd" "$project" "${common[@]}" "-ExecCmds=Automation RunTests AGR.; Quit" "-TestExit=Automation Test Queue Empty" "-abslog=$log" >/dev/null || true
    grep -E "Test Completed|LogAutomationController: (Error|Warning)" "$log" || { echo "no test ran, see $log" >&2; exit 1; }
    ! grep -q "Result={Fail" "$log" ;;
  batch) exec "$cmd" "$project" "${common[@]}" -run=AGRReconstruct -AllowCommandletRendering -stdout "$@" ;;
  benchmark)
    assets=${1:?pass data assets, separated by commas}; out=${2:?pass an absolute output folder}; shift 2
    mkdir -p "$out"
    exec "$UE_ENGINE/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$project" /Engine/Maps/Entry -game -windowed -ResX=1600 -ResY=900 -ForceRes \
      "${common[@]}" "-AGRBenchmark=$assets" "-AGROut=$out" "-ExecCmds=t.MaxFPS 0,r.VSync 0,r.ScreenPercentage 100" "-abslog=$out/run.log" "$@" ;;
  *) echo "choose build, test, batch or benchmark" >&2; exit 2 ;;
esac
