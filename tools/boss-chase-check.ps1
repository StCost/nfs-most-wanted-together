# Two copies on this PC: while the host is in a police chase, the client starts a Blacklist rival race.
# The host must stay in the chase, and the client's rival gate must close and open again.
#   powershell -File tools\boss-chase-check.ps1 [-Asi build\boss\before.asi] [-Name before]
# Result: PASS / FAIL / INCONCLUSIVE, logs in build\boss-chase\<Name>-host.log / -client.log
param(
    [string]$Asi = 'build\MWTogether.asi',
    [string]$Name = 'after',
    [string]$H = 'D:\Games\MWT-release-test',
    [string]$A = 'D:\Games\MWT-test-2',
    [string]$Profile = '',         # a saved "NFS Most Wanted" folder to test with (default: a copy of the real one)
    [string]$Alias = ''            # ... and the profile in it for both copies to load
)
[Threading.Thread]::CurrentThread.CurrentCulture = [Globalization.CultureInfo]::InvariantCulture
if (Get-Process speed, speed2 -ErrorAction SilentlyContinue) { 'a game is already running - not started'; exit 2 }
. "$PSScriptRoot\ingame.ps1"
$root = Split-Path $PSScriptRoot
$asiPath = (Resolve-Path (Join-Path $root $Asi) -ErrorAction Stop).Path
$out = "$root\build\boss-chase"; New-Item -ItemType Directory -Force $out | Out-Null

function Cmd($g, $c) { Initialize-MwtInGame -Game $g; Send-MwtCmd $c | Out-Null }
function Log($g) { @(Get-Content "$g\scripts\MWTogether.log") }
function Last($g, $pat) { "$(Log $g | Select-String $pat | Select-Object -Last 1)" }

$docs = [Environment]::GetFolderPath('MyDocuments')
$real = "$docs\NFS Most Wanted"; $keep = "$docs\NFS Most Wanted.real-boss"
if (Test-Path $keep) { "a kept profile is already there: $keep"; exit 2 }
Rename-Item $real $keep -ErrorAction Stop
$ph = $null; $pa = $null; $verdict = 'INCONCLUSIVE'
$inis = @{}; foreach ($g in $H, $A) { $inis[$g] = [IO.File]::ReadAllBytes("$g\scripts\MWTogether.ini") }
try {
    Copy-Item $(if ($Profile) { $Profile } else { $keep }) $real -Recurse
    foreach ($g in $H, $A) {
        Copy-Item $asiPath "$g\scripts\MWTogether.asi" -Force
        if ($Alias) { (Get-Content "$g\scripts\MWTogether.ini") -replace '^LastProfile=.*', "LastProfile=$Alias" | Set-Content "$g\scripts\MWTogether.ini" }
        Remove-Item "$g\scripts\MWTogether.log", "$g\scripts\MWTogether.cmd" -Force -ErrorAction SilentlyContinue
    }
    $ph = Start-Process "$H\speed.exe" -WorkingDirectory $H -PassThru; Start-Sleep 5
    $pa = Start-Process "$A\speed2.exe" -WorkingDirectory $A -PassThru
    foreach ($g in $H, $A) { Initialize-MwtInGame -Game $g; "in world: " + (Start-MwtGame -KeepRunning) }
    Initialize-MwtInGame -Game $H; "ghost: " + (Wait-MwtLog 'Ghost acquired' 120); Start-Sleep 8
    if ($Alias) { Start-Sleep 20 }      # a stuck career is repaired 15 s after it loads
    Cmd $A 'events'; Start-Sleep 3
    Cmd $A 'rivalgate'; Start-Sleep 1
    $gate = Last $A "Command 'rivalgate'"; "client: $gate"
    if ($gate -notmatch 'Blacklist #(\d+)') { throw 'no Blacklist number' }
    $bin = $Matches[1]
    $boss = Log $A | Select-String "Events: ($bin\.\d+\.\d+) +type \d+ BOSS" | Select-Object -First 1
    if (-not $boss) { throw "no rival race listed for #$bin" }
    $id = $boss.Matches[0].Groups[1].Value
    "rival race: $id"
    Cmd $H 'nobust on'
    foreach ($i in 1..3) { Cmd $H 'cop'; Start-Sleep 3 }
    Cmd $H 'pursuit'
    Initialize-MwtInGame -Game $H; "host chased: " + (Wait-MwtLog 'Pursuit: ours none -> chase' 30)
    Start-Sleep 4
    $closed = Last $A 'Rival: rival race #\d+ waits - police chase'
    "client gate: $closed"
    $from = (Log $H).Count
    Cmd $A "event $id"
    Start-Sleep 20
    $new = @(Log $H | Select-Object -Skip $from)
    $pulled = @($new | Select-String "Event: starting $id|Event: race parameters now $id")
    $stayed = @($new | Select-String 'not joined - we''re in a police chase')
    "host after the client's start:"; $new | Select-String 'Event:|Pursuit: ours' | Select-Object -First 8 | ForEach-Object Line
    Cmd $H 'uncop'
    Initialize-MwtInGame -Game $A; "chase over: " + (Wait-MwtLog 'open again - the police chase is over' 180)
    $open = Last $A 'Rival: rival race #\d+ open again - the police chase is over'
    "client gate after the chase: $open"
    $verdict = if ($pulled.Count) { 'FAIL' } elseif ($stayed.Count -and $closed -and $open) { 'PASS' } else { 'INCONCLUSIVE' }
    "-- crashes"; foreach ($g in $H, $A) { Log $g | Select-String 'CRASH|fault' | ForEach-Object Line }
}
catch { "stopped: $_" }
finally {
    foreach ($p in $ph, $pa) { if ($p) { taskkill /PID $p.Id /T /F 2>$null | Out-Null; try { Wait-Process -Id $p.Id -Timeout 20 -ErrorAction Stop } catch {} } }
    Copy-Item "$H\scripts\MWTogether.log" "$out\$Name-host.log" -Force -ErrorAction SilentlyContinue
    Copy-Item "$A\scripts\MWTogether.log" "$out\$Name-client.log" -Force -ErrorAction SilentlyContinue
    foreach ($g in $H, $A) { [IO.File]::WriteAllBytes("$g\scripts\MWTogether.ini", $inis[$g]) }
    if (Test-Path $keep) {
        Remove-Item $real -Recurse -Force -ErrorAction SilentlyContinue
        if (-not (Test-Path $real)) { Rename-Item $keep $real } else { "PROFILE NOT RESTORED: $keep" }
    }
}
"$Name`: $verdict"
if ($verdict -eq 'FAIL') { exit 1 } elseif ($verdict -ne 'PASS') { exit 3 }
