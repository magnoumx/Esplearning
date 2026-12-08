$ErrorActionPreference = 'Continue'
$out = "$env:LOCALAPPDATA\Temp\nx_live_stacks.txt"
"=== LIVE STACKS $((Get-Date).ToString('HH:mm:ss')) ===" | Out-File $out -Encoding utf8

# overlay: staged under %TEMP%\nx*
Get-CimInstance Win32_Process |
  Where-Object { $_.ExecutablePath -like "*\Temp\nx*" } |
  ForEach-Object {
    "---- OVERLAY $($_.ProcessId) $($_.Name) started $($_.CreationDate)" | Out-File $out -Append -Encoding utf8
    & "C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe" -p $_.ProcessId -c "~*k; qd" 2>&1 | Out-File $out -Append -Encoding utf8
  }

Get-CimInstance Win32_Process -Filter "Name='Nexus.exe'" |
  ForEach-Object {
    "---- LOADER $($_.ProcessId)" | Out-File $out -Append -Encoding utf8
    & "C:\Program Files (x86)\Windows Kits\10\Debuggers\x64\cdb.exe" -p $_.ProcessId -c "~*k; qd" 2>&1 | Out-File $out -Append -Encoding utf8
  }
"done" | Out-File $out -Append -Encoding utf8
