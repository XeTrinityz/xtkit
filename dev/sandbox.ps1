# Plays every sandbox script on every kind of game input and prints what failed. Each run brings the sandbox window to
# the front for a few seconds, so the PC can't be used while it runs. The full suite takes a long time and is for rare
# checks. -Quick plays a few scripts on the default setup only, for a check after each change.
# -Preset plays the sandbox from another build folder.
param([string]$Only = '', [switch]$Quick, [string]$Preset = 'release')

$quickScripts = @('smoke', 'keys-mnk', 'pad-rows', 'browser-mnk')

$root = Split-Path $PSScriptRoot
$exe = Join-Path $root "build\$Preset\sandbox\Release\xtsandbox.exe"
if (-not (Test-Path $exe)) { throw "Build first with dev/build.ps1. $exe isn't there." }

$setups = @(
    '',
    '--api d3d11',
    '--early',
    '--keys raw',
    '--keys dinput',
    '--keys dinput-exclusive',
    '--keys dinput --key-snapshots',
    '--mouse raw',
    '--mouse raw-nolegacy',
    '--mouse dinput',
    '--mouse dinput --mouse-snapshots',
    '--keys dinput-exclusive --mouse raw-nolegacy --pad fake-nested'
)
# Scripts that only touch the pad don't change with the keyboard and mouse setup, so they run once.
$padOnly = @('pad', 'pad-rows', 'pad-ps', 'keys-controller', 'browser-pad', 'browser-pad-ps', 'glyphs-pad', 'browser-mnk', 'keys-mnk-search', 'welcome-pad', 'welcome-mnk', 'scale', 'confirm-mnk')

$failed = 0
foreach ($script in Get-ChildItem (Join-Path $root 'sandbox\scripts') -Filter *.txt) {
    $name = $script.BaseName
    if ($Only -and $name -ne $Only) { continue }
    if ($Quick -and $quickScripts -notcontains $name) { continue }
    $runs = if ($Quick -or $padOnly -contains $name) { @('') } else { $setups }
    foreach ($setup in $runs) {
        $tag = if ($setup) { ($setup -replace '--', '' -replace ' ', '-') } else { 'default' }
        $out = Join-Path $root "build\runs\$name\$tag"
        $arguments = @('--script', $script.FullName, '--out', $out) + ($setup -split ' ' | Where-Object { $_ })
        $lines = & $exe @arguments
        $bad = $lines | Where-Object { $_ -match '^FAIL|couldn''t|didn''t|fullscreen|lost focus' }
        if ($LASTEXITCODE -ne 0 -or $bad) {
            $failed++
            Write-Output "FAIL $name [$tag]"
            $bad | ForEach-Object { Write-Output "    $_" }
        }
        else {
            Write-Output "ok   $name [$tag]"
        }
    }
}
Write-Output "$failed run(s) failed. Shots and logs are in build\runs."
exit $failed
