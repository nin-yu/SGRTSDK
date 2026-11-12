@echo off
setlocal
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"

set "PKG_BIN=%SGRT_OUT_DIR%\bin\x64"
set "WPFSMOKE=%SGRT_ROOT%\tests\wpf\SgrtSdk.WpfSmoke\bin\Release\net8.0-windows\SgrtSdk.WpfSmoke.exe"

if not exist "%PKG_BIN%\KvProcessing.dll" (
    echo [ERROR] package not found: %PKG_BIN%
    echo run scripts\build_native.bat and scripts\package_sdk.bat first
    exit /b 1
)

set "Platform="
if not exist "%WPFSMOKE%" (
    echo [INFO] building managed apps
    dotnet build "%SGRT_CSHARP_DIR%\SgrtSdk.sln" -c Release --nologo || exit /b 1
    dotnet build "%SGRT_ROOT%\tests\wpf\SgrtSdk.WpfSmoke\SgrtSdk.WpfSmoke.csproj" -c Release --nologo || exit /b 1
)

set "PATH=%PKG_BIN%;%SGRT_QT_BIN%;%PATH%"
"%WPFSMOKE%"
set "RC=%ERRORLEVEL%"
if not "%RC%"=="0" exit /b %RC%

if defined SGRT_WPF_APP (
    echo [MANUAL] launching WPF frontend: %SGRT_WPF_APP%
    start "" "%SGRT_WPF_APP%"
    echo [MANUAL] check: 1. both DLLs load  2. one structured-light recon  3. one kV tracking frame
) else (
    echo [SKIP] SGRT_WPF_APP not set. example: set SGRT_WPF_APP=D:\path\to\Frontend.exe
)
exit /b 0
