@echo off
setlocal
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"

REM External qmake consumer gate: only SGRTSdk.pri + SgrtSdk.h.

if not exist "%SGRT_OUT_DIR%\include\sgrt\SgrtSdk.h" (
    echo [ERROR] package not found: %SGRT_OUT_DIR%
    echo run scripts\package_sdk.bat first
    exit /b 1
)
if not exist "%SGRT_VCVARS%" (
    echo [ERROR] vcvars64 not found: %SGRT_VCVARS%
    exit /b 1
)

call "%SGRT_VCVARS%" >nul 2>&1 || ( echo [ERROR] vcvars64 failed & exit /b 1 )
set "PATH=%SGRT_QT_BIN%;%PATH%"

pushd "%SGRT_ROOT%\tests\consumer_qmake" || exit /b 1
call qmake.exe consumer_qmake.pro || ( popd & exit /b 1 )
"%SGRT_JOM%" -j%NUMBER_OF_PROCESSORS% || ( popd & exit /b 1 )

set "PATH=%CD%\build;%PATH%"
build\consumer_qmake.exe
set "RC=%ERRORLEVEL%"
popd

if not "%RC%"=="0" (
    echo [FAIL] consumer_qmake RC=%RC%
    exit /b %RC%
)
echo CONSUMER QMAKE VERIFY OK
exit /b 0
