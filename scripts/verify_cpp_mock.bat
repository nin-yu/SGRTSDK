@echo off
setlocal
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"
where cl >nul 2>&1
if errorlevel 1 (
    if not exist "%SGRT_VCVARS%" (
        echo [ERROR] vcvars64 not found: %SGRT_VCVARS%
        exit /b 1
    )
    call "%SGRT_VCVARS%" >nul 2>&1
    if errorlevel 1 exit /b 1
)
if not exist "%SGRT_ROOT%\build\mock\examples" mkdir "%SGRT_ROOT%\build\mock\examples"
pushd "%SGRT_ROOT%" || exit /b 1
cl /nologo /EHsc /std:c++17 /MD /utf-8 /I include examples\cpp\sgrt_smoke.cpp /link /LIBPATH:build\mock BPSSDK.lib /OUT:build\mock\examples\sgrt_smoke.exe
if errorlevel 1 ( popd & exit /b 1 )
set "PATH=%SGRT_ROOT%\build\mock;%SGRT_QT_BIN%;%PATH%"
build\mock\examples\sgrt_smoke.exe --mock
set "RC=%ERRORLEVEL%"
popd
if not "%RC%"=="0" exit /b %RC%
echo CPP MOCK VERIFY OK
exit /b 0
