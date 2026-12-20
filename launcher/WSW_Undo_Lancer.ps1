<#
  WSW_Undo_Lancer.ps1 - charge wsw_undo.dll dans le jeu deja lance (prototype)
  Lancement :  powershell -ExecutionPolicy Bypass -File .\WSW_Undo_Lancer.ps1
  Le jeu doit etre ouvert. Pour retirer le retour arriere : fermer le jeu.
#>
param([string]$ProcessName = "wswgame")
$ErrorActionPreference = "Stop"

# Le jeu est en 32 bits : on utilise PowerShell 32 bits pour que LoadLibraryA ait la bonne adresse.
if ([IntPtr]::Size -ne 4) {
    $ps32 = Join-Path $env:WINDIR "SysWOW64\WindowsPowerShell\v1.0\powershell.exe"
    Write-Host "Relance en PowerShell 32 bits..."
    & $ps32 -NoProfile -ExecutionPolicy Bypass -File $PSCommandPath -ProcessName $ProcessName
    exit $LASTEXITCODE
}

$dll = Join-Path $PSScriptRoot "wsw_undo.dll"
if (-not (Test-Path -LiteralPath $dll)) { Write-Host "wsw_undo.dll introuvable a cote du script." -ForegroundColor Red; exit 1 }
$dll = (Resolve-Path -LiteralPath $dll).Path

Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class WswInj {
    [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr OpenProcess(uint a, bool i, int pid);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr VirtualAllocEx(IntPtr h, IntPtr a, IntPtr s, uint t, uint p);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern bool WriteProcessMemory(IntPtr h, IntPtr a, byte[] b, IntPtr s, out IntPtr w);
    [DllImport("kernel32.dll", CharSet=CharSet.Ansi, SetLastError=true)] public static extern IntPtr GetModuleHandleA(string n);
    [DllImport("kernel32.dll", CharSet=CharSet.Ansi, SetLastError=true)] public static extern IntPtr GetProcAddress(IntPtr m, string n);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern IntPtr CreateRemoteThread(IntPtr h, IntPtr a, uint s, IntPtr start, IntPtr p, uint f, IntPtr id);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern uint WaitForSingleObject(IntPtr h, uint ms);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern bool GetExitCodeThread(IntPtr h, out uint c);
    [DllImport("kernel32.dll", SetLastError=true)] public static extern bool CloseHandle(IntPtr h);
}
"@

$proc = Get-Process -Name $ProcessName -ErrorAction SilentlyContinue | Select-Object -First 1
if (-not $proc) { Write-Host "Jeu ($ProcessName) non lance." -ForegroundColor Yellow; exit 1 }
Write-Host ("Jeu : {0} (PID {1})" -f $proc.ProcessName, $proc.Id)
if ($proc.Modules | Where-Object { $_.ModuleName -ieq "wsw_undo.dll" }) {
    Write-Host "Le retour arriere est deja charge dans cette partie." -ForegroundColor Yellow; exit 0
}
Write-Host "Ce script va charger wsw_undo.dll dans le jeu (modification en memoire uniquement,"
Write-Host "aucun fichier du jeu n'est modifie ; tout disparait a la fermeture du jeu)."
if ((Read-Host "Tape OUI pour confirmer") -ne "OUI") { Write-Host "Annule."; exit 0 }

$h = [WswInj]::OpenProcess(0x043A, $false, $proc.Id)
if ($h -eq [IntPtr]::Zero) { Write-Host "Ouverture du processus impossible (essaie en administrateur)." -ForegroundColor Red; exit 1 }
$bytes = [Text.Encoding]::Default.GetBytes($dll + [char]0)
$mem = [WswInj]::VirtualAllocEx($h, [IntPtr]::Zero, [IntPtr]$bytes.Length, 0x3000, 0x04)
$w = [IntPtr]::Zero
[void][WswInj]::WriteProcessMemory($h, $mem, $bytes, [IntPtr]$bytes.Length, [ref]$w)
$ll = [WswInj]::GetProcAddress([WswInj]::GetModuleHandleA("kernel32.dll"), "LoadLibraryA")
$t = [WswInj]::CreateRemoteThread($h, [IntPtr]::Zero, 0, $ll, $mem, 0, [IntPtr]::Zero)
if ($t -eq [IntPtr]::Zero) { Write-Host "Echec du chargement (CreateRemoteThread)." -ForegroundColor Red; exit 1 }
[void][WswInj]::WaitForSingleObject($t, 10000)
$code = 0; [void][WswInj]::GetExitCodeThread($t, [ref]$code)
[void][WswInj]::CloseHandle($t); [void][WswInj]::CloseHandle($h)
if ($code -eq 0) { Write-Host "La DLL n'a pas pu etre chargee." -ForegroundColor Red; exit 1 }

Write-Host "DLL chargee. Lecture du journal..."
Start-Sleep -Seconds 3
$log = Join-Path $PSScriptRoot "wsw_undo.log"
if (Test-Path -LiteralPath $log) { Get-Content -LiteralPath $log -Tail 6 }
Write-Host ""
Write-Host "Dans le jeu : touche U = retour arriere." -ForegroundColor Green
