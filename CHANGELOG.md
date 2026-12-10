# Changelog

## 1.2.0

### 公共接口与托管绑定

- BPS ABI 升为 **2**；包版本为 1.2.0，公共头、BPS、Registration ABI 独立为 `sgrt=1 / bps=2 / reg=2`。
- 新增 V2 相机/投影仪参数快照与设备、健康状态接口；快照使用 `validFields` / `appliedFields` / `capabilities`，不伪装硬件回读或对不支持能力静默成功。
- BPS 函数返回码统一为 `-1..-10`；状态、警告与错误事件保留正值 `1001..1006 / 2001 / 2002 / 3001..3005`。
- 新增同步 `bpsCaptureOneShot` / `bpsWaitCloud` / `bpsGetCloud` / `bpsCancelPending`，点云写入调用者缓冲并尊重容量。
- 新增 `bpsInitializeEventLoop` / `bpsPumpEventLoop`，支持非 Qt 宿主派发 CameraControl 的 Qt queued events。
- 旧参数 API 保留一个版本窗口并标为 deprecated，内部转调 V2。
- C# 托管结构、枚举、错误映射与 `BpsSession` V2/同步接口同步到 ABI 2；`SgrtVersion.RequireAll()` 校验 BPS 2 / Registration 2。

### Mock、示例与交付

- 新增自包含原生 mock，产物为 `build\mock\BPSSDK.dll` 与 `Qt6Core.dll`，无需真机驱动或完整算法运行库。
- Mock matrix 覆盖正常、延迟、空云、超时、断连、1006 空云、取消、退出竞态、无效句柄与运行中改参 busy。
- 新增 C++17 RAII 示例与 Python ctypes ABI 2 示例；C++ 与 Python mock 冒烟通过。
- WPF Demo 默认加载原生 mock，`--real` 选择真机运行库；应用层 Mock 模拟器与原生 mock 明确区分。
- 打包清单记录独立 ABI：`version=1.2.0`、`abiVersion=1`、`bpsAbiVersion=2`、`regAbiVersion=2`，并增加组件/归档 hash 与篡改负例验证。
- 补充 API、迁移、架构、依赖、验证、WPF、C++ 与 Python 文档。

### 已知问题与待验收

- **D7 未修复**：外部 Hikvision factory DLL 在析构/进程退出期触发 `0xC0000409`。验证脚本将逻辑结果与退出码分开记录，按 `[KNOWN]` 单独报告。
- **P7 待验收**：真机预览、OneShot、暂停/恢复、同步采集与 3005 停机仍需明确测试窗口；mock 与 ABI 冒烟通过不代表真机通过。
- 提供的标定文件为 `D:\qt\code\aBPS\Mono-BPS\release\SLCalibParams.xml`；同目录 `config.ini` 记录相机 `DJ56140AAK00003`、投影仪 `LCR2@monobps`、相机曝光 `25000us` / 增益 `1`、投影仪曝光 `40000us`。这些是待测参数，不是已通过的硬件测试结果。
