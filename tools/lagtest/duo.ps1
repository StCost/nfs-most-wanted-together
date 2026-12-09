# two game instances on this laptop: H = D:\Games\MWT-release-test (host), C = D:\Games\MWT-test-2 (client)
$script:Dirs = @{ H = 'D:\Games\MWT-release-test'; C = 'D:\Games\MWT-test-2' }
$script:Procs = @{}
Add-Type @'
using System; using System.Runtime.InteropServices;
public class DW { [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h); [DllImport("user32.dll")] public static extern void keybd_event(byte k, byte s, uint f, UIntPtr e); [DllImport("user32.dll")] public static extern uint MapVirtualKey(uint c, uint t); }
'@
function Log-Of([string]$w) { $p = "$($script:Dirs[$w])\scripts\MWTogether.log"; try { $fs=[IO.File]::Open($p,'Open','Read','ReadWrite'); $sr=New-Object IO.StreamReader($fs); $x=$sr.ReadToEnd(); $sr.Close(); $x } catch { '' } }
function Cmd([string]$w, [string]$c) { Set-Content "$($script:Dirs[$w])\scripts\MWTogether.cmd" $c -Encoding ASCII; Start-Sleep -Milliseconds 900 }
function Wait-Log([string]$w, [string]$pat, [int]$sec, [int]$from = 0) { $d=(Get-Date).AddSeconds($sec); do { Start-Sleep 1; $t = Log-Of $w; if ($t.Length -lt $from) { $from = 0 } } until ((Get-Date) -gt $d -or $t.Substring($from) -match $pat); return ($t.Substring($from) -match $pat) }
function Start-One([string]$w) { $exe = if ($w -eq 'C') { 'speed2.exe' } else { 'speed.exe' }; $p = Start-Process -FilePath "$($script:Dirs[$w])\$exe" -WorkingDirectory $script:Dirs[$w] -PassThru; $script:Procs[$w] = $p.Id; $p.Id }
function Proc-Of([string]$w) { $id = $script:Procs[$w]; if ($id) { Get-Process -Id $id -ErrorAction SilentlyContinue } }
function Focus([string]$w) { $p = Proc-Of $w; if ($p) { [DW]::keybd_event(0x12,0,0,[UIntPtr]::Zero); [DW]::keybd_event(0x12,0,2,[UIntPtr]::Zero); [DW]::SetForegroundWindow($p.MainWindowHandle) | Out-Null; Start-Sleep -Milliseconds 300 } }
function Hold-Key([string]$w, [int]$vk, [int]$ms) { Focus $w; $sc=[byte][DW]::MapVirtualKey($vk,0); $ext = if ($vk -ge 0x25 -and $vk -le 0x28) {1} else {0}; [DW]::keybd_event([byte]$vk,$sc,$ext,[UIntPtr]::Zero); Start-Sleep -Milliseconds $ms; [DW]::keybd_event([byte]$vk,$sc,2 -bor $ext,[UIntPtr]::Zero) }
function Shot([string]$w, [string]$name) { $sp=$PSScriptRoot; Cmd $w "shot+ $sp\$name.bmp"; Start-Sleep 3; Add-Type -AssemblyName System.Drawing; if (Test-Path "$sp\$name.bmp") { $i=[Drawing.Image]::FromFile("$sp\$name.bmp"); $i.Save("$sp\$name.png",[Drawing.Imaging.ImageFormat]::Png); $i.Dispose(); Remove-Item "$sp\$name.bmp" } }
function Lines([string]$w, [string]$pat, [int]$last = 12) { (Log-Of $w) -split "`r?`n" | Where-Object { $_ -match $pat } | Select-Object -Last $last }
function Close-All { foreach ($w in @($script:Procs.Keys)) { $p = Get-Process -Id $script:Procs[$w] -ErrorAction SilentlyContinue; if ($p) { $p.CloseMainWindow() | Out-Null } }; Start-Sleep 4; foreach ($w in @($script:Procs.Keys)) { Stop-Process -Id $script:Procs[$w] -Force -ErrorAction SilentlyContinue }; 'closed' }
function Boot-One([string]$w) {
  Remove-Item "$($script:Dirs[$w])\scripts\MWTogether.log" -ErrorAction SilentlyContinue
  Start-One $w | Out-Null
  $d = (Get-Date).AddSeconds(150)
  do { Start-Sleep 2; $t = Log-Of $w
       # no key presses: StartInBackground confirms the load screen itself (an Alt tap from Focus opened the window menu and froze the game)
       if ($t -match 'FE screens: \[MainMenu' -and $t -notmatch "Command 'freeroam'") { Cmd $w 'freeroam' }
  } until ($t -match 'state 5 -> 6' -or (Get-Date) -gt $d)
  return ($t -match 'state 5 -> 6')
}


