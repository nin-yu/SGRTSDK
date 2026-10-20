@echo off
setlocal enabledelayedexpansion
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"

if not exist "%SGRT_VCVARS%" (
    echo [ERROR] vcvars64 not found: %SGRT_VCVARS%
    exit /b 1
)
if not exist "%SGRT_JOM%" (
    echo [ERROR] jom not found: %SGRT_JOM%
    exit /b 1
)
if not exist "%SGRT_MONOBPS_ROOT%\Shared\ReconDLL\ReconDLL.pro" (
    echo [ERROR] Mono-BPS algorithm tree not found: %SGRT_MONOBPS_ROOT%
    exit /b 1
)
if not exist "%SGRT_TRIOTRACK_ROOT%\engine\perception\kv_circle_detector.cpp" (
    echo [ERROR] kV algorithm source not found: %SGRT_TRIOTRACK_ROOT%\engine\perception
    exit /b 1
)
if not exist "%SGRT_MONOBPS_ROOT%\Shared\CameraControl\CameraControlDLL\release\CameraControlDLL.lib" (
    echo [ERROR] CameraControlDLL.lib missing - build Mono-BPS CameraControlDLL first
    exit /b 1
)
if not exist "%SGRT_MONOBPS_ROOT%\Shared\ProjectorControl\ProjectorControlDLL\Release\ProjectorControlDLL.lib" (
    echo [ERROR] ProjectorControlDLL.lib missing - build Mono-BPS ProjectorControlDLL first
    exit /b 1
)

call "%SGRT_VCVARS%" >nul 2>&1
if errorlevel 1 (
    echo [ERROR] vcvars64 failed
    exit /b 1
)
set "PATH=%SGRT_QT_BIN%;%PATH%"
if not exist "%SGRT_BUILD_DIR%" mkdir "%SGRT_BUILD_DIR%"

echo === [1/7] Mono-BPS algorithm: ReconDLL ===
cd /d "%SGRT_MONOBPS_ROOT%\Shared\ReconDLL" || exit /b 1
call qmake.exe ReconDLL.pro || ( echo [ERROR] qmake ReconDLL & exit /b 1 )
"%SGRT_JOM%" -j%NUMBER_OF_PROCESSORS% || ( echo [ERROR] jom ReconDLL & exit /b 1 )

echo === [2/7] SGRTSdk: KvProcessing ===
cd /d "%SGRT_SDK_KV_DIR%" || exit /b 1
call qmake.exe kv_processing.pro || ( echo [ERROR] qmake KvProcessing & exit /b 1 )
"%SGRT_JOM%" -j%NUMBER_OF_PROCESSORS% || ( echo [ERROR] jom KvProcessing & exit /b 1 )

echo === [3/7] SGRTSdk: BPSSDK ===
cd /d "%SGRT_SDK_BPS_DIR%" || exit /b 1
call qmake.exe BPSSDK.pro || ( echo [ERROR] qmake BPSSDK & exit /b 1 )
"%SGRT_JOM%" -j%NUMBER_OF_PROCESSORS% || ( echo [ERROR] jom BPSSDK & exit /b 1 )

echo === [4/7] SGRTSdk: RegistrationDLL ===
cd /d "%SGRT_SDK_REG_DIR%" || exit /b 1
call qmake.exe RegistrationDLL.pro || ( echo [ERROR] qmake RegistrationDLL & exit /b 1 )
"%SGRT_JOM%" -j%NUMBER_OF_PROCESSORS% || ( echo [ERROR] jom RegistrationDLL & exit /b 1 )

echo === [5/7] SGRTSdk: BpsSdkTestApp ===
cd /d "%SGRT_SDK_BPS_DIR%\testapp" || exit /b 1
call qmake.exe BpsSdkTestApp.pro || ( echo [ERROR] qmake BpsSdkTestApp & exit /b 1 )
"%SGRT_JOM%" -j%NUMBER_OF_PROCESSORS% || ( echo [ERROR] jom BpsSdkTestApp & exit /b 1 )

echo === [6/7] SGRTSdk: c_test ===
cd /d "%SGRT_SDK_TEST_DIR%" || exit /b 1
for %%P in (kv_regress test_kv kv_realdata) do (
    call qmake.exe %%P.pro || ( echo [ERROR] qmake %%P & exit /b 1 )
    "%SGRT_JOM%" -j%NUMBER_OF_PROCESSORS% || ( echo [ERROR] jom %%P & exit /b 1 )
)

echo === [7/7] check artifacts ===
set "MISSING=0"
for %%F in (
    "%SGRT_BUILD_DIR%\BPSSDK.dll"
    "%SGRT_BUILD_DIR%\BPSSDK.lib"
    "%SGRT_BUILD_DIR%\RegistrationDLL.dll"
    "%SGRT_BUILD_DIR%\RegistrationDLL.lib"
    "%SGRT_BUILD_DIR%\KvProcessing.dll"
    "%SGRT_BUILD_DIR%\KvProcessing.lib"
    "%SGRT_BUILD_DIR%\ReconDLL.dll"
    "%SGRT_BUILD_DIR%\CameraControlDLL.dll"
    "%SGRT_BUILD_DIR%\ProjectorControlDLL.dll"
    "%SGRT_BUILD_DIR%\BpsSdkTestApp.exe"
    "%SGRT_BUILD_DIR%\kv_regress.exe"
    "%SGRT_BUILD_DIR%\test_kv.exe"
    "%SGRT_BUILD_DIR%\kv_realdata.exe"
) do (
    if exist %%F ( echo       %%~nxF [OK] ) else ( echo       [MISSING] %%F & set "MISSING=1" )
)
if "!MISSING!"=="1" exit /b 1

echo.
echo BUILD OK: %SGRT_BUILD_DIR%
exit /b 0
