# ─────────────────────────────────────────────────────────────────────────────
# test_kv —— KvProcessing.dll 的纯 C（C ABI）冒烟测试
# 依据：docs/sdk_integration_plan.md §9.3-1
#   .c 源由 MSVC 以 C 编译（不加任何 C++ 扩展），证明 ABI 可被 C / C# 直接消费
# 构建：cd native/c_test && qmake test_kv.pro && jom
# ─────────────────────────────────────────────────────────────────────────────

TEMPLATE = app
TARGET   = test_kv
CONFIG  += console
CONFIG  -= qt            # 本测试不依赖 Qt
QT       =

DEFINES += NOMINMAX _CRT_SECURE_NO_WARNINGS

# 与 SDK 产物同目录，便于运行时直接找到 KvProcessing.dll 与 opencv DLL
DESTDIR     = $$PWD/../../build/release
OBJECTS_DIR = $$OUT_PWD/obj
MOC_DIR     = $$OUT_PWD/moc

INCLUDEPATH += $$PWD/../../include/sgrt
INCLUDEPATH += $$PWD/../../include/sgrt/kv

SOURCES += test_kv.c

# 直接引 import lib（绝对路径，避免 -L/-l 在含空格路径下的转义问题）
LIBS += $$PWD/../../build/release/KvProcessing.lib
