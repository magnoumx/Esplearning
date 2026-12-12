@echo off
echo === Checking VM/Sandbox options ===

echo [1] Windows Sandbox:
powershell -Command "(Get-WindowsOptionalFeature -Online -FeatureName 'Containers-DisposableClientVM').State"

echo [2] Hyper-V:
powershell -Command "(Get-WindowsOptionalFeature -Online -FeatureName 'Microsoft-Hyper-V').State"

echo [3] VirtualBox:
where VBoxManage 2>nul
if exist "C:\Program Files\Oracle\VirtualBox\VBoxManage.exe" echo VirtualBox found at Program Files

echo [4] WSL:
wsl --status 2>nul | findstr /i "version default"
