param(
    [Parameter(Mandatory=$true)][string]$OutputDirectory,
    [string]$HostSourcePath,
    [int]$InspectionSeconds = 0,
    [switch]$Settings,
    [ValidateSet('login', 'settings', 'text', 'trust', 'write-failure', 'callbacks', 'soak-login', 'soak-settings', 'resource-probe')][string]$Mode = 'login',
    [ValidateRange(4, 50)][int]$Cycles = 12
)
$ErrorActionPreference = 'Stop'
$repository = Split-Path $PSScriptRoot -Parent
$output = [IO.Path]::GetFullPath($OutputDirectory)
if (!$HostSourcePath) { $HostSourcePath = Join-Path $repository '2_src_port/menu_webview.cpp' }
$hostSource = [IO.Path]::GetFullPath($HostSourcePath).Replace('\', '/')
New-Item -ItemType Directory -Force -Path $output | Out-Null
Push-Location (Join-Path $repository '2_src_port')
try {
    # The UI-only harness runs as the current user. Production's privileged
    # application manifest is unrelated to these browser lifecycle checks.
    Get-Content app.rc | Where-Object { $_ -notmatch '1\s+24\s+"app.manifest"' } |
        Set-Content "$output\harness.rc" -Encoding ascii
    & rc /nologo /i . "/fo$output\app.res" "$output\harness.rc"
    if ($LASTEXITCODE) { throw "Resources failed with $LASTEXITCODE" }
    & cl /nologo /W3 /MT /D_CRT_SECURE_NO_WARNINGS /c config_table.c "/Fo:$output\config_table.obj"
    if ($LASTEXITCODE) { throw "Config table compile failed with $LASTEXITCODE" }
    & cl /nologo /W3 /MT /D_CRT_SECURE_NO_WARNINGS /c menu_message_signing.c "/Fo:$output\signing.obj"
    if ($LASTEXITCODE) { throw "Signing compile failed with $LASTEXITCODE" }
    (Get-Content "$PSScriptRoot\menu_startup_harness.cpp" -Raw).Replace(
        '../2_src_port/menu_webview.cpp', $hostSource) |
        Set-Content "$output\harness.cpp" -Encoding utf8
    $testDefinitions = @()
    if ($Mode -eq 'callbacks') { $testDefinitions += '/DNEXUS_TEST_DELAY_ENVIRONMENT' }
    & cl /nologo /W3 /MT /EHsc /D_CRT_SECURE_NO_WARNINGS @testDefinitions /I . /I $PSScriptRoot /I WebView2SDK/include `
        "$output\harness.cpp" "/Fo:$output\harness.obj" "/Fe:$output\menu_startup_harness.exe" `
        "$output\config_table.obj" "$output\signing.obj" "$output\app.res" /link `
        /LIBPATH:WebView2SDK/lib/x64 user32.lib gdi32.lib comctl32.lib ole32.lib oleaut32.lib
    if ($LASTEXITCODE) { throw "Harness build failed with $LASTEXITCODE" }
    Copy-Item WebView2Loader.dll $output -Force
} finally {
    Pop-Location
}
if ($Settings) { $Mode = 'settings' }
& "$output\menu_startup_harness.exe" $output $InspectionSeconds $Mode $Cycles 2>&1 | Tee-Object -FilePath "$output\results.log"
exit $LASTEXITCODE
