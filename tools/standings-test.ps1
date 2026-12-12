# Two-copy test on one PC: the race standings list with more than 4 racers. Starts an event from the host,
# both cars drive (autopilot), and every few seconds it reads each racer's place and point total (the speed
# trap sum, GRacerInfo +0x120) from both games' memory and takes a screenshot of both.
# The rows past the 4th must switch between the name and the value like the game's own rows (dev builds log
# every switch: "Race: standings - row N shows ...").
#
#   tools\standings-test.ps1 -Asi build\MWTogether.asi -Tag S1                  # speed trap 13.5.1
#   tools\standings-test.ps1 -Asi build\MWTogether.asi -Tag C1 -Event 15.1.1    # circuit
#
# Refuses to start while a speed.exe / speed2.exe is running. Copies -Asi into both games, starts host
# (speed.exe) and client (speed2.exe) in the background, and closes both by PID at the end. Logs, the
# memory readings (<Tag>_racers.txt) and screenshots go to -Out as <Tag>_*.
param(
    [string]$Tag = 'S',
    [Parameter(Mandatory)][string]$Asi,
    [string]$HostGame = 'D:\Games\MWT-release-test',
    [string]$ClientGame = 'D:\Games\MWT-test-2',
    [string]$Out = (Join-Path $env:TEMP 'mwt-standings'),
    [string]$Event = '13.5.1',
    [int]$Rounds = 10,
    [int]$FirstWaitSec = 25
)
[Threading.Thread]::CurrentThread.CurrentCulture = [Globalization.CultureInfo]::InvariantCulture
if (-not (Test-Path $Asi)) { "no such file: $Asi"; exit 1 }
if (Get-Process speed, speed2 -ErrorAction SilentlyContinue) { 'a game is already running - not started'; exit 2 }
. (Join-Path $PSScriptRoot 'ingame.ps1')
Add-Type @'
using System; using System.Runtime.InteropServices; using System.Text;
public class MwtPeek {
    [DllImport("kernel32")] static extern IntPtr OpenProcess(int a, bool i, int id);
    [DllImport("kernel32")] static extern bool ReadProcessMemory(IntPtr h, IntPtr a, byte[] b, int n, out int r);
    [DllImport("kernel32")] static extern bool CloseHandle(IntPtr h);
    static byte[] Rd(IntPtr h, long a, int n) { var b = new byte[n]; int r; return ReadProcessMemory(h, (IntPtr)a, b, n, out r) && r == n ? b : null; }
    // every racer of the race (GRaceStatus *0x91E000: count +0x1958, GRacerInfo 0x194 each from +0x18)
    public static string Racers(int pid) {
        IntPtr h = OpenProcess(0x0410, false, pid); if (h == IntPtr.Zero) return "no access";
        try {
            var p = Rd(h, 0x91E000, 4); if (p == null) return "no read";
            long rs = BitConverter.ToUInt32(p, 0); if (rs == 0) return "no race";
            var c = Rd(h, rs + 0x1958, 4); int n = c == null ? 0 : BitConverter.ToInt32(c, 0);
            var sb = new StringBuilder(); sb.Append(n + " racers:");
            for (int i = 0; i < n && i < 16; ++i) {
                var ri = Rd(h, rs + 0x18 + i * 0x194, 0x194); if (ri == null) break;
                var nm = Rd(h, BitConverter.ToUInt32(ri, 8), 24); string name = "?";
                if (nm != null) { int z = Array.IndexOf(nm, (byte)0); name = Encoding.ASCII.GetString(nm, 0, z < 0 ? 24 : z); }
                sb.AppendFormat(" [{0} place {1} {2:F0}% traps {3} points {4:F1}]", name, BitConverter.ToInt32(ri, 0x10), BitConverter.ToSingle(ri, 0x18),
                                BitConverter.ToInt32(ri, 0x74), BitConverter.ToSingle(ri, 0x120));
            }
            return sb.ToString();
        } finally { CloseHandle(h); }
    }
}
'@
$H = $HostGame; $A = $ClientGame; $o = $Out
New-Item -ItemType Directory -Force $o | Out-Null
foreach ($g in $H, $A) { Copy-Item $Asi "$g\scripts\MWTogether.asi" -Force -ErrorAction Stop; Remove-Item "$g\scripts\MWTogether.log","$g\scripts\MWTogether.cmd" -Force -ErrorAction SilentlyContinue }
$ph = Start-Process "$H\speed.exe" -WorkingDirectory $H -PassThru; Start-Sleep 5
$pa = Start-Process "$A\speed2.exe" -WorkingDirectory $A -PassThru
"[$Tag] asi $Asi - PIDs $($ph.Id) $($pa.Id)"
function On($g) { Initialize-MwtInGame -Game $g }
function Shot($g, $n) { On $g; Send-MwtCmd "shot+ $o\${Tag}_$n.bmp" | Out-Null }
$readings = "$o\${Tag}_racers.txt"; Remove-Item $readings -ErrorAction SilentlyContinue
try {
    On $H; Start-MwtGame -KeepRunning | Out-Null; On $A; Start-MwtGame -KeepRunning | Out-Null; "both in world"
    On $H; "host sees client car: " + (Wait-MwtLog 'Ghost acquired' 120)
    Start-Sleep 5
    On $H; Send-MwtCmd "event $Event" | Out-Null
    "host start: " + (Wait-MwtLog 'Start: go \(' 180); On $A; "client start: " + (Wait-MwtLog 'Start: go \(' 60)
    On $H; Send-MwtCmd 'autopilot' | Out-Null; On $A; Send-MwtCmd 'autopilot' | Out-Null
    Start-Sleep $FirstWaitSec
    for ($i = 1; $i -le $Rounds; ++$i) {
        if ($ph.HasExited -or $pa.HasExited) { "a game closed (host $($ph.HasExited), client $($pa.HasExited))"; break }
        $line = "{0:HH:mm:ss.fff} #{1}`r`n  host   {2}`r`n  client {3}" -f (Get-Date), $i, [MwtPeek]::Racers($ph.Id), [MwtPeek]::Racers($pa.Id)
        Add-Content $readings $line; $line
        Shot $H "host_$i"; Shot $A "client_$i"
        Start-Sleep -Milliseconds (1700 + 400 * ($i % 3))   # (not in step with the rows' switch)
    }
    foreach ($g in $H, $A) {
        "--- " + $(if ($g -eq $H) { 'host' } else { 'client' }) + " log:"
        Get-Content "$g\scripts\MWTogether.log" | Select-String -Pattern 'Race: standings|CRASH|exception' | ForEach-Object { $_.Line } | Select -Last 40
    }
} catch { "ERR $_" }
finally {
    foreach ($p in $ph, $pa) { taskkill /PID $p.Id /T /F 2>$null | Out-Null }
    foreach ($p in $ph, $pa) { try { Wait-Process -Id $p.Id -Timeout 20 -ErrorAction Stop } catch {} }
    Copy-Item "$H\scripts\MWTogether.log" "$o\${Tag}_host.log" -Force; Copy-Item "$A\scripts\MWTogether.log" "$o\${Tag}_client.log" -Force
    Add-Type -AssemblyName System.Drawing
    Get-ChildItem $o -Filter "${Tag}_*.bmp" | ForEach-Object { $b = [Drawing.Image]::FromFile($_.FullName); $b.Save(($_.FullName -replace '\.bmp$', '.png'), [Drawing.Imaging.ImageFormat]::Png); $b.Dispose(); Remove-Item $_.FullName }
}
