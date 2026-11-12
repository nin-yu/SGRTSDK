# ─────────────────────────────────────────────────────────────────────────────
# kv_regress —— KvProcessing.dll 与进程内实现的逐帧等价比对
# 依据：docs/sdk_integration_plan.md §9.3-4
#
# 本工程同时：
#   - 把 Trio-Track 的 kv_circle_detector.cpp 编进来（参考实现）
#   - 链接 KvProcessing.lib 走 C 接口（被测对象）
# 二者在同一进程内跑同一批帧并逐字段比对，故无需外部数据集。
#
# 构建：cd native/c_test && qmake kv_regress.pro && jom
# ─────────────────────────────────────────────────────────────────────────────

TEMPLATE = app
TARGET   = kv_regress
CONFIG  += c++17 console
CONFIG  -= qt
CONFIG  -= app_bundle
QT       =

DEFINES += NOMINMAX _CRT_SECURE_NO_WARNINGS _USE_MATH_DEFINES
QMAKE_CXXFLAGS += /arch:AVX /MP

# ── 跨仓引用：算法源在 Trio-Track；SGRT_TRIOTRACK_ROOT 可覆盖，默认同级布局 ──
TRIOTRACK_ROOT = $$(SGRT_TRIOTRACK_ROOT)
isEmpty(TRIOTRACK_ROOT): TRIOTRACK_ROOT = $$PWD/../../../Trio-Track
!exists($$TRIOTRACK_ROOT/engine/perception/kv_circle_detector.cpp) {
    error("Trio-Track algorithm source not found: $$TRIOTRACK_ROOT/engine/perception/kv_circle_detector.cpp")
}

DESTDIR     = $$PWD/../../build/release
OBJECTS_DIR = $$OUT_PWD/obj_regress
MOC_DIR     = $$OUT_PWD/moc_regress

INCLUDEPATH += $$PWD/../../include/sgrt
INCLUDEPATH += $$PWD/../../include/sgrt/kv
INCLUDEPATH += $$TRIOTRACK_ROOT/engine/perception
INCLUDEPATH += D:\opencv\newbuild\install\include

SOURCES += \
    kv_regress.cpp \
    $$TRIOTRACK_ROOT/engine/perception/kv_circle_detector.cpp

# 被测 DLL 的 import lib
LIBS += $$PWD/../../build/release/KvProcessing.lib

LIBS += -LD:\opencv\newbuild\install\x64\vc16\lib \
    -lopencv_core455 -lopencv_imgproc455
