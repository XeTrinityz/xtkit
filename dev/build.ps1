# -Target builds only that one, like xtoffline.
param([string]$Preset = 'release', [string]$Target = '')

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products * -property installationPath
if (-not $vs) { throw 'Visual Studio not found' }

$cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (-not (Test-Path $cmake)) { throw "CMake isn't in $vs. Add the C++ CMake tools in the Visual Studio Installer." }
if (-not $env:VCPKG_ROOT) { $env:VCPKG_ROOT = Join-Path $vs 'VC\vcpkg' }

Push-Location (Split-Path $PSScriptRoot)
try {
    & $cmake --preset $Preset
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    $only = if ($Target) { @('--target', $Target) } else { @() }
    & $cmake --build --preset $Preset @only
    exit $LASTEXITCODE
}
finally {
    Pop-Location
}
