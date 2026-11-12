# ─────────────────────────────────────────────────────────────────────────────
# kv_realdata —— 真实 kV DICOM 序列上的 SDK 行为与等价性测试
#
# 依据：docs/sdk_integration_plan.md §9.3-4（同等价要求，但用真实数据）
#
# 本工程同时：
#   - 链接 KvProcessing.lib 走 C 接口（被测对象）
#   - 把同一份 kv_circle_detector.cpp 编进来（同帧参考实现）
#   - 复用 Trio-Track 的 tools/image_sender/dicom_sender/dicom_reader.* 解 DICOM
#
# 构建：cd native/c_test && qmake kv_realdata.pro && jom
# 运行：build/release/kv_realdata.exe --dir <dcm_dir> [--csv out.csv]
# ─────────────────────────────────────────────────────────────────────────────

TEMPLATE = app
TARGET   = kv_realdata
CONFIG  += c++17 console
CONFIG  -= app_bundle
QT      += core gui

DEFINES += NOMINMAX _CRT_SECURE_NO_WARNINGS _USE_MATH_DEFINES
QMAKE_CXXFLAGS += /arch:AVX /MP

# ── 跨仓引用：算法源与 DICOM 解析器均在 Trio-Track；默认同级布局 ──
TRIOTRACK_ROOT = $$(SGRT_TRIOTRACK_ROOT)
isEmpty(TRIOTRACK_ROOT): TRIOTRACK_ROOT = $$PWD/../../../Trio-Track
!exists($$TRIOTRACK_ROOT/engine/perception/kv_circle_detector.cpp) {
    error("Trio-Track algorithm source not found: $$TRIOTRACK_ROOT/engine/perception/kv_circle_detector.cpp")
}

DESTDIR     = $$PWD/../../build/release
OBJECTS_DIR = $$OUT_PWD/obj_realdata
MOC_DIR     = $$OUT_PWD/moc_realdata

INCLUDEPATH += $$PWD/../../include/sgrt
INCLUDEPATH += $$PWD/../../include/sgrt/kv
INCLUDEPATH += $$TRIOTRACK_ROOT/engine/perception
INCLUDEPATH += $$TRIOTRACK_ROOT/tools/image_sender/dicom_sender
INCLUDEPATH += D:\opencv\newbuild\install\include

SOURCES += \
    kv_realdata.cpp \
    $$TRIOTRACK_ROOT/engine/perception/kv_circle_detector.cpp \
    $$TRIOTRACK_ROOT/tools/image_sender/dicom_sender/dicom_reader.cpp

HEADERS += \
    $$TRIOTRACK_ROOT/tools/image_sender/dicom_sender/dicom_reader.h

# 被测 DLL 的 import lib
LIBS += $$PWD/../../build/release/KvProcessing.lib

LIBS += -LD:\opencv\newbuild\install\x64\vc16\lib \
    -lopencv_core455 -lopencv_imgproc455
