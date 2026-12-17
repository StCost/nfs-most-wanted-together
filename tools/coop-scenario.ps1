# Two-copy scenario on one PC: (a) a Challenge Series pursuit start, reporting how far apart the two cars are at
# the start; (b) two races one after the other (the second start must work as the first), again with the start
# distance; (c) free roam traffic for -TrafficMinutes with the "Traffic: causes (10 s)" log: copies removed by
# the game ("gameRemoved") and built per 10 s. Prints a summary with PASS / FAIL against the limits:
#   start distance <= -MaxStartM (5 m), no crash line, churn per 10 s <= -MaxChurn (gameRemoved and built each).
#
#   tools\coop-scenario.ps1 -Asi build\MWTogether.asi -Tag K1
#   tools\coop-scenario.ps1 -Asi build\MWTogether.asi -Tag K1 -TrafficMinutes 10 -PursuitEvent 19.8.37
#
# Refuses to start while speed.exe / speed2.exe runs. Needs a dev build (the test commands). Closes both games by PID.
# Logs, the summary (<Tag>_summary.txt) and screenshots (the other car must be visible) go to -Out as <Tag>_*.
param(
    [string]$Tag = 'K',
    [Parameter(Mandatory)][string]$Asi,
    [string]$HostGame = 'D:\Games\MWT-release-test',
    [string]$ClientGame = 'D:\Games\MWT-test-2',
    [string]$Out = (Join-Path $env:TEMP 'mwt-scenario'),
    [string]$PursuitEvent = '',          # a Challenge Series pursuit (type 8); '' = the first type 8 event of "events"
    [string]$RaceEvent = '13.5.1',
    [int]$TrafficMinutes = 10,
    [double]$MaxStartM = 5,
    [int]$MaxChurn = 12,
    [int]$PursuitSec = 40
)
[Threading.Thread]::CurrentThread.CurrentCulture = [Globalization.CultureInfo]::InvariantCulture
if (-not (Test-Path $Asi)) { "no such file: $Asi"; exit 1 }
if (Get-Process speed, speed2 -ErrorAction SilentlyContinue) { 'a game is already running - not started'; exit 2 }
. (Join-Path $PSScriptRoot 'ingame.ps1')
$H = $HostGame; $A = $ClientGame; $o = $Out
New-Item -ItemType Directory -Force $o | Out-Null
$sum = "$o\${Tag}_summary.txt"; Remove-Item $sum -ErrorAction SilentlyContinue
$tC = '00:00:00'
$fails = New-Object Collections.Generic.List[string]
function Say($t) { $t; Add-Content $sum $t }
function On($g) { Initialize-MwtInGame -Game $g }
function Cmd($g, $c) { On $g; Send-MwtCmd $c | Out-Null }
function Shot($g, $n) { Cmd $g "shot+ $o\${Tag}_$n.bmp" }
function Pos($g) {   # the car's position from the game's own "pos" command
    Cmd $g 'pos'; Start-Sleep -Milliseconds 400
    $l = Get-Content "$g\scripts\MWTogether.log" | Select-String -Pattern 'pos (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) speed' | Select-Object -Last 1
    if (-not $l) { return $null }
    @([double]$l.Matches[0].Groups[1].Value, [double]$l.Matches[0].Groups[2].Value, [double]$l.Matches[0].Groups[3].Value)
}
function Gap($label) {
    $p1 = Pos $H; $p2 = Pos $A
    if (-not $p1 -or -not $p2) { Say "$label start distance: no position read"; $fails.Add("${label}: no position"); return }
    $d = [math]::Sqrt([math]::Pow($p1[0]-$p2[0],2) + [math]::Pow($p1[1]-$p2[1],2) + [math]::Pow($p1[2]-$p2[2],2))
    $ok = $d -le $MaxStartM
    Say ("{0} start distance: {1:F1} m (limit {2} m) {3}" -f $label, $d, $MaxStartM, $(if ($ok) { 'PASS' } else { 'FAIL' }))
    if (-not $ok) { $fails.Add("$label start distance $([math]::Round($d,1)) m") }
}
function LogLines($g) { @(Get-Content "$g\scripts\MWTogether.log" -ErrorAction SilentlyContinue).Count }
function WaitNew($g, $pat, $skip, $sec) {   # a log line matching $pat that appeared after the first $skip lines
    $end = (Get-Date).AddSeconds($sec)
    while ((Get-Date) -lt $end) {
        if (Get-Content "$g\scripts\MWTogether.log" -ErrorAction SilentlyContinue | Select-Object -Skip $skip | Select-String -Pattern $pat -Quiet) { return $true }
        Start-Sleep -Milliseconds 700
    }
    $false
}
function StartBoth($ev, $label) {
    $sh = LogLines $H; $sa = LogLines $A
    Cmd $H "event $ev"
    $okH = WaitNew $H 'Start: go \(' $sh 180; $okC = WaitNew $A 'Start: (go \(|rolling start let go)' $sa 90
    Say "$label start: host $okH, client $okC"
    if (-not ($okH -and $okC)) { $fails.Add("$label did not start on both") }
    Gap $label
    Shot $H "${label}_host"; Shot $A "${label}_client"
}
function Dismiss {
    foreach ($g in $H, $A) { Cmd $g 'accept InGamePhotoMaster.fng'; Start-Sleep 3; Cmd $g 'accept PostRace_Results.fng' }
    Start-Sleep 20
}
foreach ($g in $H, $A) { Copy-Item $Asi "$g\scripts\MWTogether.asi" -Force -ErrorAction Stop; Remove-Item "$g\scripts\MWTogether.log", "$g\scripts\MWTogether.cmd" -Force -ErrorAction SilentlyContinue }
$ph = Start-Process "$H\speed.exe" -WorkingDirectory $H -PassThru; Start-Sleep 5
$pa = Start-Process "$A\speed2.exe" -WorkingDirectory $A -PassThru
Say "[$Tag] asi $Asi - PIDs $($ph.Id) $($pa.Id) - $(Get-Date -Format 'yyyy-MM-dd HH:mm')"
try {
    On $H; Start-MwtGame -KeepRunning | Out-Null; On $A; Start-MwtGame -KeepRunning | Out-Null
    On $H; Say ("host sees client car: " + (Wait-MwtLog 'Ghost acquired' 120)); Start-Sleep 6

    # (a) Challenge Series pursuit start
    if (-not $PursuitEvent) {
        Cmd $H 'events'; Start-Sleep 3
        $m = Get-Content "$H\scripts\MWTogether.log" | Select-String -Pattern 'Events:\s+(\S+)\s+type 8 car' | Select-Object -First 1
        if ($m) { $PursuitEvent = $m.Matches[0].Groups[1].Value }
    }
    if ($PursuitEvent) {
        Say "(a) Challenge Series pursuit $PursuitEvent"
        StartBoth $PursuitEvent 'pursuit'
        Start-Sleep $PursuitSec; Shot $H 'pursuit_later_host'; Shot $A 'pursuit_later_client'
        $sh = LogLines $H; $sa = LogLines $A
        Cmd $H 'autopilot'; Cmd $A 'autopilot'
        $f = WaitNew $H 'Race: we finished' $sh 600; $f2 = WaitNew $A 'Race: (we finished|the other player won)' $sa 120
        Say "pursuit finished: host $f, client $f2"
        if (-not $f) { $fails.Add('pursuit not finished') }
        Start-Sleep 8; Dismiss
    } else { Say '(a) no type 8 event found'; $fails.Add('no pursuit event') }

    # (b) two races one after the other
    foreach ($n in 1, 2) {
        Say "(b) race $n ($RaceEvent)"
        StartBoth $RaceEvent "race$n"
        $sh = LogLines $H; $sa = LogLines $A
        Cmd $H 'autopilot'; Cmd $A 'autopilot'
        $f = WaitNew $H 'Race: we finished' $sh 420; $f2 = WaitNew $A 'Race: (we finished|we.re over the line|the other player won)' $sa 90
        Say "race $n finished: host $f, client $f2"
        if (-not ($f -and $f2)) { $fails.Add("race $n not finished on both") }
        Start-Sleep 8; Shot $H "race${n}_results_host"; Dismiss
    }

    # (c) traffic in free roam
    $tC = Get-Date -Format 'HH:mm:ss'
    Say "(c) free roam traffic for $TrafficMinutes min (both on autopilot)"
    Cmd $H 'autopilot'; Cmd $A 'autopilot'
    Start-Sleep ($TrafficMinutes * 60)
    Shot $H 'traffic_host'; Shot $A 'traffic_client'
} catch { Say "ERR $_"; $fails.Add("script error: $_") }
finally {
    foreach ($p in $ph, $pa) { taskkill /PID $p.Id /T /F 2>$null | Out-Null }
    foreach ($p in $ph, $pa) { try { Wait-Process -Id $p.Id -Timeout 20 -ErrorAction Stop } catch {} }
    Copy-Item "$H\scripts\MWTogether.log" "$o\${Tag}_host.log" -Force; Copy-Item "$A\scripts\MWTogether.log" "$o\${Tag}_client.log" -Force
    Add-Type -AssemblyName System.Drawing
    Get-ChildItem $o -Filter "${Tag}_*.bmp" | ForEach-Object { $b = [Drawing.Image]::FromFile($_.FullName); $b.Save(($_.FullName -replace '\.bmp$', '.png'), [Drawing.Imaging.ImageFormat]::Png); $b.Dispose(); Remove-Item $_.FullName }
}
# the traffic causes log, per 10 s: "... removed by the game N, ... | copies built M"
foreach ($side in 'host', 'client') {
    $log = "$o\${Tag}_$side.log"
    $rows = @(Get-Content $log | Where-Object { $_.Length -gt 9 -and $_.Substring(1, 8) -ge $tC } | Select-String -Pattern 'Traffic: causes \(10 s\).*removed by the game (\d+).*copies built (\d+)')
    $rem = @($rows | ForEach-Object { [int]$_.Matches[0].Groups[1].Value }); $blt = @($rows | ForEach-Object { [int]$_.Matches[0].Groups[2].Value })
    if ($rows.Count -eq 0) { Say "$side traffic churn: no cause lines (nothing removed or built)"; continue }
    $mr = ($rem | Measure-Object -Maximum -Average); $mb = ($blt | Measure-Object -Maximum -Average)
    $ok = $mr.Maximum -le $MaxChurn -and $mb.Maximum -le $MaxChurn
    Say ("{0} traffic churn per 10 s over {1} windows: removed by the game avg {2:F1} max {3}, built avg {4:F1} max {5} (limit {6}) {7}" -f $side, $rows.Count, $mr.Average, $mr.Maximum, $mb.Average, $mb.Maximum, $MaxChurn, $(if ($ok) { 'PASS' } else { 'FAIL' }))
    if (-not $ok) { $fails.Add("$side traffic churn max removed $($mr.Maximum) / built $($mb.Maximum)") }
}
foreach ($side in 'host', 'client') {
    $bad = @(Get-Content "$o\${Tag}_$side.log" | Select-String -CaseSensitive -Pattern 'CRASH|exception')
    Say "$side crash/exception lines: $($bad.Count)"
    if ($bad.Count) { $fails.Add("$side has $($bad.Count) crash/exception lines") }
}
Say $(if ($fails.Count) { "RESULT: FAIL - " + ($fails -join '; ') } else { 'RESULT: PASS' })
exit $(if ($fails.Count) { 1 } else { 0 })
