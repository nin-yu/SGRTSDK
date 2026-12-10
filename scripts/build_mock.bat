@echo off
setlocal enabledelayedexpansion
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"
if not exist "%SGRT_VCVARS%" ( echo [ERROR] vcvars64 missing & exit /b 1 )
call "%SGRT_VCVARS%" >nul 2>&1 || exit /b 1
set "PATH=%SGRT_QT_BIN%;%PATH%"
if not exist "%SGRT_ROOT%\build\mock" mkdir "%SGRT_ROOT%\build\mock"
set "MOCK_MAKE=nmake /NOLOGO"
if exist "%SGRT_JOM%" set "MOCK_MAKE="%SGRT_JOM%" -j%NUMBER_OF_PROCESSORS%"
cd /d "%SGRT_ROOT%\native\bps\mock" || exit /b 1
call qmake.exe BPSSDKMock.pro || exit /b 1
%MOCK_MAKE% || exit /b 1
cd /d "%SGRT_ROOT%\tests\mock" || exit /b 1
call qmake.exe BPSSDKMockTest.pro || exit /b 1
%MOCK_MAKE% || exit /b 1
if not exist "%SGRT_QT_BIN%\Qt6Core.dll" (
    echo [ERROR] Qt6Core.dll missing: %SGRT_QT_BIN%
    exit /b 1
)
copy /y "%SGRT_QT_BIN%\Qt6Core.dll" "%SGRT_ROOT%\build\mock\Qt6Core.dll" >nul || exit /b 1
echo MOCK BUILD OK: %SGRT_ROOT%\build\mock
exit /b 0
