$p = Start-Process -FilePath 'cmd.exe' -ArgumentList '/c "set NX_STREAMPROOF=0&& C:\podkladka\podkladka\1_run\dist\payload\overlay_core.exe --no-loader --pid 10212 > C:\podkladka\podkladka\1_run\dist\payload\ov.txt 2>&1"' -WorkingDirectory 'C:\podkladka\podkladka\1_run\dist\payload' -Verb RunAs -PassThru
Write-Output ("PID=" + $p.Id)
