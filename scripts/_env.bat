@echo off
REM SGRTSdk shared paths. Override any SGRT_* before calling a script.
for %%I in ("%~dp0..") do set "SGRT_ROOT=%%~fI"

REM -- dev platform / toolchain --
if not defined SGRT_MONOBPS_ROOT set "SGRT_MONOBPS_ROOT=D:\qt\code\aBPS\Mono-BPS"
if not defined SGRT_QT_BIN set "SGRT_QT_BIN=D:\qt\6.7.3\msvc2022_64\bin"
if not defined SGRT_JOM set "SGRT_JOM=D:\qt\Tools\QtCreator\bin\jom\jom.exe"
if not defined SGRT_VCVARS set "SGRT_VCVARS=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"

REM -- third-party runtime sources --
if not defined SGRT_OPENCV_BIN set "SGRT_OPENCV_BIN=D:\opencv\newbuild\install\x64\vc16\bin"
if not defined SGRT_PCL_BIN set "SGRT_PCL_BIN=E:\PCL1.15.1\bin"
if not defined SGRT_PCL_3RD set "SGRT_PCL_3RD=E:\PCL1.15.1\3rdParty"
if not defined SGRT_OPENNI2_BIN set "SGRT_OPENNI2_BIN=E:\PCL1.12.1\3rdParty\OpenNI2\Tools"
if not defined SGRT_HIK_BIN set "SGRT_HIK_BIN=%SGRT_MONOBPS_ROOT%\installer\package\hikvision"
if not defined SGRT_IMV_BIN set "SGRT_IMV_BIN=%SGRT_MONOBPS_ROOT%\installer\package\device"
if not defined SGRT_VC_REDIST set "SGRT_VC_REDIST=%SGRT_MONOBPS_ROOT%\installer\dist"

REM -- outputs: build artifacts in build/release, package in out/SGRTSdk --
if not defined SGRT_BUILD_DIR set "SGRT_BUILD_DIR=%SGRT_ROOT%\build\release"
if not defined SGRT_OUT_DIR set "SGRT_OUT_DIR=%SGRT_ROOT%\out\SGRTSdk"

REM -- package runtime layers (see docs/dependencies.md) --
REM   core   : SDK DLLs + OpenCV/PCL/VTK/Qt + platforms  -> always needed
REM   driver : camera vendor runtime (Hikvision / IMV)   -> only when a device is attached
if not defined SGRT_PKG_CORE set "SGRT_PKG_CORE=%SGRT_OUT_DIR%\bin\core"
if not defined SGRT_PKG_DRIVER set "SGRT_PKG_DRIVER=%SGRT_OUT_DIR%\bin\driver"
if not defined SGRT_PKG_PATH set "SGRT_PKG_PATH=%SGRT_PKG_CORE%;%SGRT_PKG_DRIVER%"
REM versioned release archives: out\releases\SGRTSdk-<version>.zip
if not defined SGRT_RELEASE_DIR set "SGRT_RELEASE_DIR=%SGRT_ROOT%\out\releases"

REM -- public headers + managed layer --
if not defined SGRT_INCLUDE_DIR set "SGRT_INCLUDE_DIR=%SGRT_ROOT%\include\sgrt"
if not defined SGRT_CSHARP_DIR set "SGRT_CSHARP_DIR=%SGRT_ROOT%\csharp"
if not defined SGRT_MANAGED_OUT set "SGRT_MANAGED_OUT=%SGRT_CSHARP_DIR%\src"

REM -- SDK projects: shells here, algorithm sources stay in dev platforms --
if not defined SGRT_NATIVE_DIR set "SGRT_NATIVE_DIR=%SGRT_ROOT%\native"
if not defined SGRT_SDK_BPS_DIR set "SGRT_SDK_BPS_DIR=%SGRT_NATIVE_DIR%\bps"
REM RegistrationDLL (algorithm + C ABI in ONE dll) is built by the dev platform, not here.
if not defined SGRT_REG_SRC_DIR set "SGRT_REG_SRC_DIR=%SGRT_MONOBPS_ROOT%\Shared\RegistrationPanel"

exit /b 0
