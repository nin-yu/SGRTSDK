@echo off
setlocal enabledelayedexpansion
chcp 65001 >nul 2>&1
call "%~dp0_env.bat"

set "BIN=%SGRT_BUILD_DIR%"
set "DEST=%SGRT_OUT_DIR%"

call :need "%BIN%\BPSSDK.dll" || exit /b 1
call :need "%BIN%\BPSSDK.lib" || exit /b 1
call :need "%BIN%\RegistrationDLL.dll" || exit /b 1
call :need "%BIN%\RegistrationDLL.lib" || exit /b 1
REM RegistrationDLL.dll 由 Mono-BPS 构建（算法 + C ABI 同一产物），经 build_native.bat 收集到本目录
call :need "%BIN%\ReconDLL.dll" || exit /b 1
call :need "%BIN%\CameraControlDLL.dll" || exit /b 1
call :need "%BIN%\ProjectorControlDLL.dll" || exit /b 1

if exist "%DEST%" rmdir /s /q "%DEST%"
REM Two runtime layers:
REM   bin\core   - SDK DLLs + their algorithm runtime (OpenCV/PCL/VTK/Qt). Always required.
REM   bin\driver - Camera vendor runtime (Hikvision MVS / GenICam, IMV). Required only
REM                when a physical device is attached; pure offline recon can skip it.
mkdir "%DEST%\bin\core" || exit /b 1
mkdir "%DEST%\bin\driver" || exit /b 1
mkdir "%DEST%\include" || exit /b 1
mkdir "%DEST%\lib" || exit /b 1

echo === [1/7] SDK binaries ===
for %%F in (
    "%BIN%\BPSSDK.dll"
    "%BIN%\RegistrationDLL.dll"
    "%BIN%\ReconDLL.dll"
    "%BIN%\CameraControlDLL.dll"
    "%BIN%\ProjectorControlDLL.dll"
) do (
    copy /y %%F "%DEST%\bin\core\" >nul || goto :fail
)

echo === [2/7] Third-party runtime ===
REM opencv_world is self-contained; no separate core/imgproc runtime is needed.
call :copy_from "%SGRT_OPENCV_BIN%" "opencv_world455.dll" "OpenCV"

REM ReconDLL: pcl_common + pcl_io (+ pcl_io_ply)
REM RegistrationDLL: pcl_registration/search/features/filters/kdtree
for %%F in (
    pcl_common.dll pcl_io.dll pcl_io_ply.dll
    pcl_registration.dll pcl_search.dll pcl_features.dll
    pcl_filters.dll pcl_kdtree.dll
) do call :copy_from "%SGRT_PCL_BIN%" "%%F" "PCL"

REM VTK: exactly the 10 DLLs pcl_io imports (not the whole 160-file bin)
for %%F in (
    vtkCommonCore-9.4.dll vtkCommonDataModel-9.4.dll vtkCommonExecutionModel-9.4.dll
    vtkIOCore-9.4.dll vtkIOGeometry-9.4.dll vtkIOImage-9.4.dll
    vtkIOLegacy-9.4.dll vtkIOPLY-9.4.dll vtkImagingCore-9.4.dll vtksys-9.4.dll
) do call :copy_from "%SGRT_PCL_3RD%\VTK\bin" "%%F" "VTK"

call :copy_from "%SGRT_OPENNI2_BIN%" "OpenNI2.dll" "OpenNI2"
call :copy_from "%SGRT_VC_REDIST%" "vcomp140.dll" "OpenMP"

echo === [3/7] Vendor camera runtime -^> bin\driver ===
if not exist "%SGRT_IMV_BIN%" (
    echo [ERROR] IMV runtime missing: %SGRT_IMV_BIN%
    goto :fail
)
if not exist "%SGRT_HIK_BIN%" (
    echo [ERROR] Hikvision runtime missing: %SGRT_HIK_BIN%
    goto :fail
)
REM Kept out of bin\core on purpose: these are vendor blobs (plus their old VC2010/2013
REM CRTs) that no offline-recon consumer needs, and they are the main source of
REM OpenCV/Qt version collisions in host applications.
copy /y "%SGRT_IMV_BIN%\*.dll" "%DEST%\bin\driver\" >nul || goto :fail
copy /y "%SGRT_HIK_BIN%\*.dll" "%DEST%\bin\driver\" >nul || goto :fail

echo === [4/7] Qt runtime (Core/Gui/Widgets + platform plugin) ===
REM CameraControlDLL imports Qt6Core + Qt6Gui + Qt6Widgets.
REM BPSSDK / ReconDLL / RegistrationDLL only need Qt6Core
REM (RegistrationDLL engine uses QDebug; Qt6Core cannot be dropped without touching algorithm source).
for %%F in (Qt6Core.dll Qt6Gui.dll Qt6Widgets.dll) do call :copy_from "%SGRT_QT_BIN%" "%%F" "Qt"
if exist "%SGRT_QT_BIN%\..\plugins\platforms\qwindows.dll" (
    mkdir "%DEST%\bin\core\platforms" >nul 2>&1
    copy /y "%SGRT_QT_BIN%\..\plugins\platforms\qwindows.dll" "%DEST%\bin\core\platforms\" >nul
) else (
    echo [WARN] qwindows.dll not found
)

echo === [5/7] Public headers + import libraries + managed + examples/docs/licenses ===
if not exist "%SGRT_INCLUDE_DIR%\SgrtSdk.h" (
    echo [ERROR] public header tree missing: %SGRT_INCLUDE_DIR%
    goto :fail
)
xcopy /E /I /Y "%SGRT_INCLUDE_DIR%" "%DEST%\include\sgrt" >nul || goto :fail

REM RegistrationDLL public C headers are NOT maintained in this repo: the algorithm and
REM the C ABI shell are both built by Mono-BPS, so the headers live with that source.
REM This step only re-lays them out into the delivery include\sgrt\registration (single source,
REM no second copy kept in the repo). Keep these lines ASCII: cmd + chcp 65001 truncates
REM long multi-byte REM lines and tries to execute the tail as a command.
if not exist "%SGRT_REG_SRC_DIR%\c_api\registration_c_api.h" (
    echo [ERROR] registration headers missing: %SGRT_REG_SRC_DIR%\c_api
    goto :fail
)
mkdir "%DEST%\include\sgrt\registration" >nul 2>&1
copy /y "%SGRT_REG_SRC_DIR%\c_api\registration_c_api.h" "%DEST%\include\sgrt\registration\" >nul || goto :fail
copy /y "%SGRT_REG_SRC_DIR%\c_api\RegistrationDLL_exports.h" "%DEST%\include\sgrt\registration\" >nul || goto :fail

copy /y "%BIN%\BPSSDK.lib" "%DEST%\lib\" >nul || goto :fail
copy /y "%BIN%\RegistrationDLL.lib" "%DEST%\lib\" >nul || goto :fail

REM Consumer contract file: not built, but integrators need it next to the package.
copy /y "%SGRT_ROOT%\SGRTSdk.pri" "%DEST%\SGRTSdk.pri" >nul || goto :fail

set "MANAGED=%SGRT_MANAGED_OUT%"
if not exist "%MANAGED%\SgrtSdk\bin\Release\net8.0\SgrtSdk.dll" (
    echo [ERROR] managed DLL missing - run scripts\build_native.bat first
    goto :fail
)
if not exist "%MANAGED%\SgrtSdk.Wpf\bin\Release\net8.0-windows\SgrtSdk.Wpf.dll" (
    echo [ERROR] managed WPF DLL missing - run scripts\build_native.bat first
    goto :fail
)
mkdir "%DEST%\lib\net8.0-windows" >nul 2>&1
copy /y "%MANAGED%\SgrtSdk\bin\Release\net8.0\SgrtSdk.dll" "%DEST%\lib\net8.0-windows\" >nul || goto :fail
copy /y "%MANAGED%\SgrtSdk\bin\Release\net8.0\SgrtSdk.xml" "%DEST%\lib\net8.0-windows\" >nul
copy /y "%MANAGED%\SgrtSdk\bin\Release\net8.0\SgrtSdk.pdb" "%DEST%\lib\net8.0-windows\" >nul
copy /y "%MANAGED%\SgrtSdk.Wpf\bin\Release\net8.0-windows\SgrtSdk.Wpf.dll" "%DEST%\lib\net8.0-windows\" >nul || goto :fail
copy /y "%MANAGED%\SgrtSdk.Wpf\bin\Release\net8.0-windows\SgrtSdk.Wpf.xml" "%DEST%\lib\net8.0-windows\" >nul
copy /y "%MANAGED%\SgrtSdk.Wpf\bin\Release\net8.0-windows\SgrtSdk.Wpf.pdb" "%DEST%\lib\net8.0-windows\" >nul

if exist "%SGRT_ROOT%\examples" (
    robocopy "%SGRT_ROOT%\examples" "%DEST%\examples" /E /XD bin obj /NFL /NDL /NJH /NJS /NP >nul
    if errorlevel 8 goto :fail
)
if exist "%SGRT_ROOT%\docs" (
    robocopy "%SGRT_ROOT%\docs" "%DEST%\docs" /E /NFL /NDL /NJH /NJS /NP >nul
    if errorlevel 8 goto :fail
)
if exist "%SGRT_ROOT%\licenses" (
    robocopy "%SGRT_ROOT%\licenses" "%DEST%\licenses" /E /NFL /NDL /NJH /NJS /NP >nul
    if errorlevel 8 goto :fail
)

echo === [6/7] manifest ===
set /a CORE_N=0
if exist "%DEST%\bin\core\*.dll" for %%F in ("%DEST%\bin\core\*.dll") do set /a CORE_N+=1
set /a DRIVER_N=0
if exist "%DEST%\bin\driver\*.dll" for %%F in ("%DEST%\bin\driver\*.dll") do set /a DRIVER_N+=1

> "%DEST%\VERSION.txt" echo SGRTSdk package
>> "%DEST%\VERSION.txt" echo built: %DATE% %TIME%
>> "%DEST%\VERSION.txt" echo managed: 1.1.0
>> "%DEST%\VERSION.txt" echo sgrt abi: 1
>> "%DEST%\VERSION.txt" echo bps abi: 1
>> "%DEST%\VERSION.txt" echo reg abi: 2
>> "%DEST%\VERSION.txt" echo bin\core dlls: %CORE_N%
>> "%DEST%\VERSION.txt" echo bin\driver dlls: %DRIVER_N%
call :commit "%SGRT_ROOT%" "sgrtsdk"
call :commit "%SGRT_MONOBPS_ROOT%" "monobps"

echo === [7/7] manifest.json + release archive ===
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0make_manifest.ps1" -Dest "%DEST%" -Root "%SGRT_ROOT%" -ReleaseDir "%SGRT_RELEASE_DIR%"
if errorlevel 1 goto :fail

echo.
echo PACKAGE OK: %DEST%
echo   bin\core              %CORE_N% DLLs  SDK + OpenCV/PCL/VTK/Qt runtime (always)
echo   bin\driver            %DRIVER_N% DLLs  camera vendor runtime (skip for offline recon)
echo   include\sgrt          public C headers (umbrella: SgrtSdk.h)
echo   lib                   import libraries
echo   lib\net8.0-windows    SgrtSdk.dll + SgrtSdk.Wpf.dll
echo   examples docs licenses
echo.
echo deployment: add BOTH bin\core and bin\driver to PATH, or copy both next to the host exe.
echo full per-DLL breakdown: docs\dependencies.md
exit /b 0

:copy_from
if exist "%~1\%~2" (
    copy /y "%~1\%~2" "%DEST%\bin\core\" >nul
) else (
    echo [WARN] missing %~3: %~1\%~2
)
exit /b 0

:commit
for /f "delims=" %%H in ('git -C "%~1" rev-parse --short HEAD 2^>nul') do >> "%DEST%\VERSION.txt" echo %~2: %%H
exit /b 0

:fail
echo [ERROR] package failed
exit /b 1

:need
if not exist "%~1" (
    echo [ERROR] missing: %~1
    exit /b 1
)
exit /b 0
