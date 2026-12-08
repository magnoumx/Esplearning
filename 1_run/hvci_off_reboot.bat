@echo off
cd /d "%~dp0"
(
reg add "HKLM\SYSTEM\CurrentControlSet\Control\DeviceGuard\Scenarios\HypervisorEnforcedCodeIntegrity" /v Enabled /t REG_DWORD /d 0 /f
reg add "HKLM\SYSTEM\CurrentControlSet\Control\DeviceGuard" /v EnableVirtualizationBasedSecurity /t REG_DWORD /d 0 /f
bcdedit /enum {current} | findstr /i hypervisorlaunchtype
) > hvci_out.txt 2>&1
shutdown /r /t 30 /c "Nexus: applying HVCI-off for driver remap" >> hvci_out.txt 2>&1
