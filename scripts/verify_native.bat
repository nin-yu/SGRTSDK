@echo off
setlocal enabledelayedexpansion
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"

set "PKG_BIN=%SGRT_OUT_DIR%\bin\x64"
set "VERIFY=%SGRT_OUT_DIR%\verify"
set "FAIL=0"

if not exist "%PKG_BIN%\BPSSDK.dll" (
    echo [ERROR] package not found: %PKG_BIN%
    echo run scripts\build_native.bat and scripts\package_sdk.bat first
    exit /b 1
)
if not exist "%SGRT_BUILD_DIR%\kv_regress.exe" (
    echo [INFO] test binaries missing, running build_native.bat
    call "%~dp0build_native.bat" || exit /b 1
)

if not exist "%VERIFY%" mkdir "%VERIFY%"

echo [INFO] staging native tests from %SGRT_BUILD_DIR%
for %%F in (kv_regress.exe test_kv.exe BpsSdkTestApp.exe) do (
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
dotnet build "%SGRT_ROOT%\tests\wpf\SgrtSdk.WpfSmoke\SgrtSdk.WpfSmoke.csproj" -c Release --nologo || exit /b 1

set "SMOKE=%SGRT_ROOT%\examples\csharp\SgrtSdk.Smoke\bin\Release\net8.0\SgrtSdk.Smoke.exe"
set "WPFSMOKE=%SGRT_ROOT%\tests\wpf\SgrtSdk.WpfSmoke\bin\Release\net8.0-windows\SgrtSdk.WpfSmoke.exe"
if not exist "%SMOKE%" ( echo [ERROR] missing: %SMOKE% & exit /b 1 )
if not exist "%WPFSMOKE%" ( echo [ERROR] missing: %WPFSMOKE% & exit /b 1 )

REM Runtime PATH gets ONLY the package bin dir (no Qt / PCL install dirs):
REM any runtime DLL missing from the package must fail here, not be masked by the dev machine.
set "PATH=%PKG_BIN%;%PATH%"
pushd "%VERIFY%"

echo === [1/5] kv_regress ===
kv_regress.exe
set "RC=!ERRORLEVEL!"
if not "!RC!"=="0" ( echo [FAIL] kv_regress RC=!RC! & set "FAIL=1" ) else ( echo [PASS] kv_regress )

echo === [2/5] test_kv ===
test_kv.exe
set "RC=!ERRORLEVEL!"
if not "!RC!"=="0" ( echo [FAIL] test_kv RC=!RC! & set "FAIL=1" ) else ( echo [PASS] test_kv )

echo === [3/5] SgrtSdk.Smoke ===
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
    ) else (
        set "SMOKE_BAD=1"
    )
)
if "!SMOKE_BAD!"=="1" ( echo [FAIL] SgrtSdk.Smoke & set "FAIL=1" ) else ( echo [PASS] SgrtSdk.Smoke )

echo === [4/5] WpfSmoke ===
"%WPFSMOKE%"
set "RC=!ERRORLEVEL!"
if not "!RC!"=="0" ( echo [FAIL] WpfSmoke RC=!RC! & set "FAIL=1" ) else ( echo [PASS] WpfSmoke )

echo === [5/5] BpsSdkTestApp ===
if defined SGRT_BPS_ARGS (
    BpsSdkTestApp.exe %SGRT_BPS_ARGS%
) else (
    echo [INFO] no SGRT_BPS_ARGS: camera enumeration only
    BpsSdkTestApp.exe
)
set "RC=!ERRORLEVEL!"
if "!RC!"=="0" (
    echo [PASS] BpsSdkTestApp
) else if "!RC!"=="-1073740791" (
    REM 0xC0000409: CameraControlDLL calls MV_CC_Finalize inside DLL_PROCESS_DETACH (D7).
    echo [KNOWN] BpsSdkTestApp exit 0xC0000409 - CameraControlDLL exit-time abort ^(D7^)
) else (
    echo [FAIL] BpsSdkTestApp RC=!RC! & set "FAIL=1"
)

popd
if "%FAIL%"=="1" exit /b 1
echo NATIVE VERIFY OK
exit /b 0
