@echo off
setlocal
chcp 65001 >nul 2>&1

call "%~dp0build_native.bat" || exit /b 1
call "%~dp0package_sdk.bat" || exit /b 1
call "%~dp0verify_native.bat" || exit /b 1
call "%~dp0verify_wpf.bat" || exit /b 1
call "%~dp0verify_consumer.bat" || exit /b 1

echo.
echo VERIFY ALL OK
exit /b 0
