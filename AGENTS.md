# SGRTSdk Agent 规则

本文件是仓库级构建与验证入口。修改代码后，先按本表选择命令，不要凭经验直接调用 `qmake`、`jom`、`cl` 或 `dotnet`。

## 1. 项目边界

- 本仓库只维护 C ABI 外壳、托管绑定、构建编排、示例和验证。
- 算法源码、CameraControl、ProjectorControl、ReconDLL、RegistrationDLL 属于开发平台 Mono-BPS。
- 允许只读核对 Mono-BPS；未经明确授权不得修改外部仓。
- 不自动 commit、push、打 tag、发布或改版本号，除非用户明确要求。
- 当前交付目标：包 `1.2.0`，独立 ABI `sgrt=1 / bps=2 / reg=2`。

## 2. 构建路由表

| 改动范围 | 首选命令 | 说明 |
| --- | --- | --- |
| 仅文档、计划、注释 | 不构建；运行 `git diff --check` | 不因纯文档改动触发全量构建 |
| `native/bps/`、`include/sgrt/` 或真实后端 | `scripts\build_native.bat` | 构建 ReconDLL、BPSSDK、testapp、C#/WPF；需要 Mono-BPS 与厂商库 |
| `native/bps/mock/`、`tests/mock/` | `scripts\build_mock.bat` | 隔离 mock，不要求 Mono-BPS/OpenCV/PCL |
| C# 库 | `dotnet build csharp\SgrtSdk.sln -c Release --nologo` | 不涉及 native 时可用；涉及 ABI 时仍走 `build_native.bat` |
| WPF Demo | `dotnet build examples\wpf\SgrtSdk.WpfDemo\SgrtSdk.WpfDemo.csproj -c Release --nologo` | 只验证编译；UI 冒烟走 `verify_wpf.bat` |
| C++ 示例 | `scripts\verify_cpp_mock.bat` | 编译 `examples\cpp\sgrt_smoke.cpp` 并对 mock 运行 |
| Python 示例 | `scripts\verify_mock.bat` | 会同时跑 mock matrix 与 Python ctypes smoke |
| PCD/PLY/CSV 导出 | `scripts\verify_export.bat` | 校验文件头、二进制 payload、点数值与 CSV 引号 |
| 打包、manifest、版本文件 | `scripts\package_sdk.bat`，然后 `scripts\verify_package.ps1 -SelfTest` | 打包后必须做 hash 负例 |
| 跨 ABI / 跨语言 / 发布前 | `scripts\verify_all.bat` | 全量顺序门禁；需要完整 Mono-BPS 环境 |
| 真机场景 | `scripts\verify_native.bat` | 仅设置并确认 `SGRT_BPS_ARGS` 后运行 |
| 需要 WPF UI 冒烟 | `set SGRT_WPF_SMOKE=1` 后运行 `scripts\verify_wpf.bat` | 使用 UI Automation 启动、Mock、采集和关闭 |

### 2.1 选择原则

1. **优先项目包装脚本**，不要绕过脚本手写 `qmake/jom/cl`。
2. 改了 native 或公共头，不能只跑 `dotnet build`。
3. 只改 mock 时不要跑 `build_native.bat` 或 `verify_all.bat`，避免引入 Mono-BPS 依赖。
4. 改了公共 ABI、结构体 layout、版本或导入库，必须同步：
   - `include/sgrt/`
   - `csharp/src/SgrtSdk/`
   - `scripts/make_manifest.ps1`
   - `tests/consumer_qmake/`
   - `VERSION.txt` / manifest / 文档
5. 不能用 mock 结果冒充真机验收。

## 3. 验证矩阵

| 验证目标 | 命令 | 通过判据 |
| --- | --- | --- |
| mock 全链路与参数矩阵 | `scripts\verify_mock.bat` | matrix 无 FAIL；JSON/CSV/health 生成；Python smoke 通过 |
| C++ RAII mock | `scripts\verify_cpp_mock.bat` | `sgrt_smoke.exe --mock` 退出码 0 |
| 点云/日志导出 | `scripts\verify_export.bat` | PCD/PLY header、payload、点值和 CSV 内容正确 |
| 外部 qmake 消费方 | `scripts\verify_consumer.bat` | 头文件、两个导入库、ABI 断言通过 |
| 包完整性与负例 | `scripts\verify_package.ps1 -SelfTest` | 组件 hash、归档 hash、篡改负例均符合 |
| WPF 构建/UI | `scripts\verify_wpf.bat` | 构建通过；`SGRT_WPF_SMOKE=1` 时 UI 流程退出码 0 |
| 真机门禁 | `scripts\verify_native.bat` | 日志无 `[FAIL]`；D7 退出码单独标记，不覆盖逻辑结果 |
| 全量门禁 | `scripts\verify_all.bat` | 最后输出 `VERIFY ALL OK` |

`verify_all.bat` 顺序：

```text
build_native → build_mock → package_sdk → verify_mock → verify_cpp_mock
→ verify_export → verify_package -SelfTest → verify_native → verify_wpf → verify_consumer
```

## 4. 环境与命令规则

- Windows 平台；批处理脚本用 `cmd` 执行。
- Git Bash 中调用 `.bat` 使用：
  ```bash
  cmd //c "D:\qt\code\SGRTSdk\scripts\build_native.bat"
  ```
  不要把 `MSYS_NO_PATHCONV=1` 与 `//c` 混用。
- 路径默认值在 `scripts/_env.bat`；需要临时覆盖时先设置 `SGRT_*` 环境变量。
- 典型工具链：
  - Qt `D:\qt\6.7.3\msvc2022_64`
  - VS 2022 `vcvars64.bat`
  - jom `D:\qt\Tools\QtCreator\bin\jom\jom.exe`
  - Mono-BPS `D:\qt\code\aBPS\Mono-BPS`
- 构建前先看 `git status`，不要清理或覆盖用户未提交的改动。
- 运行中的 GUI/EXE 可能锁定 DLL；先确认进程，不要直接强杀用户实例。
- 长构建输出重定向到 `build/` 下的日志，再读取结论行；不要只看后台任务通知的退出码。

## 5. 产物位置

| 产物 | 位置 |
| --- | --- |
| 真机原生构建 | `build/release/` |
| mock 构建 | `build/mock/` |
| 交付包解压目录 | `out/SGRTSdk/` |
| 归档 | `out/releases/SGRTSdk-<version>.zip` |
| 验证证据 | `docs/acceptance/raw/` |
| 运行日志 | `build/verify/`、`build/mock/logs/` |

## 6. 已知约束与禁止事项

- **D7 未修复**：外部 Hikvision factory 在进程退出期触发 `0xC0000409`。退出码与逻辑结果分开判断，不能把 D7 写成 PASS 或已修复。
- **P7 未执行**：真机验收需要重新确认 `SGRT_BPS_ARGS`、设备 SN、标定 XML 和测试窗口。未确认前不得操作硬件。
- **外部能力不支持**：ROI、Binning、像素格式、帧率、包大小、投影仪帧周期、双边沿触发等必须返回 `BPS_ERR_UNSUPPORTED`，不能伪装成功。
- **D6 契约**：异步 1006 由 sink 发出且不自停；worker/回调线程不得调用同步 `pipeline->stop()`。
- **Mock 隔离**：mock 只选择 `MOCK-*` SN，不回退到真实设备。
- **包哈希记录**：归档 SHA256 只写 `out/releases/*.zip.sha256` sidecar；不要回写包内文档，否则文档变化会改变归档并形成自引用。
- **禁止**：未经授权改 Mono-BPS、删除用户改动、强制 push、打 tag、发布、跳过验证脚本直接宣称通过。

## 7. 失败处理

1. 读取完整日志，不要只看最后一行。
2. 先区分：编译失败、链接失败、运行期 DLL 缺失、逻辑 FAIL、D7 退出异常。
3. 缺 DLL 时先检查 `scripts/_env.bat` 与 `docs/dependencies.md`，不要复制改名 DLL 掩盖问题。
4. ABI 不一致时整体重建原生 DLL、托管 DLL 和公共头，不要混用旧产物。
5. 同一失败连续出现时，停止猜测并保留日志、命令和当前 `git status`，向用户报告阻塞点。
