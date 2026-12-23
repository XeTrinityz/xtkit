# Builds the offline renderer and runs every scene in it. Each draws the real menu and toasts to pictures and checks
# how they act, with no window and no focus, so it can run while a game does. -Only picks scenes, like toast-rules or
# toast*. -Backdrop day or night puts a made-up game behind the menu. -Preset builds in another folder. New scenes go in
# offline/menu.cpp, offline/browsers.cpp, offline/input.cpp and offline/toasts.cpp.
param([string]$Only = '*', [ValidateSet('', 'day', 'night')][string]$Backdrop = '', [string]$Preset = 'release')

$root = Split-Path $PSScriptRoot
$exe = Join-Path $root "build\$Preset\offline\Release\xtoffline.exe"
& (Join-Path $PSScriptRoot 'build.ps1') -Preset $Preset -Target xtoffline
if ($LASTEXITCODE) { exit $LASTEXITCODE }

$scenes = @(& $exe --list | Where-Object { $_ -like $Only })
if (-not $scenes) { throw "No scene is called $Only." }

# A few at a time, which leaves most of the processor to a game.
$waiting = [System.Collections.Queue]::new($scenes)
$running = @()
$failed = 0
while ($waiting.Count -or $running) {
    while ($waiting.Count -and $running.Count -lt 4) {
        $scene = $waiting.Dequeue()
        $out = Join-Path $root "build\runs\offline\$scene"
        New-Item -ItemType Directory -Force $out | Out-Null
        $log = Join-Path $out 'log.txt'
        $arguments = "$scene --out `"$out`""
        if ($Backdrop) { $arguments += " --backdrop $Backdrop" }
        $process = Start-Process $exe $arguments -NoNewWindow -PassThru -RedirectStandardOutput $log
        # Without this the exit code is empty once it's done.
        $null = $process.Handle
        $running += [pscustomobject]@{ Scene = $scene; Log = $log; Process = $process }
    }
    Start-Sleep -Milliseconds 50
    # Asked once, since one that ends between two looks would go unreported.
    $done, $running = $running.Where({ $_.Process.HasExited }, 'Split')
    foreach ($run in $done) {
        $lines = @(Get-Content $run.Log)
        $code = $run.Process.ExitCode
        if ($code -ne 0) {
            $failed++
            Write-Output "FAIL $($run.Scene) (exit code $code)"
            $lines | Where-Object { $_ -match '^FAIL' } | ForEach-Object { Write-Output "    $_" }
        }
        else {
            $checks = @($lines | Where-Object { $_ -match '^ok' }).Count
            $shots = @($lines | Where-Object { $_ -match '^shot' }).Count
            Write-Output "ok   $($run.Scene), $checks checks, $shots pictures"
        }
    }
}
Write-Output "$failed scene(s) failed. Pictures and logs are in build\runs\offline."
exit $failed
