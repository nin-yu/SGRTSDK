# SGRTSdk 1.2.0 剩余工作计划

日期：2026-12-08  
关联 Issue：[#2 能力规划](https://github.com/nin-yu/SGRTSDK/issues/2)、[#3 通用能力扩展](https://github.com/nin-yu/SGRTSDK/issues/3)  
当前基线：包版本 `1.2.0`，ABI `sgrt=1 / bps=2 / reg=2`；代码仍在本地未提交工作区。

## 1. 当前结论

- 2026-12-08 已执行完整 `verify_all.bat`，并启用 `SGRT_WPF_SMOKE=1`，最终输出 `VERIFY ALL OK`。
- 本地交付包：`out/releases/SGRTSdk-1.2.0.zip`。
- 当前归档 SHA256 以 `out/releases/SGRTSdk-1.2.0.zip.sha256` sidecar 为准；不在包内文档回写归档 hash，避免自引用。
- #2、#3 仍不能关闭：真机 P7、远端 CI、共享后端架构和外部阻塞项尚未完成。
- #1 已关闭，状态为 `COMPLETED`。
- 未执行 commit、push、tag 或发布。

## 2. 本轮已完成

### R1：correctness 与验收误报

- 修复 `bpsCaptureOneShot` requestId：使用新生成的非零 ID，并用于日志、pending 状态和迟到结果匹配。
- mock 捕获结束后清零 `pendingRequestId`，新增 `request-id-reset` 回归。
- health 改为显式设置并回读相机硬触发、投影仪触发，再执行 OneShot。
- `BPS_ERR_BUSY` 不再作为 health SKIP；只有能力不支持才 SKIP。
- WPF Apply 不再提交 native 不支持的 `FramePeriod`，也不再隐式覆盖触发源/极性。
- 参数字段、分辨率、回调注销等错误分支统一使用 ABI 2 负错误码。
- 清理未使用的 `lastErrorStorage`。
- 新增 PCD/PLY/CSV 永久冒烟测试，验证 header、payload、点值、CSV 四列与引号转义。

### R2：线程契约与生命周期

- 预览回调不再向 CameraControl 传递控制器裸指针；改为进程级回调 ID 注册表。
- 停止/销毁后晚到的 Qt queued 事件按 ID 查找失败并直接返回，不再访问已释放对象。
- 错误状态改为“调用线程 + 会话句柄”隔离；`BpsErrorInfo` 新增相机 SN，布局为 356 字节。
- 设备快照增加 mutex 保护。
- 回调重复注销统一返回 `BPS_ERR_INVALID_ARGUMENT`。
- 压力测试扩展为 20 次 create/register/unregister/destroy，并检查销毁后句柄失效。
- 取消语义已写入公共头和 API 文档：取消立即返回，同步采集随后在调用者线程停管线。

### R3：已完成部分

- 标定 XML 的 `cameraSN` 与已打开相机不一致时返回 `BPS_ERR_CALIBRATION`，且不覆盖现有标定快照。
- 新增 `BpsStatsSnapshot` 与 `bpsGetStatsV2`，布局 80 字节，包含：
  - 投影仪状态、运行/预览状态
  - 累计批次、丢批、最新序号
  - 最近批次间隔、云到达耗时、同步采集耗时
- C/C#/Python 同步到 11 个 POD layout；C# 新增 `GetStatsV2()`。
- Python mock 会读取统计快照；C++ 增加 80 字节静态断言。
- 统一真实后端旧 API 的负返回码，不再混用 `-1/-2/-3` 与 ABI 2 错误码。
- 新增 `bpsEnumerateProjectors`；无活动会话时独立枚举，存在会话时返回 `BPS_ERR_BUSY`，并与 create/destroy 串行化 USB 生命周期。
- C#、C++、Python 示例均覆盖投影仪枚举；真机当前返回 0 台投影仪，P7 仍需连接设备后验证。
- Registration `DynamicFree` 的 ICP/PointToPlane/GICP/NDT 四种算法全部回归通过。
- Registration 对齐结果新增 PCD 存盘 → 新会话加载 → 再配准 → 点数校验闭环。
- C++ 与 Python mock 示例补齐启动 → 同步 OneShot → 释放；WPF 继续作为 C# 完整采集示例。

## 3. 已验证证据

- `build_native.bat`：PASS。
- `build_mock.bat`：PASS。
- `verify_mock.bat`：4 个 matrix、health、20 次压力、Python smoke 全部 PASS。
- `verify_cpp_mock.bat`：11 个 POD、84 个枚举、RAII mock PASS。
- `verify_export.bat`：PCD/PLY/CSV PASS。
- `verify_package.ps1 -SelfTest`：组件 hash、归档 hash、篡改负例 PASS。
- `verify_native.bat`：无设备参数路径逻辑 PASS；D7 单独标记 `[KNOWN]`。
- `verify_wpf.bat` + UI Automation：Mock 全流程与退出码 0。
- `verify_consumer.bat`：外部 qmake 消费与 ABI 2 断言 PASS。
- `verify_all.bat`：最终 `VERIFY ALL OK`。

证据位于 `docs/acceptance/raw/`：

- `mock-matrix.json`
- `mock-matrix-no-qt.json`
- `mock-matrix.csv`
- `mock-matrix-no-qt.csv`
- `mock-health.json`
- `mock-stress.log`
- `wpf-ui-smoke.log`

这些证据只证明 mock、ABI 和本地交付链，不证明真机 P7。

## 4. 剩余任务

### R3：继续补齐 Issue 功能缺口（优先级 P1）

- 明确重复销毁和重复打开的返回语义；`bpsDestroy` 为 void 时保持幂等并记录契约。
- 补齐曝光、增益、LED、亮度的完整量程表和真机回读。
- 完善投影仪播放/暂停/停止控制语义与结束态判据。
- 为独立 C# 控制台示例增加 mock 同步采集入口；当前 WPF 已覆盖完整 C# 采集流程。
- 逐项核对公共头、实现、C#/Python 绑定和 API 文档。

估算：8k–15k credits。

### R4：收敛真实/mock 后端架构（优先级 P1）

本地已完成：

- 真实与 mock 共用 `bps_callback_registry.*`，统一订阅、注销、回调快照和用户回调异常隔离。
- 新增 `bps_contract.h`，共用相机/投影仪参数掩码、范围、运行态 busy 规则和 requestId 分配。
- 新增 `bps_error_store.h`，共用线程级错误状态与统一 `module: context` 文本格式。
- mock 矩阵新增故意抛异常的 cloud 回调，确认异常不会穿透 C ABI 或中断采集。

仍需：

- 抽取内部窄后端接口，进一步共享会话状态机、错误状态、采集编排和日志语义。
- mock 只替换设备/帧/点云来源，不再维护第二套公共行为定义。
- WPF 逐步统一到公共 C API + mock DLL，明确独立 C# 模拟器的去留。
- mock 全链路补上“出云 → PCD/PLY 存盘 → 回读 → 释放”。

估算：12k–25k credits。

### R5：远端 CI、版本与发布策略（优先级 P1）

本地已完成：

- `.github/workflows/windows.yml` 的自动作业已覆盖 mock 构建/矩阵、托管 SDK 与示例、C++ mock、导出测试和 WPF Mock UI。
- self-hosted 真机作业调用 `verify_all.bat`，并启用 `SGRT_WPF_SMOKE=1`。
- `verify_package.ps1` 已移除版本/ABI 硬编码，改为从包内公共头解析并与 manifest 比较。

仍需：

- 提交并推送后实际运行远端 CI，保存结果。
- 明确 tag 绑定、制品签名和发布前检查。
- 未经用户授权不 commit、push、tag 或发布。

估算：5k–10k credits，另加远端 runner 等待时间。

### R6：真机 P7 验收（优先级 P0，需用户确认窗口）

前置确认：

- `SGRT_BPS_ARGS`
- 相机 SN `DJ56140AAK00003`
- 投影仪 SN/Tag `LCR2@monobps`
- 标定 XML `D:\qt\code\aBPS\Mono-BPS\release\SLCalibParams.xml`
- 可操作真机的测试窗口

任务：

1. 枚举 → 按 SN 打开 → 关闭压力循环，核对句柄、回调和 queued 事件残留。
2. 曝光/增益/LED/触发源/极性 set → get/快照 → 采集验证。
3. ONLINE 持续出云，核对点数、fps、批次、丢批和 `bpsGetStatsV2`。
4. 同步 OneShot 成功；异步 1006 契约不变；无云/超时/取消可恢复。
5. 预览与重建互斥；暂停 10s 无错误刷屏。
6. 恢复首帧 `T≤2s`、点数偏差 `±5%`、标定 mtime 不变。
7. 结束态投影仪不播放，立即回预览成功。
8. 断开/占用/非法参数返回明确错误；3005 后恢复流程可用。
9. 真机 WPF 完成启停 → 设参 → 采云 → 存盘 → 断开。

估算：15k–30k credits。

### R7：外部阻塞单独处理（优先级 P1，需单独授权）

- D7：外部 `HikvisionCameraFactory::~HikvisionCameraFactory -> shutdownSDK -> MV_CC_Finalize` 退出期 abort。修复需单独确认后修改外部仓。
- 外部不支持能力：ROI、Binning、像素格式、帧率、包大小、投影仪帧周期、双边沿触发等继续保持 `BPS_ERR_UNSUPPORTED`。
- 若 CameraControl 仍需 SDK 外部改动才能彻底清理 queued 事件，另行申请授权。

估算：外部改动范围确认后给出。

## 5. 推荐执行顺序

1. R3 剩余功能缺口。
2. R4 后端架构收敛。
3. R5 远端 CI 与版本/发布策略。
4. 用户确认窗口后执行 R6 真机 P7。
5. R7 外部修改按授权单独推进。
6. 更新 #2/#3 验收表并关闭。

关键路径：`R3 → R4 → R5 → R6 → Issue 关闭`。

## 6. Issue 关闭条件

- [ ] R3/R4 完成，或由用户明确接受架构偏差。
- [ ] 远端 CI 通过。
- [ ] 真机 P7 八项有完整证据。
- [ ] WPF 与 C/C#/Python 示例在真机或明确支持范围内可运行。
- [ ] D7、queued 事件和外部不支持能力已解决或由用户明确接受并单列。
- [ ] #2/#3 验收表逐项更新，无 mock PASS 冒充真机 PASS。
- [ ] 最终包哈希、manifest、文档和公共头一致。
