# ============================================================
# BPSSDK.pro — BPS 设备启动 + 重建编排 DLL
#
# 对外唯一 C 边界：bps_c_api.h（纯 C、POD、多订阅者回调）
# 不实现追踪/配准算法；重建走 ReconDLL，设备走 CameraControlDLL /
# ProjectorControlDLL。
#
# 依赖说明：本模块只使用相机的 **C API**（CCM_*/CCS_*），不包含任何
# v2 源码头，因此不需要 QtGui/Widgets——与 CameraControlDLL.pro 的
# `QT += core gui widgets` 不同。
#
# 归属：SGRTSdk。本工程只放编排逻辑 + C ABI 外壳；算法与设备实现
# 始终留在 Mono-BPS，经 .pri 链接其构建产物，不复制源码。
# 产物：SGRTSdk/build/release/BPSSDK.dll + BPSSDK.lib
# ============================================================

QT += core concurrent
QT -= gui widgets opengl openglwidgets sql network printsupport

TEMPLATE = lib
CONFIG += dll c++17 console

DEFINES += BPSDLL_EXPORTS
DEFINES += NOMINMAX _CRT_SECURE_NO_WARNINGS _USE_MATH_DEFINES

QMAKE_CXXFLAGS += /arch:AVX
QMAKE_CXXFLAGS += /MP

TARGET  = BPSSDK
# 版本维护在 BPSSDK.rc，需与 include/sgrt/sgrt_version.h 同步
RC_FILE = BPSSDK.rc
DESTDIR = $$PWD/../../build/release
OBJECTS_DIR = $$OUT_PWD/obj
MOC_DIR = $$OUT_PWD/moc
RCC_DIR = $$OUT_PWD/rcc

INCLUDEPATH += $$PWD
INCLUDEPATH += $$PWD/../../include/sgrt/bps

# ============================================================
# 依赖模块（链接导入库 + 自动复制 DLL；不重复编译源码）
#
# 算法/设备源码始终留在开发平台 Mono-BPS，本工程只引用其构建产物。
# 根路径解析优先级：环境变量 SGRT_MONOBPS_ROOT → 本机默认值。
# 脚本 scripts\_env.bat 会导出该变量；手工构建时也可自行 set。
# ============================================================
SGRT_MONOBPS_ROOT = $$(SGRT_MONOBPS_ROOT)
isEmpty(SGRT_MONOBPS_ROOT) {
    SGRT_MONOBPS_ROOT = D:/qt/code/aBPS/Mono-BPS
}

!exists($$SGRT_MONOBPS_ROOT/Shared/ReconDLL/ReconDLL.pri) {
    error("BPSSDK.pro: cannot resolve Mono-BPS root (got $$SGRT_MONOBPS_ROOT); set SGRT_MONOBPS_ROOT")
}

include($$SGRT_MONOBPS_ROOT/Shared/CameraControl/CameraControlDLL.pri)
include($$SGRT_MONOBPS_ROOT/Shared/ProjectorControl/ProjectorControlDLL.pri)
include($$SGRT_MONOBPS_ROOT/Shared/ReconDLL/ReconDLL.pri)

# ============================================================
# 源文件
# ============================================================
SOURCES += \
    bps_c_api.cpp \
    bps_callback_registry.cpp \
    bps_camera_batch_source.cpp \
    bps_cloud_sink.cpp \
    bps_context.cpp \
    bps_orchestrator.cpp \
    bps_preview.cpp

HEADERS += \
    $$PWD/../../include/sgrt/bps/BPSSDK_exports.h \
    $$PWD/../../include/sgrt/bps/bps_config.h \
    $$PWD/../../include/sgrt/bps/bps_c_api.h \
    bps_callback_registry.h \
    bps_camera_batch_source.h \
    bps_cloud_sink.h \
    bps_context.h \
    bps_contract.h \
    bps_error_store.h \
    bps_orchestrator.h \
    bps_preview.h \
    bps_stats.h

# ============================================================
# 第三方库 —— OpenCV（cv::Mat 帧与 xyzMap；路径与 ReconDLL.pro 一致）
# ============================================================
INCLUDEPATH += D:/opencv/newbuild/install/include
DEPENDPATH  += D:/opencv/newbuild/install/include
Debug:   LIBS += -LD:/opencv/newbuild/install/x64/vc16/lib -lopencv_world455d
Release: LIBS += -LD:/opencv/newbuild/install/x64/vc16/lib -lopencv_world455

# ============================================================
# 第三方库 —— Eigen + PCL（PointCloudT::Ptr 跨接口传递）
# ============================================================
INCLUDEPATH += E:/PCL1.15.1/3rdParty/Eigen/eigen3
INCLUDEPATH += E:/PCL1.15.1/include/pcl-1.15
INCLUDEPATH += E:/PCL1.15.1/include/pcl-1.15/pcl
Debug:   LIBS += -LE:/PCL1.15.1/lib -lpcl_commond
Release: LIBS += -LE:/PCL1.15.1/lib -lpcl_common

# ============================================================
# 第三方库 —— Boost（PCL 依赖）
# ============================================================
INCLUDEPATH += E:/PCL1.15.1/3rdParty/Boost/include/boost-1_87
Debug: LIBS += -LE:/PCL1.15.1/3rdParty/Boost/lib \
    -llibboost_filesystem-vc143-mt-gd-x64-1_87 \
    -llibboost_system-vc143-mt-gd-x64-1_87 \
    -llibboost_thread-vc143-mt-gd-x64-1_87 \
    -llibboost_date_time-vc143-mt-gd-x64-1_87 \
    -llibboost_chrono-vc143-mt-gd-x64-1_87 \
    -llibboost_atomic-vc143-mt-gd-x64-1_87
Release: LIBS += -LE:/PCL1.15.1/3rdParty/Boost/lib \
    -llibboost_filesystem-vc143-mt-x64-1_87 \
    -llibboost_system-vc143-mt-x64-1_87 \
    -llibboost_thread-vc143-mt-x64-1_87 \
    -llibboost_date_time-vc143-mt-x64-1_87 \
    -llibboost_chrono-vc143-mt-x64-1_87 \
    -llibboost_atomic-vc143-mt-x64-1_87
