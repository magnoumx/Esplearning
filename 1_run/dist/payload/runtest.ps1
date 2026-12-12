$p = Start-Process -FilePath 'cmd.exe' -ArgumentList '/c "C:\podkladka\podkladka\1_run\dist\payload\overlay_core.exe --selftest > C:\podkladka\podkladka\1_run\dist\payload\so.txt 2>&1"' -WorkingDirectory 'C:\podkladka\podkladka\1_run\dist\payload' -Verb RunAs -Wait -PassThru
Write-Output ("EXIT=" + $p.ExitCode)
