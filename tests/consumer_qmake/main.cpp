// 验证外部工程只需 SGRTSdk.pri + include/sgrt 即可编译、链接两个模块。

#include "SgrtSdk.h"

#include <cstdio>

int main()
{
    const int bpsAbi = bps_abi_version();
    const int regAbi = reg_abi_version();

    std::printf("SGRTSdk ABI: bps=%d reg=%d (expected bps=1 reg=2)\n", bpsAbi, regAbi);

    char version[64] = {0};
    bpsSdkVersion(version, static_cast<int>(sizeof(version)));
    std::printf("BPSSDK version: %s\n", version);

    if (bpsAbi != 1 || regAbi != 2) {
        std::printf("FAIL: ABI mismatch\n");
        return 1;
    }

    std::printf("PASS: qmake consumer OK\n");
    return 0;
}
