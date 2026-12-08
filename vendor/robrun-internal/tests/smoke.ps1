$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$exe = Join-Path $root 'dist\RR-Injector.exe'
$dll = Join-Path $root 'dist\RobRunInternal.dll'
function Expect-Exit([int]$expected, [string[]]$arguments) {
    & $exe @arguments
    if ($LASTEXITCODE -ne $expected) {
        throw "Expected exit $expected, received $LASTEXITCODE"
    }
}
Expect-Exit 0 @('--help')
# Explicit paths, default DLL path from a different working directory, invalid PE.
Push-Location $PSScriptRoot
try {
    Expect-Exit 0 @('--check')
    Expect-Exit 0 @('--check', $dll)
    Expect-Exit 2 @('--check', $PSCommandPath)
    Expect-Exit 1 @('--check', (Join-Path $PSScriptRoot 'missing-test-input.dll'))
    Expect-Exit 1 @('--check', $dll, 'unexpected-argument')
    # A known-absent name guarantees this cannot reach the driver.
    Expect-Exit 3 @($dll, ('RR-absent-smoke-' + [guid]::NewGuid().ToString() + '.exe'))
} finally {
    Pop-Location
}
& (Join-Path $root 'dist\load-smoke.exe') $dll
if ($LASTEXITCODE -ne 0) { throw "DLL load smoke failed: $LASTEXITCODE" }
Write-Output 'SMOKE_OK'
