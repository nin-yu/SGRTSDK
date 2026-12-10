@echo off
setlocal
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"

call "%~dp0build_native.bat" || exit /b 1
call "%~dp0build_mock.bat" || exit /b 1
call "%~dp0package_sdk.bat" || exit /b 1
call "%~dp0verify_mock.bat" || exit /b 1
call "%~dp0verify_cpp_mock.bat" || exit /b 1
call "%~dp0verify_export.bat" || exit /b 1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0verify_package.ps1" -Dest "%SGRT_OUT_DIR%" -Archive "%SGRT_RELEASE_DIR%\SGRTSdk-1.2.0.zip" -SelfTest || exit /b 1
call "%~dp0verify_native.bat" || exit /b 1
call "%~dp0verify_wpf.bat" || exit /b 1
call "%~dp0verify_consumer.bat" || exit /b 1

echo.
echo VERIFY ALL OK
exit /b 0
