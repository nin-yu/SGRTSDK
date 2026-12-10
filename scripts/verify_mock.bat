@echo off
setlocal enabledelayedexpansion
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"
if not exist "%SGRT_ROOT%\build\mock\BPSSDK.dll" (
    echo [INFO] mock binaries missing, building
    call "%~dp0build_mock.bat" || exit /b 1
)
set "PATH=%SGRT_ROOT%\build\mock;%SGRT_QT_BIN%;%PATH%"
if not exist "%SGRT_ROOT%\build\mock\logs" mkdir "%SGRT_ROOT%\build\mock\logs"
pushd "%SGRT_ROOT%\build\mock"
BpsSdkTestAppMock.exe --matrix > logs\matrix.json 2> logs\matrix.log
set "RC=%ERRORLEVEL%"
type logs\matrix.log
if not "!RC!"=="0" ( echo [FAIL] mock matrix & popd & exit /b 1 )
BpsSdkTestAppMock.exe --matrix-no-qt > logs\matrix-no-qt.json 2> logs\matrix-no-qt.log
set "RC=%ERRORLEVEL%"
type logs\matrix-no-qt.log
if not "!RC!"=="0" ( echo [FAIL] mock matrix without Qt application & popd & exit /b 1 )
BpsSdkTestAppMock.exe --matrix --format csv > logs\matrix.csv 2> logs\matrix-csv.log
set "RC=!ERRORLEVEL!"
type logs\matrix-csv.log
if not "!RC!"=="0" ( echo [FAIL] mock matrix CSV & popd & exit /b 1 )
BpsSdkTestAppMock.exe --matrix-no-qt --format csv > logs\matrix-no-qt.csv 2> logs\matrix-no-qt-csv.log
set "RC=!ERRORLEVEL!"
type logs\matrix-no-qt-csv.log
if not "!RC!"=="0" ( echo [FAIL] mock matrix CSV without Qt application & popd & exit /b 1 )
py -3 -c "import csv,json,pathlib; [json.loads(pathlib.Path(p).read_text(encoding='utf-8')) for p in ('logs/matrix.json','logs/matrix-no-qt.json')]; rows=[r for p in ('logs/matrix.csv','logs/matrix-no-qt.csv') for r in csv.DictReader(pathlib.Path(p).open(encoding='utf-8',newline=''))]; required={'test','expected','actual','elapsedMs','result','rc'}; assert rows and all(required<=r.keys() and r['result'] in ('PASS','FAIL','SKIP') and int(r['elapsedMs'])>=0 for r in rows), 'invalid matrix CSV'; assert all(r['result']=='PASS' for r in rows), 'matrix CSV contains non-PASS rows'" || ( echo [FAIL] invalid matrix JSON/CSV & popd & exit /b 1 )
BpsSdkTestAppMock.exe --health --mock --format json > logs\health.json 2> logs\health.log
set "RC=!ERRORLEVEL!"
type logs\health.log
if not "!RC!"=="0" ( echo [FAIL] mock health check & popd & exit /b 1 )
py -3 -c "import json,pathlib; rows=json.loads(pathlib.Path('logs/health.json').read_text(encoding='utf-8')); names={r['test'] for r in rows}; assert {'preview','camera-hardware-trigger','projector-trigger','hard-trigger-oneshot','final-state'}<=names; assert all(r['result']=='PASS' for r in rows), rows" || ( echo [FAIL] invalid health JSON & popd & exit /b 1 )
BpsSdkTestAppMock.exe --mock --stress 20 > logs\stress.log 2>&1
set "RC=!ERRORLEVEL!"
type logs\stress.log
if not "!RC!"=="0" ( echo [FAIL] mock session/callback stress & popd & exit /b 1 )
if not exist "%SGRT_ROOT%\docs\acceptance\raw" mkdir "%SGRT_ROOT%\docs\acceptance\raw"
copy /y logs\matrix.csv "%SGRT_ROOT%\docs\acceptance\raw\mock-matrix.csv" >nul || exit /b 1
copy /y logs\matrix-no-qt.csv "%SGRT_ROOT%\docs\acceptance\raw\mock-matrix-no-qt.csv" >nul || exit /b 1
copy /y logs\matrix.json "%SGRT_ROOT%\docs\acceptance\raw\mock-matrix.json" >nul || exit /b 1
copy /y logs\matrix-no-qt.json "%SGRT_ROOT%\docs\acceptance\raw\mock-matrix-no-qt.json" >nul || exit /b 1
copy /y logs\health.json "%SGRT_ROOT%\docs\acceptance\raw\mock-health.json" >nul || exit /b 1
copy /y logs\stress.log "%SGRT_ROOT%\docs\acceptance\raw\mock-stress.log" >nul || exit /b 1
py -3 "%SGRT_ROOT%\examples\python\sgrt_smoke.py" --dll "%SGRT_ROOT%\build\mock\BPSSDK.dll" --mock > logs\python.log 2>&1
set "RC=!ERRORLEVEL!"
type logs\python.log
if not "!RC!"=="0" ( echo [FAIL] Python mock smoke & popd & exit /b 1 )
popd
echo MOCK VERIFY OK
exit /b 0
