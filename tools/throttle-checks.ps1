# One-copy checks that the timers added in 1.16.0 (per-frame work moved to 100-1000 ms timers) did not break:
#   horn envelope  - the release fade still steps the volume every few ms (per-frame dtMs, no clicks)
#   AutoPilot=1    - the [Debug] switch still engages the autopilot by itself in free roam
#   autosave       - the career is saved after a finished event
#   drag steer     - a drag race (12.7.3) starts with the free-steering patch on and runs to the finish
# Run it with the build under test and again with a build from before the change (8b84c7d) for the "before" log:
#   tools\throttle-checks.ps1 -Asi build\MWTogether.asi -Tag after
#   tools\throttle-checks.ps1 -Asi D:\path\to\old\MWTogether.asi -Tag before
# Needs a game slot (screen). The game is closed by PID at the end.
param(
    [Parameter(Mandatory)][string]$Asi,
    [string]$Tag = 'after',
    [string]$Game = 'D:\Games\MWT-release-test',
    [string]$Out = 'D:\nfsmw-pool\dist\throttle',
    [string]$RaceEvent = '13.5.1',
    [string]$DragEvent = '12.7.3',
    [int]$MaxHornGapMs = 40,          # biggest gap between two volume steps while the horn fades out
    [int]$MinHornSteps = 6            # a 150 ms release should step at least this often
)
$ErrorActionPreference = 'Continue'
[Threading.Thread]::CurrentThread.CurrentCulture = [Globalization.CultureInfo]::InvariantCulture
if (-not (Test-Path $Asi)) { "no such file: $Asi"; exit 1 }
if (Get-Process speed, speed2 -ErrorAction SilentlyContinue) { 'a game is already running - not started'; exit 2 }
. (Join-Path $PSScriptRoot 'ingame.ps1')
New-Item -ItemType Directory -Force $Out | Out-Null
$sum = "$Out\${Tag}_summary.txt"; Remove-Item $sum -ErrorAction SilentlyContinue
$fails = New-Object Collections.Generic.List[string]
function Say($t) { $t; Add-Content $sum $t }
$ini = "$Game\scripts\MWTogether.ini"; $logf = "$Game\scripts\MWTogether.log"
function Set-DebugKey($key, $val) {   # [Debug] key=val in the ini (adds the section / key when missing)
    $t = if (Test-Path $ini) { Get-Content $ini -Raw } else { '' }
    if ($t -notmatch '(?im)^\[Debug\]') { $t = $t.TrimEnd() + "`r`n[Debug]`r`n" }
    if ($t -match "(?im)^$key\s*=") { $t = [regex]::Replace($t, "(?im)^$key\s*=.*$", "$key=$val") }
    else { $t = [regex]::Replace($t, '(?im)^\[Debug\]\s*$', "[Debug]`r`n$key=$val", 1) }
    Set-Content $ini $t -Encoding ASCII
}
function Lines { @(Get-Content $logf -ErrorAction SilentlyContinue).Count }
function WaitNew($pat, $skip, $sec) {
    $end = (Get-Date).AddSeconds($sec)
    while ((Get-Date) -lt $end) {
        if (Get-Content $logf -ErrorAction SilentlyContinue | Select-Object -Skip $skip | Select-String -Pattern $pat -Quiet) { return $true }
        Start-Sleep -Milliseconds 700
    }
    $false
}
function Speed {
    Send-MwtCmd 'pos' | Out-Null; Start-Sleep -Milliseconds 500
    $l = Get-Content $logf | Select-String -Pattern 'pos (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) speed (-?[\d.]+)' | Select-Object -Last 1
    if ($l) { [double]$l.Matches[0].Groups[4].Value } else { -1 }
}

Copy-Item $Asi "$Game\scripts\MWTogether.asi" -Force -ErrorAction Stop
Remove-Item $logf, "$Game\scripts\MWTogether.cmd" -Force -ErrorAction SilentlyContinue
Set-DebugKey 'AutoPilot' 1
$p = Start-Process "$Game\speed.exe" -WorkingDirectory $Game -PassThru
Say "[$Tag] asi $Asi - PID $($p.Id) - $(Get-Date -Format 'yyyy-MM-dd HH:mm')"
try {
    Initialize-MwtInGame -Game $Game
    Start-MwtGame -KeepRunning | Out-Null
    Start-Sleep 10

    # 1. AutoPilot=1: no command sent, the car must start driving by itself in free roam
    $s1 = 0; for ($i = 0; $i -lt 18 -and $s1 -lt 5; ++$i) { Start-Sleep 5; $s1 = Speed }
    Say ("AutoPilot=1: speed {0:F1} m/s with no autopilot command sent - {1}" -f $s1, $(if ($s1 -ge 5) { 'PASS' } else { 'FAIL' }))
    if ($s1 -lt 5) { $fails.Add('AutoPilot=1 did not engage') }
    Set-DebugKey 'AutoPilot' 0

    # 2. horn envelope: the fade after "horn off" steps the volume often (per frame), not once per timer tick
    Send-MwtCmd 'horntrace' | Out-Null; Start-Sleep 1
    Send-MwtCmd 'horn on' | Out-Null; Start-Sleep 2
    $h0 = Lines
    Send-MwtCmd 'horn off' | Out-Null; Start-Sleep 2
    $t = @(Get-Content $logf | Select-Object -Skip $h0 | Select-String -Pattern 'Horn trace: .* (set|stop) volume (\d+) .* at ([\d.]+) ms' | ForEach-Object { [double]$_.Matches[0].Groups[3].Value })
    if ($t.Count -ge 2) {
        $gaps = for ($i = 1; $i -lt $t.Count; ++$i) { $t[$i] - $t[$i - 1] }
        $mx = ($gaps | Measure-Object -Maximum).Maximum; $ok = $t.Count -ge $MinHornSteps -and $mx -le $MaxHornGapMs
        Say ("horn release: {0} volume steps, biggest gap {1:F1} ms (need >= {2} steps, gap <= {3} ms) - {4}" -f $t.Count, $mx, $MinHornSteps, $MaxHornGapMs, $(if ($ok) { 'PASS' } else { 'FAIL' }))
        if (-not $ok) { $fails.Add("horn release steps $($t.Count), gap $([math]::Round($mx,1)) ms") }
    } else { Say "horn release: no horn trace lines after 'horn off' - FAIL"; $fails.Add('no horn trace lines') }
    Send-MwtCmd 'horntrace' | Out-Null

    # 3. autosave after a finished event (autopilot drives the race), then 4. a drag race
    foreach ($ev in @(@($RaceEvent, 'race'), @($DragEvent, 'drag'))) {
        $e = $ev[0]; $what = $ev[1]; $s = Lines
        Send-MwtCmd "event $e" | Out-Null
        $go = WaitNew 'Start: (go \(|on the grid - no wait)' $s 180
        if (-not $go) { Say "${what} $e : did not start - FAIL"; $fails.Add("$what did not start"); continue }
        if ($what -eq 'drag') { Say ("drag {0}: free steering patch {1}" -f $e, $(if (Get-Content $logf | Select-Object -Skip $s | Select-String 'drag races steer freely' -Quiet) { 'on' } else { 'not logged' })) }
        Send-MwtCmd 'autopilot' | Out-Null; Start-Sleep 1
        $ap = Get-Content $logf -Tail 30 | Select-String -Pattern "Command 'autopilot': autopilot (ON|off)" | Select-Object -Last 1
        if ($ap -and $ap.Matches[0].Groups[1].Value -eq 'off') { Send-MwtCmd 'autopilot' | Out-Null }   # the command toggles; the ini switch may have it on already
        $fin = WaitNew 'Race: we finished' $s 420
        Say "$what ${e}: finished $fin"
        if (-not $fin) { $fails.Add("$what not finished"); continue }
        Start-Sleep 8; Send-MwtCmd 'autopilot' | Out-Null
        foreach ($scr in 'InGamePhotoMaster.fng', 'PostRace_Pursuit.fng', 'PostRace_Results.fng') { Send-MwtCmd "accept $scr" | Out-Null; Start-Sleep 3 }
        if ($what -eq 'race') {
            $sv = WaitNew 'AutoSave: ' $s 150
            Say "autosave after the ${what}: $(if ($sv) { 'PASS' } else { 'FAIL (no AutoSave line within 150 s)' })"
            if (-not $sv) { $fails.Add('no autosave after the race') }
        }
    }
} catch { Say "ERR $_"; $fails.Add("script error: $_") }
finally {
    taskkill /PID $p.Id /T /F 2>$null | Out-Null
    try { Wait-Process -Id $p.Id -Timeout 20 -ErrorAction Stop } catch {}
    Copy-Item $logf "$Out\${Tag}_game.log" -Force -ErrorAction SilentlyContinue
    Set-DebugKey 'AutoPilot' 0
}
$bad = @(Get-Content "$Out\${Tag}_game.log" -ErrorAction SilentlyContinue | Select-String -CaseSensitive -Pattern 'CRASH|exception')
Say "crash/exception lines: $($bad.Count)"; if ($bad.Count) { $fails.Add("$($bad.Count) crash/exception lines") }
Say $(if ($fails.Count) { "RESULT: FAIL - " + ($fails -join '; ') } else { 'RESULT: PASS' })
exit $(if ($fails.Count) { 1 } else { 0 })
