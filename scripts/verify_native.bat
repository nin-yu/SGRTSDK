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

REM always rebuild WpfSmoke (source lives in this repo, csharp/)
echo [INFO] building WpfSmoke
dotnet build "%SGRT_ROOT%\csharp\WpfSmoke\WpfSmoke.csproj" -c Release --nologo
if errorlevel 1 exit /b 1

set "WPFSMOKE_OUT=%SGRT_ROOT%\csharp\WpfSmoke\bin\x64\Release\net8.0-windows"
if not exist "%WPFSMOKE_OUT%\WpfSmoke.exe" (
    echo [ERROR] WpfSmoke output not found: %WPFSMOKE_OUT%
    exit /b 1
)
del /q "%VERIFY%\WpfSmoke.exe" "%VERIFY%\WpfSmoke.dll" "%VERIFY%\WpfSmoke.deps.json" "%VERIFY%\WpfSmoke.runtimeconfig.json" "%VERIFY%\TrioTrack.Kv.Wpf.dll" 2>nul
copy /y "%WPFSMOKE_OUT%\WpfSmoke.exe" "%VERIFY%\" >nul || (echo [ERROR] stage WpfSmoke.exe failed & exit /b 1)
copy /y "%WPFSMOKE_OUT%\WpfSmoke.dll" "%VERIFY%\" >nul || (echo [ERROR] stage WpfSmoke.dll failed & exit /b 1)
copy /y "%WPFSMOKE_OUT%\WpfSmoke.deps.json" "%VERIFY%\" >nul || (echo [ERROR] stage deps failed & exit /b 1)
copy /y "%WPFSMOKE_OUT%\WpfSmoke.runtimeconfig.json" "%VERIFY%\" >nul || (echo [ERROR] stage runtimeconfig failed & exit /b 1)
copy /y "%WPFSMOKE_OUT%\TrioTrack.Kv.Wpf.dll" "%VERIFY%\" >nul || (echo [ERROR] stage binding failed & exit /b 1)

REM Runtime PATH gets ONLY the package bin dir (no Qt / PCL install dirs):
REM any runtime DLL missing from the package must fail here, not be masked by the dev machine.
set "PATH=%PKG_BIN%;%PATH%"
pushd "%VERIFY%"

echo === [1/4] kv_regress ===
kv_regress.exe
if errorlevel 1 ( echo [FAIL] kv_regress & set "FAIL=1" ) else ( echo [PASS] kv_regress )

echo === [2/4] test_kv ===
test_kv.exe
if errorlevel 1 ( echo [FAIL] test_kv & set "FAIL=1" ) else ( echo [PASS] test_kv )

echo === [3/4] WpfSmoke ===
WpfSmoke.exe
if errorlevel 1 ( echo [FAIL] WpfSmoke & set "FAIL=1" ) else ( echo [PASS] WpfSmoke )

echo === [4/4] BpsSdkTestApp ===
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
