@echo off
setlocal
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"

set "PKG_BIN=%SGRT_PKG_CORE%"
set "WPFDEMO=%SGRT_ROOT%\examples\wpf\SgrtSdk.WpfDemo\bin\Release\net8.0-windows\SgrtSdk.WpfDemo.exe"

if not exist "%PKG_BIN%\BPSSDK.dll" (
    echo [ERROR] package not found: %PKG_BIN%
    echo run scripts\build_native.bat and scripts\package_sdk.bat first
    exit /b 1
)

REM The WPF host is a GUI app: build it here, exercise it by hand.
set "Platform="
if not exist "%WPFDEMO%" (
    echo [INFO] building WPF demo
    dotnet build "%SGRT_CSHARP_DIR%\SgrtSdk.sln" -c Release --nologo || exit /b 1
    dotnet build "%SGRT_ROOT%\examples\wpf\SgrtSdk.WpfDemo\SgrtSdk.WpfDemo.csproj" -c Release --nologo || exit /b 1
)
if not exist "%WPFDEMO%" ( echo [ERROR] missing: %WPFDEMO% & exit /b 1 )
echo [PASS] WPF demo build

set "PATH=%SGRT_PKG_PATH%;%SGRT_QT_BIN%;%PATH%"

if defined SGRT_WPF_APP (
    echo [MANUAL] launching WPF frontend: %SGRT_WPF_APP%
    start "" "%SGRT_WPF_APP%"
    echo [MANUAL] check: 1. both managed DLLs load  2. one structured-light recon  3. cloud arrives on UI thread
) else (
    echo [SKIP] SGRT_WPF_APP not set. example: set SGRT_WPF_APP=D:\path\to\Frontend.exe
)
if /I "%SGRT_WPF_SMOKE%"=="1" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0verify_wpf_smoke.ps1" -Exe "%WPFDEMO%" || exit /b 1
    echo [PASS] WPF Mock UI startup/close smoke
)
exit /b 0
