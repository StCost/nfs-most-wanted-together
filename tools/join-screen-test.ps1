# Two-copy test on one PC: the client has a free-roam screen up (speed-trap photo, or pursuit results /
# milestone rewards) when the host starts an event. Checks that the client Continues the screen first
# and reaches the grid with the race HUD.
#
#   tools\join-screen-test.ps1 -Asi build\MWTogether.asi -Tag T1                 # speed-trap photo
#   tools\join-screen-test.ps1 -Asi build\MWTogether.asi -Tag P1 -Mode pursuit   # pursuit results
#
# Copies -Asi into both games, starts host (speed.exe) and client (speed2.exe) in the background, and
# closes both by PID at the end. Logs and screenshots go to -Out as <Tag>_*.
param(
    [string]$Tag = 'T',
    [Parameter(Mandatory)][string]$Asi,
    [ValidateSet('photo', 'pursuit')][string]$Mode = 'photo',
    [string]$HostGame = 'D:\Games\MWT-release-test',
    [string]$ClientGame = 'D:\Games\MWT-test-2',
    [string]$Out = (Join-Path $env:TEMP 'mwt-join-screen'),
    [string]$Event = '7.7.4'
)
[Threading.Thread]::CurrentThread.CurrentCulture = [Globalization.CultureInfo]::InvariantCulture
. (Join-Path $PSScriptRoot 'ingame.ps1')
$H = $HostGame; $A = $ClientGame; $o = $Out
New-Item -ItemType Directory -Force $o | Out-Null
foreach ($g in $H, $A) { for ($i = 0; $i -lt 30; ++$i) { try { Copy-Item $Asi "$g\scripts\MWTogether.asi" -Force -ErrorAction Stop; break } catch { Start-Sleep 2 } }; Remove-Item "$g\scripts\MWTogether.log","$g\scripts\MWTogether.cmd" -Force -ErrorAction SilentlyContinue }
$ph = Start-Process "$H\speed.exe" -WorkingDirectory $H -PassThru; Start-Sleep 5
$pa = Start-Process "$A\speed2.exe" -WorkingDirectory $A -PassThru
"[$Tag] asi $Asi - PIDs $($ph.Id) $($pa.Id)"
function On($g) { Initialize-MwtInGame -Game $g }
function Shot($g, $n) { On $g; Send-MwtCmd "shot+ $o\${Tag}_$n.bmp" | Out-Null }
function ClientLog { Get-Content "$A\scripts\MWTogether.log" }
# True free roam on the client: no event loaded since the world came up, the pursuit hooks are in their
# open-world setup (in an event the line says "in this event too"), and only the HUD is on screen.
function Test-FreeRoam {
    $l = ClientLog
    $ev = $l | Select-String -Pattern 'Event: (starting|race parameters now)' -Quiet
    $pw = ($l | Select-String -Pattern "Pursuit: the other player's cops can start a pursuit on us" | Select -Last 1).Line
    $fe = ($l | Select-String -Pattern 'FE screens:' | Select -Last 1).Line
    $ok = (-not $ev) -and ($pw -match '\(open world\)') -and ($fe -match 'FE screens: \[HUD_SingleRace\.fng\]$')
    [pscustomobject]@{ Ok = $ok; Why = "event loaded: $ev | pursuit setup: $pw | FE: $fe" }
}
# On the grid: the mod puts our car on the road for the start (the line ends "before the start hold",
# "on the grid" or "settling" by the case), or the start goes off.
$gridPattern = 'Start: (our car put on the road|go \()'
try {
    On $H; Start-MwtGame -KeepRunning | Out-Null; On $A; Start-MwtGame -KeepRunning | Out-Null; "both in world"
    On $H; "host sees client car: " + (Wait-MwtLog 'Ghost acquired' 120)
    Start-Sleep 3
    $t0 = Get-Date; $fr = $null
    while (((Get-Date) - $t0).TotalSeconds -lt 60) { $fr = Test-FreeRoam; if ($fr.Ok) { break }; Start-Sleep 3 }
    "client in true free roam: $($fr.Ok) - $($fr.Why)"
    $t0 = Get-Date; $up = $false
    if ($Mode -eq 'pursuit') {
        # the client gets a pursuit; the shared pursuit chases the host too, so cops are removed on BOTH
        # sides until the client escapes and the pursuit results come up (a bust makes the run void)
        $scr = 'FE screens: \[(PostRace_Pursuit|PostRace_MilestoneRewards)'
        On $A; Send-MwtCmd 'pursuit 1' | Out-Null; Start-Sleep 6
        while (((Get-Date) - $t0).TotalSeconds -lt 300) {
            On $H; Send-MwtCmd 'uncop' | Out-Null; On $A; Send-MwtCmd 'uncop' | Out-Null; Start-Sleep 4
            if (Select-String "$A\scripts\MWTogether.log" -Pattern $scr -Quiet) { $up = $true; break }
            if (Select-String "$A\scripts\MWTogether.log","$H\scripts\MWTogether.log" -Pattern 'ours chase -> busted' -Quiet) { "BUSTED - run doesn't count"; break }
        }
        "pursuit results up on the client: $up after {0:F0} s" -f ((Get-Date) - $t0).TotalSeconds
    } else {
        # the client drives (autopilot) until a speed trap's photo is up, then stops
        $scr = 'FE screens: \[InGamePhotoMaster'
        On $A; Send-MwtCmd 'autopilot' | Out-Null
        while (((Get-Date) - $t0).TotalSeconds -lt 240) { Start-Sleep 3; if (Select-String "$A\scripts\MWTogether.log" -Pattern $scr -Quiet) { $up = $true; break } }
        On $A; Send-MwtCmd 'autopilot' | Out-Null
        "speed-trap photo up on the client: $up after {0:F0} s" -f ((Get-Date) - $t0).TotalSeconds
    }
    Start-Sleep 4; Shot $A 'client_screen'
    On $H; Send-MwtCmd "event $Event" | Out-Null
    On $A; "client on the grid: " + (Wait-MwtLog $gridPattern 180)
    Start-Sleep 6; Shot $A 'client_grid'
    Start-Sleep 15; Shot $A 'client_race'
    "--- client log after the screen came up:"
    $l = ClientLog; $i = ($l | Select-String -Pattern $scr | Select -First 1).LineNumber
    if ($i) { $l[($i - 1)..($l.Count - 1)] | Select-String -Pattern 'FE screens|in free roam - Continue|photo screen|Pursuit: (results|escaped|evaded|ours)|Event: (starting|using)|Start: (go|our car put on the road)' | ForEach-Object { $_.Line } | Select -First 20 }
    "client FE now: " + (($l | Select-String -Pattern 'FE screens' | Select -Last 1).Line)
} catch { "ERR $_" }
finally {
    foreach ($p in $ph, $pa) { taskkill /PID $p.Id /T /F 2>$null | Out-Null }
    foreach ($p in $ph, $pa) { try { Wait-Process -Id $p.Id -Timeout 20 -ErrorAction Stop } catch {} }
    Copy-Item "$H\scripts\MWTogether.log" "$o\${Tag}_host.log" -Force; Copy-Item "$A\scripts\MWTogether.log" "$o\${Tag}_client.log" -Force
    Add-Type -AssemblyName System.Drawing
    Get-ChildItem $o -Filter "${Tag}_*.bmp" | ForEach-Object { $b = [Drawing.Image]::FromFile($_.FullName); $s = New-Object Drawing.Bitmap $b, 1280, 540; $s.Save(($_.FullName -replace '\.bmp$', '.png'), [Drawing.Imaging.ImageFormat]::Png); $b.Dispose(); $s.Dispose(); Remove-Item $_.FullName }
}
