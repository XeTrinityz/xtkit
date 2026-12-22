# Takes the screenshots the design is checked against: each layout at 1080p and 4K on D3D11 and D3D12. The window can
# be bigger than the screen. Each run brings the sandbox to the front for a few seconds, so don't run it while playing.
param([string]$Only = '')

$root = Split-Path $PSScriptRoot
$exe = Join-Path $root 'build\release\sandbox\Release\xtsandbox.exe'
if (-not (Test-Path $exe)) { throw "Build first with dev/build.ps1. $exe isn't there." }

$sizes = @{ '1080p' = '1920x1080'; '4k' = '3840x2160' }
$failed = 0
foreach ($script in Get-ChildItem (Join-Path $root 'sandbox\shots') -Filter *.txt) {
    $layout = $script.BaseName
    if ($Only -and $layout -ne $Only) { continue }
    foreach ($size in $sizes.Keys) {
        foreach ($api in @('d3d11', 'd3d12')) {
            $out = Join-Path $root "build\shots\$layout-$size-$api"
            $lines = & $exe --script $script.FullName --out $out --size $sizes[$size] --api $api
            $bad = $lines | Where-Object { $_ -match '^FAIL|couldn''t|didn''t|fullscreen|lost focus|^shot .* FAILED' }
            if ($LASTEXITCODE -ne 0 -or $bad) {
                $failed++
                Write-Output "FAIL $layout $size $api"
                $bad | ForEach-Object { Write-Output "    $_" }
            }
            else {
                Write-Output "ok   $layout $size $api"
            }
        }
    }
}
Write-Output "$failed run(s) failed. Shots are in build\shots."
exit $failed
