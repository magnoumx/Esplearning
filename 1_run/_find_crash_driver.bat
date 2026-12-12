@echo off
cd /d C:\podkladka\podkladka\1_run

echo === Finding the crashing driver ===

rem Get the latest minidump
for /f "tokens=*" %%F in ('dir /b /od C:\Windows\Minidump\*.dmp 2^>nul') do set LATEST=%%F
echo Latest dump: %LATEST%

rem Copy the dump to a readable location
copy "C:\Windows\Minidump\%LATEST%" "C:\podkladka\podkladka\1_run\_latest_crash.dmp" /Y >nul 2>&1

rem Use PowerShell to analyze it
powershell -Command "& {
    $dump = [System.IO.File]::ReadAllBytes('C:\podkladka\podkladka\1_run\_latest_crash.dmp')
    $dumpSize = $dump.Length
    'Dump size: ' + $dumpSize + ' bytes'
    
    # Minidump header: signature MDMP at offset 0
    $sig = [System.Text.Encoding]::ASCII.GetString($dump, 0, 4)
    'Signature: ' + $sig
    
    # Stream count at offset 8
    $streamCount = [BitConverter]::ToUInt32($dump, 8)
    'Streams: ' + $streamCount
    
    # Find the exception stream (type 6) and system info stream (type 7)
    $streamDirRva = [BitConverter]::ToUInt32($dump, 12)
    
    for ($i = 0; $i -lt $streamCount; $i++) {
        $off = $streamDirRva + ($i * 12)
        $type = [BitConverter]::ToUInt32($dump, $off)
        $size = [BitConverter]::ToUInt32($dump, $off + 4)
        $rva = [BitConverter]::ToUInt32($dump, $off + 8)
        
        if ($type -eq 6) {
            # Exception stream
            'Exception stream at RVA ' + $rva
            $threadId = [BitConverter]::ToUInt32($dump, $rva)
            $excCode = [BitConverter]::ToUInt32($dump, $rva + 8)
            $excAddr = [BitConverter]::ToUInt64($dump, $rva + 24)
            'Thread ID: ' + $threadId
            'Exception code: 0x' + $excCode.ToString('X8')
            'Exception address: 0x' + $excAddr.ToString('X16')
        }
        
        if ($type -eq 4) {
            # Module list stream
            $modCount = [BitConverter]::ToUInt32($dump, $rva)
            'Module count: ' + $modCount
            
            # Find which module contains the exception address
            for ($m = 0; $m -lt [Math]::Min($modCount, 200); $m++) {
                $moff = $rva + 4 + ($m * 108)
                if ($moff + 108 -gt $dumpSize) { break }
                $baseAddr = [BitConverter]::ToUInt64($dump, $moff)
                $modSize = [BitConverter]::ToUInt32($dump, $moff + 8)
                $nameRva = [BitConverter]::ToUInt32($dump, $moff + 24)
                
                # Read module name
                if ($nameRva -gt 0 -and $nameRva -lt $dumpSize - 4) {
                    $nameLen = [BitConverter]::ToUInt32($dump, $nameRva)
                    if ($nameLen -gt 0 -and $nameLen -lt 520 -and ($nameRva + 4 + $nameLen) -lt $dumpSize) {
                        $name = [System.Text.Encoding]::Unicode.GetString($dump, $nameRva + 4, $nameLen)
                        
                        # Check if exception address falls in this module
                        if ($excAddr -ge $baseAddr -and $excAddr -lt ($baseAddr + $modSize)) {
                            $offset = $excAddr - $baseAddr
                            '*** CRASHING MODULE: ' + $name
                            '*** Base: 0x' + $baseAddr.ToString('X16') + ' Size: 0x' + $modSize.ToString('X8')
                            '*** Crash offset: 0x' + $offset.ToString('X8')
                        }
                    }
                }
            }
        }
    }
}" > C:\podkladka\podkladka\1_run\_crash_analysis.txt 2>&1

type C:\podkladka\podkladka\1_run\_crash_analysis.txt
pause
