# Lag collisions + cinematic cams. C gets ~360 ms ping, jitter, 5% loss (dev netsim); both drive on autopilot in
# free roam for 120 s (C near H: mirrors of H's traffic; apart: H's cars at C's car). Then, -Cine: C is chased,
# H rams C's cops with the game's Jump Cams option left on ('cinecams on'), then forced off; slow motion is logged.
param([string]$Asi, [string]$Tag, [switch]$Cine, [int]$DriveSec = 120, [switch]$NoAuto, [switch]$Bust)
$sp = Split-Path $MyInvocation.MyCommand.Path
. "$sp\duo.ps1"
New-Item -ItemType Directory -Force "$sp\logs11" | Out-Null
$mwt = "$env:USERPROFILE\Documents\NFS Most Wanted\MWT"; $aside = "$env:USERPROFILE\Documents\MWT_profile_aside"
if ((Test-Path $mwt) -and -not (Test-Path $aside)) { Move-Item $mwt $aside }
$ini = @{}; foreach ($w in 'H','C') { $p = "$($script:Dirs[$w])\scripts\MWTogether.ini"; $ini[$w] = [IO.File]::ReadAllText($p) }
try {
  foreach ($w in 'H','C') {
    Copy-Item $Asi "$($script:Dirs[$w])\scripts\MWTogether.asi" -Force
    $t = if ($NoAuto) { $ini[$w] } else { $ini[$w].Replace("AutoPilot=0", "AutoPilot=1") }
    if ($w -eq 'C') { $t = $t.Replace("[Debug]`r`n", "[Debug]`r`nNetDelayMs=180`r`nNetJitterMs=80`r`nNetLossPercent=5`r`n") }
    [IO.File]::WriteAllText("$($script:Dirs[$w])\scripts\MWTogether.ini", $t)
  }
  "H " + (Boot-One H); "C " + (Boot-One C); Start-Sleep 20
  "linked: " + [bool]((Log-Of H) -match 'Ghost acquired')
  Cmd C 'trafwatch on'
  Start-Sleep $DriveSec
  Shot C "$Tag-drive"
  "--- C (lag)"; Lines C 'lags|lag -|ping|Traffic watch: car .* back|near the host|away from the host|left their list' 25
  "--- H (peer-only)"; Lines H 'at the other player.s car|passed through the other player|lags|lag -' 20
  if ($Cine) {
    if (-not $NoAuto) { Cmd H 'autopilot'; Cmd C 'autopilot' }
    
    Cmd H 'nobust on'; Cmd C 'nobust on'
    foreach ($mode in 'on','off') {
      Cmd H "cinecams $mode"; "cinecams $mode"
      $h0 = (Log-Of H).Length
      Cmd C 'cop'; Cmd C 'cop'; Start-Sleep 2; Cmd C 'pursuit'; Start-Sleep 8
      for ($i = 0; $i -lt 4; $i++) { Cmd H 'ram cop'; Start-Sleep 5; Cmd H 'ram cop'; Start-Sleep 4; Cmd H 'copwreck'; Start-Sleep 4 }
      "--- H cinecams $mode"; ((Log-Of H).Substring($h0) -split "`r?`n") | Where-Object { $_ -match "Camera|wreck" } | Select-Object -Last 20
    }
  }
  if ($Bust) {
    foreach ($pair in @(@('C','H'), @('H','C'))) {
      $who = $pair[0]; $other = $pair[1]
      Cmd $who 'uncop'; Cmd $other 'uncop'; Cmd $who 'nobust off'; Cmd $other 'nobust on'
      Cmd $other 'autopilot'; Start-Sleep 15        # the partner drives away (> 30 m)
      $w0 = (Log-Of $who).Length; $o0 = (Log-Of $other).Length
      # pursuit first, then fresh cops 25 m from the standing car every 8 s, so they join the chase and box it
      # in (cops spawned before the pursuit stayed patrol cars and never closed in: 0 busts on 5 Dec)
      # a shared bust also busts the partner (bust3, 5 Dec: H was still on the bust screen, every command 'not in game'):
      # retry until the forced pursuit is really requested, up to 90 s
      for ($r = 0; $r -lt 18; $r++) { $p0 = (Log-Of $who).Length; Cmd $who 'pursuit'; if (Wait-Log $who "Command 'pursuit': pursuit start requested" 4 $p0) { break }; Cmd $who 'key enter' }
      "--- bust rig: pursuit requested after $r retries"
      Start-Sleep 3
      $ok = $false
      for ($k = 0; $k -lt 10 -and -not $ok; $k++) { Cmd $who 'cop'; $ok = Wait-Log $who 'we were busted' 8 $w0 }
      "--- bust rig: $k cop spawns, chasing counts: " + ((((Log-Of $who).Substring($w0) -split "`r?`n") | Where-Object { $_ -match 'Pursuit: mine yes \((\d+) cops' } | ForEach-Object { $Matches[1] }) -join ',')
      "--- bust of $who (partner $other away): $ok"
      Lines $who 'Ghost stats' 1
      ((Log-Of $who).Substring($w0) -split "`r?`n") | Where-Object { $_ -match 'busted|Busted|at the other player|passed through' } | Select-Object -Last 6
      ((Log-Of $other).Substring($o0) -split "`r?`n") | Where-Object { $_ -match 'busted|at the other player|passed through' } | Select-Object -Last 6
      Cmd $other 'autopilot'; Start-Sleep 20      # results / back to free roam
    }
  }  "alive: H $([bool](Proc-Of H)) C $([bool](Proc-Of C))"
} finally {
  Close-All | Out-Null
  foreach ($w in 'H','C') { [IO.File]::WriteAllText("$($script:Dirs[$w])\scripts\MWTogether.ini", $ini[$w]); Copy-Item "$($script:Dirs[$w])\scripts\MWTogether.log" "$sp\logs11\$Tag-$w.log" -ErrorAction SilentlyContinue }
  if (Test-Path $aside) { if (Test-Path $mwt) { Remove-Item $mwt -Recurse -Force }; Move-Item $aside $mwt }
}


