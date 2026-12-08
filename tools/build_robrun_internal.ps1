param([string]$Source = "")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
if (-not $Source) { $Source = Join-Path $root "vendor\robrun-internal" }
$build = Join-Path $Source "build.bat"
if (-not (Test-Path $build)) { throw "missing $build" }
Push-Location $Source
try {
  & cmd.exe /c "build.bat"
  if ($LASTEXITCODE -ne 0) { throw "vendor build failed: $LASTEXITCODE" }
} finally { Pop-Location }
$dist = Join-Path $Source "dist"
$dest = Join-Path $root "1_run"
New-Item -ItemType Directory -Force -Path $dest | Out-Null
foreach ($name in @("RobRunInternal.dll","RR-Injector.exe","Driver.sys")) {
  $src = Join-Path $dist $name
  if (-not (Test-Path $src)) { throw "missing build output $src" }
  Copy-Item $src $dest -Force
  $hash = (Get-FileHash (Join-Path $dest $name) -Algorithm SHA256).Hash
  Write-Host "$name -> 1_run  SHA256=$hash"
}
Write-Host "OK: vendor internal runtime copied to 1_run"
