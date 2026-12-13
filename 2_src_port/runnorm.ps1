$p = Start-Process -FilePath 'cmd.exe' -ArgumentList '/c "C:\podkladka\podkladka\2_src_port\runnorm.bat > C:\podkladka\podkladka\2_src_port\norm.txt 2>&1"' -WorkingDirectory 'C:\podkladka\podkladka\2_src_port' -Verb RunAs -Wait -PassThru
Write-Output ("CMDEXIT=" + $p.ExitCode)
