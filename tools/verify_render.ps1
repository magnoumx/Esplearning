# verify_render.ps1 - renderer regression gate.
#
# Runs every scenario in 2_src_port\render_digests.txt through scene_test.exe and
# compares the draw-command digest with the recorded value. The digest hashes
# every primitive the renderer issues, in order, so a mismatch means the image
# changed - not that a timing moved.
#
#   powershell -File tools/verify_render.ps1
#   powershell -File tools/verify_render.ps1 -Update    # accept new output
#
# Exit code 0 when every case matches, 1 otherwise. The build calls this.

param(
    [switch]$Update
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$port = Join-Path $root '2_src_port'
$exe  = Join-Path $port 'scene_test.exe'
$tbl  = Join-Path $port 'render_digests.txt'

if (-not (Test-Path $exe)) {
    throw "scene_test.exe missing. Run 2_src_port\build_scene_test.bat first."
}
if (-not (Test-Path $tbl)) {
    throw "render_digests.txt missing at $tbl"
}

$rows = Get-Content $tbl | Where-Object { $_ -and -not $_.StartsWith('#') }

$fail = 0
$out  = @()
$n    = 0
foreach ($row in $rows) {
    $f = $row.Split(',')
    if ($f.Count -ne 4) { Write-Host "malformed row: $row"; $fail++; continue }
    $comp, $scene, $wantDigest, $wantCmds = $f
    $n++

    $lines = & $exe "--scene=$scene" '--ticks=10' "--only=$comp" '--digest' 2>&1
    $digest = ($lines | Select-String '^digest=').Line
    if (-not $digest) { Write-Host ("{0,-9} {1,-9} NO OUTPUT" -f $comp, $scene); $fail++; continue }

    if ($digest -match '^digest=0x([0-9a-f]+) commands=(\d+)') {
        $gotDigest = $Matches[1]
        $gotCmds   = $Matches[2]
    } else {
        Write-Host ("{0,-9} {1,-9} UNPARSED: {2}" -f $comp, $scene, $digest); $fail++; continue
    }

    $ok = ($gotDigest -eq $wantDigest) -and ($gotCmds -eq $wantCmds)
    if (-not $ok) { $fail++ }
    $status = if ($ok) { 'PASS' } else { 'FAIL' }
    Write-Host ("{0,-9} {1,-9} {2}  {3} cmds={4}{5}" -f `
        $comp, $scene, $status, $gotDigest, $gotCmds,
        $(if ($ok) { '' } else { "  expected $wantDigest cmds=$wantCmds" }))

    $out += "$comp,$scene,$gotDigest,$gotCmds"
}

# The two arithmetic suites are part of the same gate: projection equivalence
# and the time windows. They print RESULT OK / FAIL, so one command covers all
# three checks the renderer and the reader depend on.
foreach ($suite in @('--proj-test', '--proj-suite', '--pose-test', '--frame-test', '--motion-suite', '--ui-test')) {
    $lines = & $exe $suite 2>&1
    $verdict = ($lines | Select-String '^RESULT ').Line
    $ok = $verdict -match 'RESULT OK'
    if (-not $ok) { $fail++ }
    Write-Host ("{0,-9} {1,-9} {2}" -f 'suite', $suite.TrimStart('-'), $(if ($ok) { 'PASS' } else { "FAIL $verdict" }))
}


# ---- visual golden images -------------------------------------------------
# The digest proves the command stream; this proves the rasterised result.
# Each case renders one frame offscreen and is compared byte-for-byte with the
# approved PNG. Regenerate with -Update after an intended visual change.
$goldenDir = Join-Path $root 'docs\QA\VISUAL_BASELINES'
$goldenTbl = Join-Path $goldenDir 'golden.sha256'
if (Test-Path $goldenTbl) {
    $tmp = Join-Path $env:TEMP ('nexus_golden_' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $tmp | Out-Null
    $cases = @(
        @('all','crowd'), @('boxes','crowd'), @('skeleton','crowd'), @('labels','crowd'),
        @('head','crowd'), @('oof','crowd'), @('radar','crowd'), @('loot','world'),
        @('world','world'), @('vehicles','vehicles')
    )
    foreach ($c in $cases) {
        & $exe "--scene=$($c[1])" '--ticks=1' "--only=$($c[0])" '--digest' "--png=$tmp" 2>&1 | Out-Null
    }
    $goldenFail = 0
    $expected = @{}
    Get-Content $goldenTbl | ForEach-Object {
        if ($_ -match '^([0-9a-f]{64})\s+(.+)$') { $expected[$Matches[2]] = $Matches[1] }
    }
    $newLines = @()
    foreach ($name in ($expected.Keys | Sort-Object)) {
        $file = Join-Path $tmp $name
        if (-not (Test-Path $file)) { Write-Host ("golden   {0,-22} MISSING" -f $name); $goldenFail++; continue }
        $h = (Get-FileHash -Algorithm SHA256 -Path $file).Hash.ToLower()
        $ok = ($h -eq $expected[$name])
        if (-not $ok) { $goldenFail++ }
        Write-Host ("golden   {0,-22} {1}  {2}" -f $name, $(if ($ok) { 'PASS' } else { 'FAIL' }), $h.Substring(0,12))
        $newLines += "$h  $name"
    }
    if ($Update) {
        Set-Content -Path $goldenTbl -Value $newLines -Encoding ascii
        Copy-Item (Join-Path $tmp '*.png') (Join-Path $goldenDir 'current') -Force
        Write-Host "updated $goldenTbl and current/ images"
    } else {
        if ($goldenFail -gt 0) { $fail += $goldenFail }
        Write-Host ("golden: {0} mismatches" -f $goldenFail)
    }
    Remove-Item -Recurse -Force $tmp
}

if ($Update) {
    $header = @(
        '# Renderer regression table.',
        '# component,scene,digest,commands',
        '#',
        '# The digest is a hash over every draw primitive the renderer issues, in order.',
        '# An identical table means the renderer produces an identical command stream,',
        '# which means an identical image. Regenerate only after an intended change to',
        '# what is drawn:',
        '#     powershell -File tools/verify_render.ps1 -Update'
    )
    Set-Content -Path $tbl -Value ($header + $out) -Encoding utf8
    Write-Host "updated $tbl"
    exit 0
}

Write-Host ""
if ($fail -eq 0) {
    Write-Host "render digest: $n/$n cases match"
    exit 0
}
Write-Host "render digest: $fail of $n cases FAILED"
Write-Host "If the change was intended, accept it with:"
Write-Host "    powershell -File tools/verify_render.ps1 -Update"
exit 1
