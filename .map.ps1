$p = Start-Process -FilePath 'cmd.exe' -ArgumentList '/c cd /d C:\Users\hgjk\Downloads\podkladka\podkladka\1_run && kd2.exe driver.sys > map_after_new.txt 2>&1' -Verb RunAs -PassThru -Wait
"exit=$($p.ExitCode)"
