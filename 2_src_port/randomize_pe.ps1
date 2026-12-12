# randomize_pe.ps1 - per-build PE identity randomization.
# Patches the PE TimeDateStamp and appends a random-length tail so the exact
# public build hash never recurs. Appended bytes are after the last section and
# are ignored by the image loader.
param([Parameter(Mandatory=$true)][string]$Exe)
$ErrorActionPreference='Stop'
if (!(Test-Path -LiteralPath $Exe)) { Write-Error "missing $Exe"; exit 1 }
$b=[IO.File]::ReadAllBytes($Exe)
if ($b.Length -lt 0x40 -or $b[0] -ne 0x4D -or $b[1] -ne 0x5A) { Write-Error 'not a PE'; exit 1 }
$e=[BitConverter]::ToInt32($b,0x3C)
if ($e -lt 0x40 -or ($e+0x18) -gt $b.Length) { Write-Error 'bad e_lfanew'; exit 1 }
$rng=[Random]::new()
$hi=[uint32]$rng.Next(0,65536)
$lo=[uint32]$rng.Next(0,65536)
$ts=[uint32](($hi * 65536) + $lo)
$tb=[BitConverter]::GetBytes($ts)
for($i=0;$i -lt 4;$i++){ $b[$e+8+$i]=$tb[$i] }
$n=$rng.Next(0,3072)
$out=New-Object 'byte[]' ($b.Length+$n)
[Array]::Copy($b,$out,$b.Length)
for($i=0;$i -lt $n;$i++){ $out[$b.Length+$i]=[byte]$rng.Next(0,256) }
[IO.File]::WriteAllBytes($Exe,$out)
"randomized {0}: ts=0x{1:X8} pad={2}" -f $Exe,$ts,$n
