# ─────────────────────────────────────────────────────────────────────────────
# KvProcessing.dll —— kV 标记球检测/跟踪 SDK
#
# 归属：SGRTSdk（打包/交付仓库）。本工程只做 C ABI 外壳与构建；
#       算法源在 Trio-Track，单源引用、不复制、不修改。
# 依据：docs/sdk_integration_plan.md §4 / §9.1
#
# 硬约束：
#   - 不得依赖 Qt → QT 清空，导出面只有 extern "C"
#   - 独立工程：不挂进任何主程序 SUBDIRS
#
# 构建：
#   cd native/kv_processing && qmake kv_processing.pro && jom
#   产物：SGRTSdk/build/release/KvProcessing.dll + KvProcessing.lib
# ─────────────────────────────────────────────────────────────────────────────

TEMPLATE = lib
TARGET   = KvProcessing
CONFIG  += c++17 dll
CONFIG  -= app_bundle

# ── 必须无 Qt 依赖 ──
QT       =
QT      -= core gui

DEFINES += TT_SDK_EXPORTS NOMINMAX _CRT_SECURE_NO_WARNINGS _USE_MATH_DEFINES
QMAKE_CXXFLAGS += /arch:AVX /MP

# ── 跨仓引用：算法源在 Trio-Track；SGRT_TRIOTRACK_ROOT 可覆盖，默认同级布局 ──
TRIOTRACK_ROOT = $$(SGRT_TRIOTRACK_ROOT)
isEmpty(TRIOTRACK_ROOT): TRIOTRACK_ROOT = $$PWD/../../../Trio-Track
!exists($$TRIOTRACK_ROOT/engine/perception/kv_circle_detector.cpp) {
    error("Trio-Track algorithm source not found: $$TRIOTRACK_ROOT/engine/perception/kv_circle_detector.cpp")
}

# ── 输出 ──
DESTDIR     = $$PWD/../../build/release
OBJECTS_DIR = $$OUT_PWD/obj
MOC_DIR     = $$OUT_PWD/moc
RCC_DIR     = $$OUT_PWD/rcc

# ── 头文件路径 ──
INCLUDEPATH += $$PWD/../../include/sgrt
INCLUDEPATH += $$PWD/../../include/sgrt/kv
INCLUDEPATH += $$TRIOTRACK_ROOT/engine/perception

# ── 源：C 外壳 + 单源引用的算法实现 ──
SOURCES += \
    kv_api.cpp \
    $$TRIOTRACK_ROOT/engine/perception/kv_circle_detector.cpp

HEADERS += \
    $$PWD/../../include/sgrt/kv/kv_api.h \
    $$PWD/../../include/sgrt/common/triotrack_sdk_common.h \
    $$TRIOTRACK_ROOT/engine/perception/kv_circle_detector.h

# ── OpenCV（与 Trio-Track 同路径；本 SDK 只需 core + imgproc）──
INCLUDEPATH += D:\opencv\newbuild\install\include
LIBS += -LD:\opencv\newbuild\install\x64\vc16\lib \
    -lopencv_core455 -lopencv_imgproc455
