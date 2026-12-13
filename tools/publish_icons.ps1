# publish_icons.ps1 - build, sign, upload and verify the Cloudflare icon pack.
#
# Usage:
#   powershell -File tools/publish_icons.ps1 -AdminKey <ADMIN_KEY> [-SigningKey key.pem]
#
# The pack is uploaded to the worker that serves tickets.thenexus.cc. The
# manifest is written only after the zip is stored, so a reader never sees a
# manifest whose archive is missing.

param(
    [Parameter(Mandatory = $true)] [string] $AdminKey,
    [string] $SigningKey = "",
    [string] $Worker = "https://tickets.thenexus.cc",
    [string] $Version = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$out = Join-Path $root "dist\iconpack"
$versionArg = @()
if ($Version) { $versionArg = @("--version", $Version) }
$signArg = @()
if ($SigningKey) { $signArg = @("--key", $SigningKey) }

Write-Host "[1/4] validate"
python (Join-Path $root "tools\validate_icons.py")
if ($LASTEXITCODE -ne 0) { throw "icon validation failed" }

Write-Host "[2/4] build"
python (Join-Path $root "tools\make_icon_pack.py") --out $out @versionArg @signArg
if ($LASTEXITCODE -ne 0) { throw "pack build failed" }

$manifestPath = Get-ChildItem $out -Filter "*.manifest.json" | Sort-Object LastWriteTime -Descending | Select-Object -First 1
$zipPath = Get-ChildItem $out -Filter "*.zip" | Sort-Object LastWriteTime -Descending | Select-Object -First 1
if (-not $manifestPath -or -not $zipPath) { throw "pack outputs missing" }
$manifest = Get-Content $manifestPath.FullName -Raw | ConvertFrom-Json

Write-Host "[3/4] upload"
$uri = "$Worker/api/admin/assets/icons?version=$([uri]::EscapeDataString($manifest.version))&count=$($manifest.count)"
$headers = @{ Authorization = "Bearer $AdminKey" }
Invoke-RestMethod -Uri $uri -Method Post -Headers $headers -InFile $zipPath.FullName -ContentType "application/zip"
if ($LASTEXITCODE -ne 0) { throw "upload failed" }

Write-Host "[4/4] verify"
$live = Invoke-RestMethod -Uri "$Worker/api/assets/icons/manifest" -Method Get
if ($live.sha256 -ne $manifest.sha256) { throw "live manifest sha mismatch" }
$head = Invoke-WebRequest -Uri "$Worker$($manifest.zip)" -Method Head
if ($head.StatusCode -ne 200) { throw "live zip missing" }
Write-Host ("OK sha256={0} size={1} count={2}" -f $manifest.sha256, $manifest.size, $manifest.count)
