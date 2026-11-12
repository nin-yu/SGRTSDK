# ============================================================
# BpsSdkTestApp.pro — BPSSDK 控制台验证程序（无 GUI）
#
# 用于 P1 验收：枚举 → bpsCreate → bpsLoadCalibration → bpsStartRecon(OneShot)
#              → 收点云回调 → bpsStopRecon → bpsDestroy
#
# 默认不进入 Qt 事件循环（不调用 app.exec()），以验证点云回调确实不经
# 队列信号即可送达；加 --with-event-loop 可对比另一种形态。
# ============================================================

QT += core
QT -= gui widgets opengl openglwidgets sql network printsupport

TEMPLATE = app
CONFIG += console c++17
CONFIG -= app_bundle

TARGET = BpsSdkTestApp
DESTDIR = $$PWD/../../../build/release
OBJECTS_DIR = $$OUT_PWD/obj
MOC_DIR = $$OUT_PWD/moc

# ── 构建期消费者：直接链接 build\release 的 BPSSDK 产物，并引入三个依赖
#    模块的 .pri（其导入库 + DLL 自动复制到 DESTDIR）。外部调用方应改用
#    仓库根目录的 SGRTSdk.pri，链接 out\SGRTSdk 的打包产物。──
SGRT_MONOBPS_ROOT = $$(SGRT_MONOBPS_ROOT)
isEmpty(SGRT_MONOBPS_ROOT) {
    SGRT_MONOBPS_ROOT = D:/qt/code/aBPS/Mono-BPS
}
!exists($$SGRT_MONOBPS_ROOT/Shared/ReconDLL/ReconDLL.pri) {
    error("BpsSdkTestApp.pro: cannot resolve Mono-BPS root (got $$SGRT_MONOBPS_ROOT)")
}

INCLUDEPATH += $$PWD/../../../include/sgrt/bps
LIBS += -L$$DESTDIR -lBPSSDK

include($$SGRT_MONOBPS_ROOT/Shared/CameraControl/CameraControlDLL.pri)
include($$SGRT_MONOBPS_ROOT/Shared/ProjectorControl/ProjectorControlDLL.pri)
include($$SGRT_MONOBPS_ROOT/Shared/ReconDLL/ReconDLL.pri)

SOURCES += main.cpp
