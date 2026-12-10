@echo off
setlocal
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"

if not exist "%SGRT_ROOT%\build\verify" mkdir "%SGRT_ROOT%\build\verify"
set "LOG=%SGRT_ROOT%\build\verify\cloud-export-smoke.log"

dotnet run --project "%SGRT_ROOT%\tests\dotnet\CloudExporterSmoke\CloudExporterSmoke.csproj" -c Release > "%LOG%" 2>&1
set "RC=%ERRORLEVEL%"
type "%LOG%"
if not "%RC%"=="0" exit /b %RC%
echo CLOUD EXPORT VERIFY OK
exit /b 0
