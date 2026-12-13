# check_strings.ps1 - per-build string-clean gate.
# Fails the build if the shipped image contains any known anti-cheat token as
# ASCII or UTF-16LE. Extend -Tokens for new signatures.
param(
    [Parameter(Mandatory=$true)][string]$Exe,
    [string[]]$Tokens
)
$ErrorActionPreference='Stop'
if (!(Test-Path -LiteralPath $Exe)) { Write-Error "missing $Exe"; exit 1 }
$bytes=[IO.File]::ReadAllBytes($Exe)
$latin=[Text.Encoding]::GetEncoding(28591)
$ascii=$latin.GetString($bytes)
$uni=[Text.Encoding]::Unicode.GetString($bytes)
$default=@('ThrottleStop','RTCore64','WDTKernel','gdrv64','dbutil_2_3','iqvw64e','PiDDB','BYOVD','kdmapper','C:\Nexus','RobRunPort','NxPort','WmPort')
if (-not $Tokens -or $Tokens.Count -eq 0) { $Tokens=$default }
$bad=@()
foreach($t in $Tokens){
    if ($ascii.IndexOf($t,[StringComparison]::Ordinal) -ge 0) { $bad += "$t(ascii)" }
    elseif ($uni.IndexOf($t,[StringComparison]::Ordinal) -ge 0) { $bad += "$t(utf16)" }
}
if ($bad.Count -gt 0) {
    Write-Host ("STRINGS FAIL {0}: {1}" -f $Exe, ($bad -join ', '))
    exit 1
}
Write-Host ("strings OK {0}: {1} token(s) absent" -f $Exe, $Tokens.Count)
