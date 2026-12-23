# Builds a mod. -Root is its folder. -Target builds only that one. The mods' own dev/build.ps1 calls this.
param([Parameter(Mandatory)][string]$Root, [string]$Preset, [string]$Target)

$ErrorActionPreference = 'Stop'

Set-Location $Root

if (-not $Preset) {
    # The dev preset is in the gitignored user presets and builds on the xtkit working copy.
    $Preset = if (Test-Path 'CMakeUserPresets.json') { 'dev' } else { 'release' }
}

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { throw 'vswhere.exe not found. Install Visual Studio with the C++ desktop workload.' }

$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'No Visual Studio with the x64 C++ tools was found.' }

# VsDevCmd calls vswhere by bare name.
$env:PATH = "$(Split-Path $vswhere);$env:PATH"
$devShell = Join-Path $vs 'Common7\Tools\Microsoft.VisualStudio.DevShell.dll'
Import-Module $devShell
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments '-arch=x64 -host_arch=x64' | Out-Null

if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) { throw "CMake is missing. Add 'C++ CMake tools for Windows' in the Visual Studio Installer." }
if (-not $env:VCPKG_ROOT) { $env:VCPKG_ROOT = Join-Path $vs 'VC\vcpkg' }
if (-not (Test-Path (Join-Path $env:VCPKG_ROOT 'scripts\buildsystems\vcpkg.cmake'))) { throw "vcpkg not found at $env:VCPKG_ROOT. Set VCPKG_ROOT." }

# Named here since a build folder remembers the kit it was first made with.
$kit = (Split-Path -Parent $PSScriptRoot) -replace '\\', '/'
cmake --preset $Preset "-DXTKIT_DIR=$kit"
if ($LASTEXITCODE) { exit $LASTEXITCODE }

$only = if ($Target) { @('--target', $Target) } else { @() }
cmake --build --preset $Preset @only
exit $LASTEXITCODE
