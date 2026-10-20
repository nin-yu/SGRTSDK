@echo off
setlocal
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"

set "PKG_BIN=%SGRT_OUT_DIR%\bin\x64"
set "VERIFY=%SGRT_OUT_DIR%\verify"

if not exist "%VERIFY%\WpfSmoke.exe" (
    echo [INFO] WpfSmoke not staged, running verify_native.bat first
    call "%~dp0verify_native.bat"
    if errorlevel 1 exit /b 1
)

set "PATH=%PKG_BIN%;%SGRT_QT_BIN%;%PATH%"
pushd "%VERIFY%"
WpfSmoke.exe
set "RC=%ERRORLEVEL%"
popd
if not "%RC%"=="0" exit /b %RC%

if defined SGRT_WPF_APP (
    echo [MANUAL] launching WPF frontend: %SGRT_WPF_APP%
    start "" "%SGRT_WPF_APP%"
    echo [MANUAL] check: 1. both DLLs load  2. one structured-light recon  3. one kV tracking frame
) else (
    echo [SKIP] SGRT_WPF_APP not set. example: set SGRT_WPF_APP=D:\path\to\Frontend.exe
)
exit /b 0
