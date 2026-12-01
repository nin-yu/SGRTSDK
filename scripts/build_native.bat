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
if not exist "%SGRT_MONOBPS_ROOT%\Shared\CameraControl\CameraControlDLL\release\CameraControlDLL.lib" (
    echo [ERROR] CameraControlDLL.lib missing - build Mono-BPS CameraControlDLL first
    exit /b 1
)
if not exist "%SGRT_MONOBPS_ROOT%\Shared\ProjectorControl\ProjectorControlDLL\Release\ProjectorControlDLL.lib" (
    echo [ERROR] ProjectorControlDLL.lib missing - build Mono-BPS ProjectorControlDLL first
    exit /b 1
)

if not exist "%SGRT_REG_SRC_DIR%\Release\RegistrationDLL.lib" (
    echo [ERROR] RegistrationDLL.lib missing - build Mono-BPS Shared\RegistrationPanel\build_dll.bat first
    exit /b 1
)
if not exist "%SGRT_REG_SRC_DIR%\c_api\registration_c_api.h" (
    echo [ERROR] registration_c_api.h missing from %SGRT_REG_SRC_DIR%\c_api
    exit /b 1
)

call "%SGRT_VCVARS%" >nul 2>&1
if errorlevel 1 (
    echo [ERROR] vcvars64 failed
    exit /b 1
)
set "PATH=%SGRT_QT_BIN%;%PATH%"
if not exist "%SGRT_BUILD_DIR%" mkdir "%SGRT_BUILD_DIR%"

echo === [1/6] Mono-BPS algorithm: ReconDLL ===
cd /d "%SGRT_MONOBPS_ROOT%\Shared\ReconDLL" || exit /b 1
call qmake.exe ReconDLL.pro || ( echo [ERROR] qmake ReconDLL & exit /b 1 )
"%SGRT_JOM%" -j%NUMBER_OF_PROCESSORS% || ( echo [ERROR] jom ReconDLL & exit /b 1 )

echo === [2/6] SGRTSdk: BPSSDK ===
cd /d "%SGRT_SDK_BPS_DIR%" || exit /b 1
call qmake.exe BPSSDK.pro || ( echo [ERROR] qmake BPSSDK & exit /b 1 )
"%SGRT_JOM%" -j%NUMBER_OF_PROCESSORS% || ( echo [ERROR] jom BPSSDK & exit /b 1 )

echo === [3/6] collect RegistrationDLL from Mono-BPS ===
REM Built in the dev platform (algorithm + C ABI in one DLL); the SDK only collects the
REM artifacts. Copying here keeps build\release as the single input for package_sdk.bat.
copy /y "%SGRT_REG_SRC_DIR%\Release\RegistrationDLL.dll" "%SGRT_BUILD_DIR%\" >nul || ( echo [ERROR] copy RegistrationDLL.dll & exit /b 1 )
copy /y "%SGRT_REG_SRC_DIR%\Release\RegistrationDLL.lib" "%SGRT_BUILD_DIR%\" >nul || ( echo [ERROR] copy RegistrationDLL.lib & exit /b 1 )

echo === [4/6] SGRTSdk: BpsSdkTestApp ===
cd /d "%SGRT_SDK_BPS_DIR%\testapp" || exit /b 1
call qmake.exe BpsSdkTestApp.pro || ( echo [ERROR] qmake BpsSdkTestApp & exit /b 1 )
"%SGRT_JOM%" -j%NUMBER_OF_PROCESSORS% || ( echo [ERROR] jom BpsSdkTestApp & exit /b 1 )

echo === [5/6] managed: SgrtSdk + examples ===
REM vcvars64 sets Platform=x64, which makes dotnet write to bin\x64; keep managed output under bin\Release.
set "Platform="
where dotnet >nul 2>&1 || ( echo [ERROR] dotnet not found in PATH & exit /b 1 )
dotnet build "%SGRT_CSHARP_DIR%\SgrtSdk.sln" -c Release --nologo || ( echo [ERROR] build SgrtSdk.sln & exit /b 1 )
for %%P in (
    "%SGRT_ROOT%\examples\csharp\SgrtSdk.Smoke\SgrtSdk.Smoke.csproj"
    "%SGRT_ROOT%\examples\wpf\SgrtSdk.WpfDemo\SgrtSdk.WpfDemo.csproj"
) do (
    dotnet build %%P -c Release --nologo || ( echo [ERROR] build %%P & exit /b 1 )
)

echo === [6/6] check artifacts ===
set "MISSING=0"
for %%F in (
    "%SGRT_BUILD_DIR%\BPSSDK.dll"
    "%SGRT_BUILD_DIR%\BPSSDK.lib"
    "%SGRT_BUILD_DIR%\RegistrationDLL.dll"
    "%SGRT_BUILD_DIR%\RegistrationDLL.lib"
    "%SGRT_BUILD_DIR%\ReconDLL.dll"
    "%SGRT_BUILD_DIR%\CameraControlDLL.dll"
    "%SGRT_BUILD_DIR%\ProjectorControlDLL.dll"
    "%SGRT_BUILD_DIR%\BpsSdkTestApp.exe"
    "%SGRT_INCLUDE_DIR%\SgrtSdk.h"
    "%SGRT_MANAGED_OUT%\SgrtSdk\bin\Release\net8.0\SgrtSdk.dll"
    "%SGRT_MANAGED_OUT%\SgrtSdk.Wpf\bin\Release\net8.0-windows\SgrtSdk.Wpf.dll"
    "%SGRT_ROOT%\examples\csharp\SgrtSdk.Smoke\bin\Release\net8.0\SgrtSdk.Smoke.exe"
) do (
    if exist %%F ( echo       %%~nxF [OK] ) else ( echo       [MISSING] %%F & set "MISSING=1" )
)
if "!MISSING!"=="1" exit /b 1

echo.
echo BUILD OK: %SGRT_BUILD_DIR%
exit /b 0
