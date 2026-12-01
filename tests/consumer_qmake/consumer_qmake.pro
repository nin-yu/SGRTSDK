# ============================================================
# consumer_qmake —— 外部 qmake 工程消费 SGRTSdk 交付包的最小样例
#
# 只依赖 out\SGRTSdk（由 scripts\package_sdk.bat 生成）：
#   include(SGRTSdk.pri)  → 头文件路径、2 个导入库、post-link 复制 DLL
#   #include "SgrtSdk.h"  → 伞头
#
# 构建：cd tests\consumer_qmake && qmake && jom
# 运行：build\consumer_qmake.exe
# ============================================================

QT += core
QT -= gui widgets

TEMPLATE = app
CONFIG += console c++17
CONFIG -= app_bundle

TARGET = consumer_qmake
DESTDIR = $$PWD/build
OBJECTS_DIR = $$OUT_PWD/obj
MOC_DIR = $$OUT_PWD/moc

include($$PWD/../../SGRTSdk.pri)

SOURCES += main.cpp
