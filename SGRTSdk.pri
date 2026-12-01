# ============================================================
# SGRTSdk.pri — SGRTSdk 消费方接入契约
#
# 指向「打包产物」目录 out\SGRTSdk（由 scripts\package_sdk.bat 生成），
# 不依赖 Mono-BPS 源码树，因此外部程序只需拿到 out\SGRTSdk 即可。
#
# 用法（调用方 .pro 中）：
#   include(D:/qt/code/SGRTSdk/SGRTSdk.pri)
#
# 提供：
#   - 头文件：include\sgrt\ 下的公共 C 头树（伞头 SgrtSdk.h，按 bps\ registration\ kv\ 分目录）
#   - 导入库：lib\ 下的 BPSSDK.lib / RegistrationDLL.lib
#   - DLL 自动复制：QMAKE_POST_LINK 把 bin\core\*.dll、bin\driver\*.dll 及
#     bin\core\platforms\ 复制到输出目录（SGRTSDK_NO_DRIVER=1 可跳过驱动层）
#
# 可覆盖：SGRTSDK_OUT（默认 = 本 .pri 所在目录\out\SGRTSdk）
# ============================================================

SGRTSDK_PRI_DIR = $$absolute_path($$PWD)
isEmpty(SGRTSDK_OUT) {
    SGRTSDK_OUT = $$SGRTSDK_PRI_DIR/out/SGRTSdk
}

!exists($$SGRTSDK_OUT/include) {
    error("SGRTSdk.pri: package not found at $$SGRTSDK_OUT; run scripts\\package_sdk.bat first")
}

!exists($$SGRTSDK_OUT/bin/core/BPSSDK.dll) {
    error("SGRTSdk.pri: bin/core/BPSSDK.dll not found under $$SGRTSDK_OUT; run scripts\\package_sdk.bat first")
}

# include 让 #include "sgrt/SgrtSdk.h" 可用；
# include/sgrt 让模块头内部的 "common/..." 与伞头的扁平包含都可用。
INCLUDEPATH += $$SGRTSDK_OUT/include
INCLUDEPATH += $$SGRTSDK_OUT/include/sgrt
DEPENDPATH  += $$SGRTSDK_OUT/include
DEPENDPATH  += $$SGRTSDK_OUT/include/sgrt

LIBS += -L$$SGRTSDK_OUT/lib -lBPSSDK -lRegistrationDLL

win32 {
    SGRTSDK_CORE   = $$SGRTSDK_OUT/bin/core
    SGRTSDK_DRIVER = $$SGRTSDK_OUT/bin/driver

    isEmpty(DESTDIR) {
        SGRTSDK_TARGET_DIR = $$OUT_PWD
    } else {
        SGRTSDK_TARGET_DIR = $$DESTDIR
    }

    # 驱动层默认随包复制；纯离线重建（不接相机）可传 SGRTSDK_NO_DRIVER=1 跳过
    isEmpty(SGRTSDK_NO_DRIVER) {
        SGRTSDK_NO_DRIVER = 0
    }

    SGRTSDK_COPY_CMD = \
        $$quote(cmd /c if exist $$shell_path($$SGRTSDK_CORE/BPSSDK.dll) copy /Y $$shell_path($$SGRTSDK_CORE/*.dll) $$shell_path($$SGRTSDK_TARGET_DIR) >nul) $$escape_expand(\\n\\t) \
        $$quote(cmd /c if exist $$shell_path($$SGRTSDK_CORE/platforms/qwindows.dll) xcopy /Y /I /E $$shell_path($$SGRTSDK_CORE/platforms) $$shell_path($$SGRTSDK_TARGET_DIR/platforms) >nul) $$escape_expand(\\n\\t)

    !equals(SGRTSDK_NO_DRIVER, 1) {
        SGRTSDK_COPY_CMD += \
            $$quote(cmd /c if exist $$shell_path($$SGRTSDK_DRIVER/*.dll) copy /Y $$shell_path($$SGRTSDK_DRIVER/*.dll) $$shell_path($$SGRTSDK_TARGET_DIR) >nul) $$escape_expand(\\n\\t)
    }

    QMAKE_POST_LINK += $$SGRTSDK_COPY_CMD
}
