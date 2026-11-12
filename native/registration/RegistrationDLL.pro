# ============================================================
# RegistrationDLL.pro — 点云配准算法 DLL（ICP/GICP/NDT）
# 纯 C 接口 (REG_C_API)：句柄式 reg_* 函数，供 C# / Python 调用
#
# 归属：SGRTSdk。本工程只放 C ABI 外壳；算法实现（RegistrationEngine）
# 始终留在 Mono-BPS 的 Shared/RegistrationPanel，单源引用、不复制。
# 产物：SGRTSdk/build/release/RegistrationDLL.dll + RegistrationDLL.lib
#
# Qt 依赖：仅 Qt6Core（引擎源码使用 QDebug），无 GUI。
# ============================================================

QT += core
QT -= gui widgets opengl openglwidgets sql network printsupport

TEMPLATE = lib
CONFIG += dll c++17
CONFIG -= app_bundle

# 导出方向控制
DEFINES += REGDLL_EXPORTS
DEFINES += NOMINMAX _CRT_SECURE_NO_WARNINGS _USE_MATH_DEFINES

# 编译选项（与主项目一致）
QMAKE_CXXFLAGS += /arch:AVX /MP
QMAKE_LFLAGS += /MACHINE:X64

TARGET = RegistrationDLL
DESTDIR = $$PWD/../../build/release
OBJECTS_DIR = $$OUT_PWD/obj
MOC_DIR = $$OUT_PWD/moc

# ── 路径：算法源码始终留在开发平台 Mono-BPS，本工程只编译其引擎实现
#    根路径解析优先级：环境变量 SGRT_MONOBPS_ROOT → 本机默认值 ──
SGRT_MONOBPS_ROOT = $$(SGRT_MONOBPS_ROOT)
isEmpty(SGRT_MONOBPS_ROOT) {
    SGRT_MONOBPS_ROOT = D:/qt/code/aBPS/Mono-BPS
}
REG_ROOT = $$SGRT_MONOBPS_ROOT/Shared/RegistrationPanel

!exists($$REG_ROOT/registration_engine.cpp) {
    error("RegistrationDLL.pro: cannot resolve registration engine (got $$REG_ROOT); set SGRT_MONOBPS_ROOT")
}

INCLUDEPATH += $$REG_ROOT          # registration_engine.h
INCLUDEPATH += $$PWD/../../include/sgrt/registration

# ── 源文件 ──
SOURCES += \
    $$REG_ROOT/registration_engine.cpp \
    c_api/registration_c_api.cpp

HEADERS += \
    $$PWD/../../include/sgrt/registration/RegistrationDLL_exports.h \
    $$REG_ROOT/registration_engine.h \
    $$PWD/../../include/sgrt/registration/registration_c_api.h

# ── Eigen ──
INCLUDEPATH += E:/PCL1.15.1/3rdParty/Eigen/eigen3

# ── FLANN（KdTreeFLANN 依赖） ──
INCLUDEPATH += E:/PCL1.15.1/3rdParty/FLANN/include
INCLUDEPATH += E:/PCL1.15.1/3rdParty/FLANN/include/flann
Debug: {
LIBS += -LE:/PCL1.15.1/3rdParty/FLANN/lib \
    -lflann-gd -lflann_cpp-gd -lflann_cpp_s-gd -lflann_s-gd
}
Release: {
LIBS += -LE:/PCL1.15.1/3rdParty/FLANN/lib \
    -lflann -lflann_cpp -lflann_cpp_s -lflann_s
}

# ── Boost ──
INCLUDEPATH += E:/PCL1.15.1/3rdParty/Boost/include/boost-1_87
Debug: {
LIBS += -LE:/PCL1.15.1/3rdParty/Boost/lib \
    -llibboost_bzip2-vc143-mt-gd-x64-1_87 \
    -llibboost_chrono-vc143-mt-gd-x64-1_87 \
    -llibboost_date_time-vc143-mt-gd-x64-1_87 \
    -llibboost_filesystem-vc143-mt-gd-x64-1_87 \
    -llibboost_iostreams-vc143-mt-gd-x64-1_87 \
    -llibboost_regex-vc143-mt-gd-x64-1_87 \
    -llibboost_system-vc143-mt-gd-x64-1_87 \
    -llibboost_thread-vc143-mt-gd-x64-1_87 \
    -llibboost_zlib-vc143-mt-gd-x64-1_87
}
Release: {
LIBS += -LE:/PCL1.15.1/3rdParty/Boost/lib \
    -llibboost_bzip2-vc143-mt-x64-1_87 \
    -llibboost_chrono-vc143-mt-x64-1_87 \
    -llibboost_date_time-vc143-mt-x64-1_87 \
    -llibboost_filesystem-vc143-mt-x64-1_87 \
    -llibboost_iostreams-vc143-mt-x64-1_87 \
    -llibboost_regex-vc143-mt-x64-1_87 \
    -llibboost_system-vc143-mt-x64-1_87 \
    -llibboost_thread-vc143-mt-x64-1_87 \
    -llibboost_zlib-vc143-mt-x64-1_87
}

# ── PCL（配准全套：registration / filters / search / features / sample_consensus） ──
INCLUDEPATH += E:/PCL1.15.1/include/pcl-1.15
INCLUDEPATH += E:/PCL1.15.1/include/pcl-1.15/pcl
Debug: {
LIBS += -LE:/PCL1.15.1/lib \
    -lpcl_registrationd -lpcl_searchd -lpcl_featuresd -lpcl_sample_consensusd -lpcl_filtersd \
    -lpcl_commond -lpcl_kdtreed -lpcl_iod -lpcl_io_plyd
}
Release: {
LIBS += -LE:/PCL1.15.1/lib \
    -lpcl_registration -lpcl_search -lpcl_features -lpcl_sample_consensus -lpcl_filters \
    -lpcl_common -lpcl_kdtree -lpcl_io -lpcl_io_ply
}

CONFIG(debug, debug|release) {
    QMAKE_CXXFLAGS += /Zi
    QMAKE_LFLAGS += /DEBUG
}
