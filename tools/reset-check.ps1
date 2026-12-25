# Two copies on this PC: while the host's reset car blinks, the client must still handle hits
# on the host's cops, and neither side may collide with the other player's car.
#   powershell -File tools\reset-check.ps1 [-Asi build\reset-check\before.asi] [-Name before]
# Result: PASS / FAIL / INCONCLUSIVE, logs in build\reset-check\<Name>-host.log / -client.log
param(
    [string]$Asi = 'build\MWTogether.asi',
    [string]$Name = 'after',
    [string]$H = 'D:\Games\MWT-release-test',
    [string]$A = 'D:\Games\MWT-test-2',
    [int]$Rounds = 3
)
[Threading.Thread]::CurrentThread.CurrentCulture = [Globalization.CultureInfo]::InvariantCulture
if (Get-Process speed, speed2 -ErrorAction SilentlyContinue) { 'a game is already running - not started'; exit 2 }
. "$PSScriptRoot\ingame.ps1"
$root = Split-Path $PSScriptRoot
$asiPath = (Resolve-Path (Join-Path $root $Asi) -ErrorAction Stop).Path
$out = "$root\build\reset-check"; New-Item -ItemType Directory -Force $out | Out-Null

function Cmd($g, $c) { Initialize-MwtInGame -Game $g; Send-MwtCmd $c | Out-Null }
function Log($g) { @(Get-Content "$g\scripts\MWTogether.log") }

$docs = [Environment]::GetFolderPath('MyDocuments')
$real = "$docs\NFS Most Wanted"; $keep = "$docs\NFS Most Wanted.real-reset"
Rename-Item $real $keep -ErrorAction Stop
$ph = $null; $pa = $null; $good = 0; $bad = 0; $skip = 0
try {
    Copy-Item $keep $real -Recurse
    foreach ($g in $H, $A) {
        Copy-Item $asiPath "$g\scripts\MWTogether.asi" -Force
        Remove-Item "$g\scripts\MWTogether.log", "$g\scripts\MWTogether.cmd" -Force -ErrorAction SilentlyContinue
    }
    $ph = Start-Process "$H\speed.exe" -WorkingDirectory $H -PassThru; Start-Sleep 5
    $pa = Start-Process "$A\speed2.exe" -WorkingDirectory $A -PassThru
    foreach ($g in $H, $A) { Initialize-MwtInGame -Game $g; "in world: " + (Start-MwtGame -KeepRunning) }
    Initialize-MwtInGame -Game $H; "ghost: " + (Wait-MwtLog 'Ghost acquired' 120); Start-Sleep 8
    Cmd $H 'nobust on'; Cmd $A 'nobust on'
    foreach ($i in 1..3) { Cmd $H 'cop'; Start-Sleep 3 }
    Cmd $H 'pursuit'; Start-Sleep 10
    # wait until the client can ram one of the host's cops
    foreach ($i in 1..8) {
        Cmd $A 'ram cop'; Start-Sleep 5
        $l = Log $A | Select-String "Command 'ram cop'" | Select-Object -Last 1
        if ("$l" -match 'ramming') { break }
    }
    foreach ($r in 1..$Rounds) {
        Start-Sleep 6   # past the previous blink
        $from = (Log $A).Count
        Cmd $H 'reset'; Start-Sleep -Milliseconds 300; Cmd $A 'ram cop'; Start-Sleep 9
        $new = @(Log $A | Select-Object -Skip $from)
        $inBlink = $false; $seen = $false; $hit = $false; $rammed = $false
        foreach ($line in $new) {
            if ($line -match 'the other player reset their car') { $inBlink = $true; $seen = $true }
            elseif ($line -match 'Ghost collisions ON') { $inBlink = $false }
            elseif ($line -match "Command 'ram cop': ramming") { $rammed = $true }
            elseif ($inBlink -and $line -match "about to hit the other player's car") { $hit = $true }
        }
        if (-not $seen -or -not $rammed) { $skip++; "round ${r}: inconclusive (reset seen: $seen, ram started: $rammed)" }
        elseif ($hit) { $good++; "round ${r}: hit on the partner's cop handled during the blink" }
        else { $bad++; "round ${r}: NO hit handling during the blink" }
    }
    "-- host"; Log $H | Select-String 'reset|Ghost collisions' | Select-Object -Last 8 | ForEach-Object Line
    "-- client"; Log $A | Select-String 'reset|Ghost collisions|about to hit' | Select-Object -Last 12 | ForEach-Object Line
    "-- crashes"; foreach ($g in $H, $A) { Log $g | Select-String 'CRASH|fault' | ForEach-Object Line }
}
finally {
    foreach ($p in $ph, $pa) { if ($p) { taskkill /PID $p.Id /T /F 2>$null | Out-Null; try { Wait-Process -Id $p.Id -Timeout 20 -ErrorAction Stop } catch {} } }
    Copy-Item "$H\scripts\MWTogether.log" "$out\$Name-host.log" -Force -ErrorAction SilentlyContinue
    Copy-Item "$A\scripts\MWTogether.log" "$out\$Name-client.log" -Force -ErrorAction SilentlyContinue
    if (Test-Path $keep) {
        Remove-Item $real -Recurse -Force -ErrorAction SilentlyContinue
        if (-not (Test-Path $real)) { Rename-Item $keep $real } else { "PROFILE NOT RESTORED: $keep" }
    }
}
$verdict = if ($bad) { 'FAIL' } elseif ($good) { 'PASS' } else { 'INCONCLUSIVE' }
"$Name`: $verdict ($good ok, $bad failed, $skip inconclusive of $Rounds)"
if ($bad) { exit 1 } elseif (-not $good) { exit 3 }
