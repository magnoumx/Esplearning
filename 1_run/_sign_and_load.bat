@echo off
cd /d C:\podkladka\podkladka\1_run

set SIGNTOOL="C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\signtool.exe"
set MAKECERT="C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\makecert.exe"
set CERTUTIL=certutil

echo [1] Creating self-signed test certificate...
%MAKECERT% -r -pe -ss PrivateCertStore -n "CN=NxTest" NxTest.cer 2>nul
if not exist NxTest.cer (
    echo Trying New-SelfSignedCertificate...
    powershell -Command "New-SelfSignedCertificate -Subject 'CN=NxTest' -Type CodeSigningCert -CertStoreLocation Cert:\CurrentUser\My"
)

echo [2] Trust the certificate...
%CERTUTIL% -addstore TrustedPublisher NxTest.cer >nul 2>&1
%CERTUTIL% -addstore Root NxTest.cer >nul 2>&1

echo [3] Signing kernel-mode.sys...
%SIGNTOOL% sign /v /s PrivateCertStore /n "NxTest" /fd SHA256 kernel-mode.sys
if %errorlevel% neq 0 (
    echo signtool with store failed, trying file cert...
    %SIGNTOOL% sign /v /f NxTest.cer /fd SHA256 kernel-mode.sys
)

echo [4] Verify signature...
%SIGNTOOL% verify /pa kernel-mode.sys

echo [5] Now running nxmap_v2 with g_CiOptions=0x0E...
nxmap_v2.exe kernel-mode.sys
