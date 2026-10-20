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
call :need "%BIN%\KvProcessing.dll" || exit /b 1
call :need "%BIN%\KvProcessing.lib" || exit /b 1
call :need "%BIN%\ReconDLL.dll" || exit /b 1
call :need "%BIN%\CameraControlDLL.dll" || exit /b 1
call :need "%BIN%\ProjectorControlDLL.dll" || exit /b 1

if exist "%DEST%" rmdir /s /q "%DEST%"
mkdir "%DEST%\bin\x64" || exit /b 1
mkdir "%DEST%\include" || exit /b 1
mkdir "%DEST%\lib" || exit /b 1

echo === [1/5] SDK binaries ===
for %%F in (
    "%BIN%\BPSSDK.dll"
    "%BIN%\RegistrationDLL.dll"
    "%BIN%\KvProcessing.dll"
    "%BIN%\ReconDLL.dll"
    "%BIN%\CameraControlDLL.dll"
    "%BIN%\ProjectorControlDLL.dll"
) do (
    copy /y %%F "%DEST%\bin\x64\" >nul || goto :fail
)

echo === [2/5] Third-party runtime ===
for %%F in (opencv_world455.dll opencv_core455.dll opencv_imgproc455.dll) do call :copy_from "%SGRT_OPENCV_BIN%" "%%F" "OpenCV"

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

echo === [3/5] Vendor camera runtime ===
if not exist "%SGRT_IMV_BIN%" (
    echo [ERROR] IMV runtime missing: %SGRT_IMV_BIN%
    goto :fail
)
if not exist "%SGRT_HIK_BIN%" (
    echo [ERROR] Hikvision runtime missing: %SGRT_HIK_BIN%
    goto :fail
)
copy /y "%SGRT_IMV_BIN%\*.dll" "%DEST%\bin\x64\" >nul || goto :fail
copy /y "%SGRT_HIK_BIN%\*.dll" "%DEST%\bin\x64\" >nul || goto :fail

echo === [4/5] Qt runtime (Core/Gui/Widgets + platform plugin) ===
REM CameraControlDLL imports Qt6Core + Qt6Gui + Qt6Widgets.
REM BPSSDK / ReconDLL / RegistrationDLL / KvProcessing only need Qt6Core
REM (RegistrationDLL engine uses QDebug; Qt6Core cannot be dropped without touching algorithm source).
for %%F in (Qt6Core.dll Qt6Gui.dll Qt6Widgets.dll) do call :copy_from "%SGRT_QT_BIN%" "%%F" "Qt"
if exist "%SGRT_QT_BIN%\..\plugins\platforms\qwindows.dll" (
    mkdir "%DEST%\bin\x64\platforms" >nul 2>&1
    copy /y "%SGRT_QT_BIN%\..\plugins\platforms\qwindows.dll" "%DEST%\bin\x64\platforms\" >nul
) else (
    echo [WARN] qwindows.dll not found
)

echo === [5/5] Public headers, import libraries, manifest ===
for %%F in (bps_c_api.h bps_config.h BPSSDK_exports.h) do (
    copy /y "%SGRT_SDK_BPS_DIR%\%%F" "%DEST%\include\" >nul || goto :fail
)
copy /y "%SGRT_SDK_REG_DIR%\RegistrationDLL_exports.h" "%DEST%\include\" >nul || goto :fail
copy /y "%SGRT_SDK_REG_DIR%\c_api\registration_c_api.h" "%DEST%\include\" >nul || goto :fail
copy /y "%SGRT_SDK_KV_DIR%\kv_api.h" "%DEST%\include\" >nul || goto :fail
copy /y "%SGRT_NATIVE_DIR%\common\triotrack_sdk_common.h" "%DEST%\include\" >nul || goto :fail

copy /y "%BIN%\BPSSDK.lib" "%DEST%\lib\" >nul || goto :fail
copy /y "%BIN%\RegistrationDLL.lib" "%DEST%\lib\" >nul || goto :fail
copy /y "%BIN%\KvProcessing.lib" "%DEST%\lib\" >nul || goto :fail

> "%DEST%\VERSION.txt" echo SGRTSdk package
>> "%DEST%\VERSION.txt" echo built: %DATE% %TIME%
call :commit "%SGRT_ROOT%" "sgrtsdk"
call :commit "%SGRT_MONOBPS_ROOT%" "monobps"
call :commit "%SGRT_TRIOTRACK_ROOT%" "triotrack"

echo.
echo PACKAGE OK: %DEST%
echo   bin\x64  runtime DLLs
echo   include  public C headers
echo   lib      import libraries
exit /b 0

:copy_from
if exist "%~1\%~2" (
    copy /y "%~1\%~2" "%DEST%\bin\x64\" >nul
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
