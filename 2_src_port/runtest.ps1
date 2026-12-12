$p = Start-Process -FilePath 'cmd.exe' -ArgumentList '/c "C:\podkladka\podkladka\2_src_port\RobRunPort.exe --selftest --exe mspaint.exe > C:\podkladka\podkladka\2_src_port\so.txt 2>&1"' -WorkingDirectory 'C:\podkladka\podkladka\2_src_port' -Verb RunAs -Wait -PassThru
Write-Output ("EXIT=" + $p.ExitCode)
