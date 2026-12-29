# One copy, on a saved career that is stuck (all the rival's races complete, rival not beaten):
# the mod must reopen them. A copy of the profile is used; the real Documents folder is put back.
#   powershell -File tools\boss-stuck-check.ps1 -Profile D:\Games\save-grikus-20261229 -Alias StGrikus [-Asi ..] [-Name before]
# Result: PASS / FAIL, log in build\boss-stuck\<Name>.log
param(
    [Parameter(Mandatory)][string]$Profile,     # a folder holding <Alias>\<Alias>
    [Parameter(Mandatory)][string]$Alias,
    [string]$Asi = 'build\MWTogether.asi',
    [string]$Name = 'after',
    [string]$H = 'D:\Games\MWT-release-test'
)
if (Get-Process speed, speed2 -ErrorAction SilentlyContinue) { 'a game is already running - not started'; exit 2 }
. "$PSScriptRoot\ingame.ps1"
$root = Split-Path $PSScriptRoot
$asiPath = (Resolve-Path (Join-Path $root $Asi) -ErrorAction Stop).Path
$out = "$root\build\boss-stuck"; New-Item -ItemType Directory -Force $out | Out-Null
$ini = "$H\scripts\MWTogether.ini"
$docs = [Environment]::GetFolderPath('MyDocuments')
$real = "$docs\NFS Most Wanted"; $keep = "$docs\NFS Most Wanted.real-stuck"
if (Test-Path $keep) { "a kept profile is already there: $keep"; exit 2 }
$iniWas = [IO.File]::ReadAllBytes($ini)
Rename-Item $real $keep -ErrorAction Stop
$verdict = 'FAIL'
try {
    Copy-Item $Profile $real -Recurse
    Add-Type -Name Ini -Namespace Mwt -MemberDefinition '[DllImport("kernel32.dll", CharSet=CharSet.Ansi)] public static extern bool WritePrivateProfileString(string s, string k, string v, string f);'
    [Mwt.Ini]::WritePrivateProfileString('Start', 'LastProfile', $Alias, $ini) | Out-Null
    Copy-Item $asiPath "$H\scripts\MWTogether.asi" -Force
    Initialize-MwtInGame -Game $H
    "in world: " + (Start-MwtGame)
    Start-Sleep 10
    Send-MwtCmd 'rivalgate' | Out-Null; Send-MwtCmd 'icons' | Out-Null
    Start-Sleep 25
    Send-MwtCmd 'rivalgate auto' | Out-Null; Start-Sleep 2
    $log = @(Get-Content "$H\scripts\MWTogether.log")
    $gates = @($log | Select-String "Command 'rivalgate")
    $gates | ForEach-Object Line
    $log | Select-String 'Rival: |CRASH|fault' | ForEach-Object Line
    if ($gates.Count -and $gates[-1].Line -match 'race\(s\), open 1') { $verdict = 'PASS' }
}
catch { "stopped: $_" }
finally {
    Stop-MwtGame
    Copy-Item "$H\scripts\MWTogether.log" "$out\$Name.log" -Force -ErrorAction SilentlyContinue
    [IO.File]::WriteAllBytes($ini, $iniWas)
    Remove-Item $real -Recurse -Force -ErrorAction SilentlyContinue
    if (-not (Test-Path $real)) { Rename-Item $keep $real } else { "PROFILE NOT RESTORED: $keep" }
}
"$Name`: $verdict"
if ($verdict -ne 'PASS') { exit 1 }
