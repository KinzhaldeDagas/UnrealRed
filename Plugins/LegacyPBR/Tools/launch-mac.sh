#!/bin/bash
# Local preview. No persistent renderer or packaging settings change.
# Substrate is on for the process unless SUBSTRATE=0. Lean libraries work either way.
set -eu
cd "$(dirname "$0")/../../.."
: "${UE_ENGINE:=/Volumes/Samsung SSD 970 EVO Plus/UE_5.7/Engine}"
settings=('-ini:Engine:[/Script/Engine.RendererSettings]:r.Substrate=True'
          '-ini:Engine:[/Script/Engine.RendererSettings]:r.Substrate.ProjectGBufferFormat=1')
if [ "${SUBSTRATE:-1}" = 0 ]; then settings=('-ini:Engine:[/Script/Engine.RendererSettings]:r.Substrate=False'); fi
mode=${1:-editor}
if [ "$#" -gt 0 ]; then shift; fi
case "$mode" in
  build)
    exec "$UE_ENGINE/Build/BatchFiles/Mac/Build.sh" UnrealRedEditor Mac Development -Project="$PWD/UnrealRed.uproject" -NoHotReload "$@" ;;
  editor)
    exec "$UE_ENGINE/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$PWD/UnrealRed.uproject" "${settings[@]}" -sm6 "$@" ;;
  publish|check)
    report=${1:?pass an absolute report path}
    shift
    args=(-sm6 -AllowCommandletRendering)
    if [ "$mode" = check ]; then args=(-NullRHI); fi
    exec "$UE_ENGINE/Binaries/Mac/UnrealEditor-Cmd" "$PWD/UnrealRed.uproject" "${settings[@]}" -run=LegacyBake -Report="$report" -unattended -nop4 -nosplash -NoSound -stdout "${args[@]}" "$@" ;;
  audit)
    levels=${1:?pass levels such as dm02.rfl,l1s1.rfl}
    library=${2:?pass a DA_Library object path or none}
    out=${3:?pass an absolute output folder}
    shift 3
    mkdir -p "$out"
    args=(-game -windowed -ResX=1600 -ResY=900 -ForceRes -nosplash -nosound -unattended
          "-GameUserSettingsINI=$out/settings.ini" "-RFInstallDir=${RF_INSTALL_DIR:-$PWD/Red Faction}"
          "-RFLegacyAudit=$levels" "-RFLegacyAuditOut=$out" "-abslog=$out/run.log")
    if [ "$library" != none ]; then args+=("-LegacyPBRLibrary=$library"); fi
    exec "$UE_ENGINE/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$PWD/UnrealRed.uproject" "${settings[@]}" -sm6 "${args[@]}" "$@" ;;
  census)
    levels=${1:?pass levels such as dm02.rfl,l1s1.rfl}
    out=${2:?pass an absolute output folder}
    shift 2
    mkdir -p "$out"
    exec "$UE_ENGINE/Binaries/Mac/UnrealEditor.app/Contents/MacOS/UnrealEditor" "$PWD/UnrealRed.uproject" -game -NullRHI -nosplash -nosound -unattended \
      "-GameUserSettingsINI=$out/settings.ini" "-RFInstallDir=${RF_INSTALL_DIR:-$PWD/Red Faction}" \
      "-RFLegacyAudit=$levels" -RFLegacyCensus "-RFLegacyAuditOut=$out" "-abslog=$out/run.log" "$@" ;;
  *) echo "Choose build, editor, check, publish, audit or census" >&2; exit 2 ;;
esac
