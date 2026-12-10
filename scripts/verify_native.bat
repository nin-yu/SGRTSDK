@echo off
setlocal enabledelayedexpansion
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"

set "PKG_BIN=%SGRT_PKG_CORE%"
set "VERIFY=%SGRT_OUT_DIR%\verify"
set "FAIL=0"
set "D7=0"

if not exist "%PKG_BIN%\BPSSDK.dll" (
    echo [ERROR] package not found: %PKG_BIN%
    echo run scripts\build_native.bat and scripts\package_sdk.bat first
    exit /b 1
)
if not exist "%SGRT_BUILD_DIR%\BpsSdkTestApp.exe" (
    echo [INFO] test binaries missing, running build_native.bat
    call "%~dp0build_native.bat" || exit /b 1
)

if not exist "%VERIFY%" mkdir "%VERIFY%"

echo [INFO] staging native tests from %SGRT_BUILD_DIR%
for %%F in (BpsSdkTestApp.exe) do (
    if not exist "%SGRT_BUILD_DIR%\%%F" (
        echo [ERROR] missing: %SGRT_BUILD_DIR%\%%F
        exit /b 1
    )
    copy /y "%SGRT_BUILD_DIR%\%%F" "%VERIFY%\" >nul || ( echo [ERROR] stage %%F failed & exit /b 1 )
)

REM always rebuild managed apps (source lives in this repo)
set "Platform="
echo [INFO] building managed apps
dotnet build "%SGRT_CSHARP_DIR%\SgrtSdk.sln" -c Release --nologo || exit /b 1
dotnet build "%SGRT_ROOT%\examples\csharp\SgrtSdk.Smoke\SgrtSdk.Smoke.csproj" -c Release --nologo || exit /b 1

set "SMOKE=%SGRT_ROOT%\examples\csharp\SgrtSdk.Smoke\bin\Release\net8.0\SgrtSdk.Smoke.exe"
if not exist "%SMOKE%" ( echo [ERROR] missing: %SMOKE% & exit /b 1 )

REM Runtime PATH gets ONLY the package bin dir (no Qt / PCL install dirs):
REM any runtime DLL missing from the package must fail here, not be masked by the dev machine.
set "PATH=%SGRT_PKG_PATH%;%PATH%"
pushd "%VERIFY%"

echo === [1/3] SgrtSdk.Smoke ===
REM Smoke loads CameraControlDLL, so the known D7 (0xC0000409) may overwrite the exit code.
REM Check the log for logical failures as well.
set "SMOKE_LOG=%VERIFY%\SgrtSdk.Smoke.log"
"%SMOKE%" > "%SMOKE_LOG%" 2>&1
set "RC=!ERRORLEVEL!"
type "%SMOKE_LOG%"
set "SMOKE_BAD=0"
findstr /B /C:"  FAIL" "%SMOKE_LOG%" >nul 2>&1 && set "SMOKE_BAD=1"
if not "!RC!"=="0" (
    if "!RC!"=="-1073740791" (
        echo [KNOWN] SgrtSdk.Smoke exit 0xC0000409 - CameraControlDLL exit-time abort ^(D7^)
        set "D7=1"
    ) else (
        set "SMOKE_BAD=1"
    )
)
if "!SMOKE_BAD!"=="1" ( echo [FAIL] SgrtSdk.Smoke & set "FAIL=1" ) else ( echo [PASS] SgrtSdk.Smoke )

echo === [2/3] BpsSdkTestApp ===
set "BPS_LOG=%VERIFY%\BpsSdkTestApp.log"
if defined SGRT_BPS_ARGS (
    BpsSdkTestApp.exe %SGRT_BPS_ARGS% --with-event-loop > "%BPS_LOG%" 2>&1
) else (
    echo [INFO] no SGRT_BPS_ARGS: camera enumeration only
    BpsSdkTestApp.exe > "%BPS_LOG%" 2>&1
)
type "%BPS_LOG%"
set "RC=!ERRORLEVEL!"
set "BPS_BAD=0"
findstr /B /C:"[FAIL]" /C:"FATAL" "%BPS_LOG%" >nul 2>&1 && set "BPS_BAD=1"
if "!RC!"=="0" (
    echo [PASS] BpsSdkTestApp
) else if "!RC!"=="-1073740791" (
    echo [KNOWN] BpsSdkTestApp exit 0xC0000409 - CameraControlDLL exit-time abort ^(D7^)
    set "D7=1"
) else (
    set "BPS_BAD=1"
)
if "!BPS_BAD!"=="1" ( echo [FAIL] BpsSdkTestApp logical result & set "FAIL=1" )

echo === [3/3] BpsSdkTestApp four subcommands ===
set "SUB_LOG=%VERIFY%\BpsSdkTestApp.subcommands.log"
REM 1.1.0 gate: combined --preview / --pause / --oneshot / --stats.
REM With SGRT_BPS_ARGS the real hardware scenarios run; without it the testapp
REM only parses the flags, prints [SKIP] and opens no device.
REM These flags are parsed by the testapp itself and do not shift the positional
REM camera SN / projector SN / calibration XML arguments.
if defined SGRT_BPS_ARGS (
    BpsSdkTestApp.exe %SGRT_BPS_ARGS% --preview 3 --pause --oneshot --stats --with-event-loop > "%SUB_LOG%" 2>&1
) else (
    echo [INFO] no SGRT_BPS_ARGS: subcommand parse/skip only
    BpsSdkTestApp.exe --preview 2 --pause --oneshot --stats > "%SUB_LOG%" 2>&1
)
type "%SUB_LOG%"
set "RC=!ERRORLEVEL!"
set "SUB_BAD=0"
findstr /B /C:"[FAIL]" /C:"FATAL" "%SUB_LOG%" >nul 2>&1 && set "SUB_BAD=1"
if "!RC!"=="0" (
    echo [PASS] subcommands
) else if "!RC!"=="-1073740791" (
    REM 0xC0000409: CameraControlDLL calls MV_CC_Finalize inside DLL_PROCESS_DETACH (D7).
    echo [KNOWN] subcommands exit 0xC0000409 - CameraControlDLL exit-time abort ^(D7^)
    set "D7=1"
) else (
    set "SUB_BAD=1"
)
if "!SUB_BAD!"=="1" ( echo [FAIL] subcommands logical result & set "FAIL=1" )

> "%VERIFY%\native-result.txt" echo logical_result=%FAIL%
>> "%VERIFY%\native-result.txt" echo d7=%D7%
popd
if "%FAIL%"=="1" exit /b 1
echo NATIVE VERIFY OK
exit /b 0
