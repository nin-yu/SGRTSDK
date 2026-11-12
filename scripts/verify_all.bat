@echo off
setlocal
chcp 65001 >nul 2>&1

call "%~dp0build_native.bat" || exit /b 1
call "%~dp0package_sdk.bat" || exit /b 1
call "%~dp0verify_native.bat" || exit /b 1
call "%~dp0verify_wpf.bat" || exit /b 1
call "%~dp0verify_consumer.bat" || exit /b 1

if defined SGRT_KV_DATA_DIR (
    call "%~dp0verify_kv_realdata.bat" || exit /b 1
) else (
    echo [SKIP] verify_kv_realdata: SGRT_KV_DATA_DIR not set
)

echo.
echo VERIFY ALL OK
exit /b 0
