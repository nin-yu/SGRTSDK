@echo off
setlocal
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"

REM Behavior / equivalence check on real kV DICOM series.
REM Data dir priority: command line (passed through) -> SGRT_KV_DATA_DIR -> default dataset.
REM The dataset is large and not committed; if absent this script fails with RC=2.

set "EXE=%SGRT_BUILD_DIR%\kv_realdata.exe"
if not exist "%EXE%" (
    echo [ERROR] missing: %EXE%
    echo run scripts\build_native.bat first
    exit /b 1
)
if not exist "%SGRT_OUT_DIR%\bin\x64\KvProcessing.dll" (
    echo [ERROR] package not found: %SGRT_OUT_DIR%\bin\x64
    echo run scripts\package_sdk.bat first
    exit /b 1
)
set "PATH=%SGRT_OUT_DIR%\bin\x64;%PATH%"

set "ARGS=%*"
if not defined ARGS (
    if defined SGRT_KV_DATA_DIR (
        set "ARGS=--dir %SGRT_KV_DATA_DIR%"
    ) else (
        set "ARGS=--dir D:\qt\code\Trio-Track\build\release\20251024\bps6mm5skv12mm5s\20251024_133639"
    )
)

REM Defaults come from real-data tuning: window level/width dominate, hough-max 20 complements them.
set "TUNED=--wl 800 --ww 500 --hough-max 20"

echo [INFO] kv_realdata %ARGS% %TUNED%
"%EXE%" %ARGS% %TUNED%
set "RC=%ERRORLEVEL%"
if not "%RC%"=="0" (
    echo [FAIL] kv_realdata RC=%RC%
    exit /b %RC%
)

echo KV REALDATA VERIFY OK
exit /b 0
