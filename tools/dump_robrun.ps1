<#
.SYNOPSIS
  Capture a dated Il2CppDumper output for ROB RUN before/after each patch.

.DESCRIPTION
  Finds the game install, GameAssembly.dll and global-metadata.dat, then runs
  Il2CppDumper into dumps/YYYY-MM-DD_<timestamp>/ so script.json is never
  overwritten. The folder also records build hashes for the RVA migration tool.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools/dump_robrun.ps1 -Dumper C:\Tools\Il2CppDumper\Il2CppDumper.exe
#>
param(
  [string]$GameDir = "",
  [string]$Dumper = "",
  [string]$OutRoot = "",
  [string]$ExeName = "GameAssembly.dll"
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
if (-not $OutRoot) { $OutRoot = Join-Path $root "dumps" }

function Find-GameDir {
  $candidates = @()
  $steam = (Get-ItemProperty -Path "HKCU:\Software\Valve\Steam" -ErrorAction SilentlyContinue).SteamPath
  if ($steam) {
    $candidates += (Join-Path $steam "steamapps\common\Rob Run")
    $candidates += (Join-Path $steam "steamapps\common\ROB RUN")
    $folders = Join-Path $steam "steamapps\libraryfolders.vdf"
    if (Test-Path $folders) {
      foreach ($m in Select-String -Path $folders -Pattern '"path"\s+"([^"]+)"' -AllMatches) {
        foreach ($hit in $m.Matches) {
          $lib = $hit.Groups[1].Value -replace '\\\\', '\'
          $candidates += (Join-Path $lib "steamapps\common\Rob Run")
          $candidates += (Join-Path $lib "steamapps\common\ROB RUN")
        }
      }
    }
  }
  foreach ($p in $candidates) {
    if ($p -and (Test-Path (Join-Path $p "ROB RUN.exe"))) { return $p }
    if ($p -and (Test-Path (Join-Path $p "ROB RUN\ROB RUN.exe"))) { return (Join-Path $p "ROB RUN") }
  }
  return $null
}

if (-not $GameDir) { $GameDir = Find-GameDir }
if (-not $GameDir -or -not (Test-Path $GameDir)) {
  throw "Game directory not found. Pass -GameDir 'C:\...\steamapps\common\Rob Run'."
}

$assembly = Join-Path $GameDir $ExeName
if (-not (Test-Path $assembly)) { throw "Missing $assembly" }

$metadata = Get-ChildItem -Path $GameDir -Recurse -Filter global-metadata.dat -ErrorAction SilentlyContinue |
  Select-Object -First 1
if (-not $metadata) { throw "global-metadata.dat not found under $GameDir" }

if (-not $Dumper) {
  $guess = @(
    "C:\Tools\Il2CppDumper\Il2CppDumper.exe",
    (Join-Path $root "tools\Il2CppDumper\Il2CppDumper.exe"),
    (Join-Path $root "Il2CppDumper\Il2CppDumper.exe")
  ) | Where-Object { Test-Path $_ } | Select-Object -First 1
  if ($guess) { $Dumper = $guess }
}
if (-not $Dumper -or -not (Test-Path $Dumper)) {
  throw "Il2CppDumper.exe not found. Pass -Dumper <path>."
}

$stamp = Get-Date -Format "yyyy-MM-dd_HHmmss"
$out = Join-Path $OutRoot $stamp
New-Item -ItemType Directory -Path $out -Force | Out-Null

$info = [ordered]@{
  captured_at = (Get-Date).ToString("o")
  game_dir    = $GameDir
  assembly    = $assembly
  metadata    = $metadata.FullName
  dumper      = (Resolve-Path $Dumper).Path
  sha256      = [ordered]@{
    GameAssembly_dll   = (Get-FileHash $assembly -Algorithm SHA256).Hash
    global_metadata_dat = (Get-FileHash $metadata.FullName -Algorithm SHA256).Hash
  }
  sizes       = [ordered]@{
    GameAssembly_dll    = (Get-Item $assembly).Length
    global_metadata_dat = (Get-Item $metadata.FullName).Length
  }
}
$info | ConvertTo-Json -Depth 4 | Set-Content -Path (Join-Path $out "build.json") -Encoding UTF8

Write-Host "Dumping $assembly"
& $Dumper $assembly $metadata.FullName $out
if ($LASTEXITCODE -ne 0) { throw "Il2CppDumper failed with exit code $LASTEXITCODE" }

$script = Join-Path $out "script.json"
if (-not (Test-Path $script)) { throw "Dumper completed but script.json is missing in $out" }
Write-Host "OK: $script"
Write-Host "Keep this folder. Use it as --old or --new for tools/migrate_rvas.py."
