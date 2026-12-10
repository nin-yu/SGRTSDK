using System;
using System.Collections.ObjectModel;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Microsoft.Win32;
using SgrtSdk.Bps;

namespace SgrtSdk.WpfDemo
{
    internal sealed partial class MainWindow : Window
    {
        private static readonly Brush ErrorBrush = UiTheme.Danger;
        private static readonly Brush OkBrush = UiTheme.Success;
        private static readonly Brush MutedBrush = UiTheme.TextMuted;

        private readonly SemaphoreSlim _apiGate = new SemaphoreSlim(1, 1);
        private readonly DispatcherTimer _uiTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(250) };
        private readonly Stopwatch _sessionClock = new Stopwatch();
        private readonly ObservableCollection<string> _timeline = new ObservableCollection<string>();
        private readonly ObservableCollection<string> _logs = new ObservableCollection<string>();
        private MockBpsSource? _mock;
        private BpsSession? _session;
        private BpsDeviceInfo[] _cameras = Array.Empty<BpsDeviceInfo>();
        private float[]? _latestCloud;
        private CloudSnapshot? _snapshot;
        private string _mode = "Mock";
        private bool _mockMode = true;
        private bool _connected;
        private bool _busy;
        private bool _closing;
        private bool _oneShotPending;
        private int _cloudAnalysisBusy;
        private int _generation;
        private int _nativeCloudOrdinal;
        private long _lastNativeCloudTicks;
        private double _lastCloudIntervalMs;
        private double _lastStatsFps;
        private long _lastStatsBatches;
        private long _lastStatsDropped;
        private int _statsQueryBusy;

        private readonly CheckBox _mockCheck = new CheckBox { Content = "Mock 模式", IsChecked = true, Style = UiTheme.CheckBoxStyle };
        private readonly ComboBox _scenarioCombo = new ComboBox { Style = UiTheme.ComboBoxStyle, Margin = new Thickness(0, 4, 0, 6) };
        private readonly Button _mockStart = MakeButton("一键 Mock 启动", true);
        private readonly Button _enumerate = MakeButton("枚举相机");
        private readonly Button _useSelected = MakeButton("使用所选 SN / 型号");
        private readonly ListBox _deviceList = new ListBox { Style = UiTheme.ListBoxStyle, Height = 112 };
        private readonly TextBox _cameraSn = MakeTextBox("MOCK-NORMAL");
        private readonly TextBox _cameraModel = MakeTextBox("SGRT Demo Simulator");
        private readonly TextBox _projectorSn = MakeTextBox("MOCK-PROJECTOR");
        private readonly TextBox _calibrationPath = MakeTextBox("");
        private readonly Button _browseCalibration = MakeButton("浏览…");
        private readonly Button _connect = MakeButton("连接 Mock", true);
        private readonly Button _disconnect = MakeButton("断开");
        private readonly TextBlock _validation = new TextBlock { TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 5, 0, 0) };
        private readonly TextBlock _deviceState = MakeStatusText();
        private readonly TextBlock _connectionDetail = MakeStatusText();

        private readonly ParameterControl _cameraExposure = new ParameterControl("曝光 (μs)", 100, 100000, 20000, 100);
        private readonly ParameterControl _cameraGain = new ParameterControl("增益 (dB)", 0, 24, 6, 0.1);
        private readonly ParameterControl _cameraFrameRate = new ParameterControl("帧率 (fps)", 1, 120, 30, 1);
        private readonly ParameterControl _ledR = new ParameterControl("LED R", 0, 255, 128, 1);
        private readonly ParameterControl _ledG = new ParameterControl("LED G", 0, 255, 128, 1);
        private readonly ParameterControl _ledB = new ParameterControl("LED B", 0, 255, 128, 1);
        private readonly ParameterControl _brightness = new ParameterControl("亮度 (%)", 0, 100, 80, 1);
        private readonly ParameterControl _projectorExposure = new ParameterControl("投影仪曝光 (μs)", 100, 1000000, 100000, 100);
        private readonly ParameterControl _pattern = new ParameterControl("Pattern", 0, 255, 4, 1);
        private readonly ComboBox _reconMethod = new ComboBox { Style = UiTheme.ComboBoxStyle, Margin = new Thickness(0, 3, 0, 3) };
        private readonly ParameterControl _grayCode = new ParameterControl("格雷码位数", 1, 12, 5, 1);
        private readonly ParameterControl _phaseShift = new ParameterControl("相移步数", 1, 16, 4, 1);
        private readonly ParameterControl _threshold = new ParameterControl("调制阈值", 1, 255, 70, 1);
        private readonly ParameterControl _minDepth = new ParameterControl("最小深度 (mm)", 1, 10000, 200, 10);
        private readonly ParameterControl _maxDepth = new ParameterControl("最大深度 (mm)", 1, 10000, 2000, 10);
        private readonly ParameterControl _decimate = new ParameterControl("输出抽样 N", 1, 100, 1, 1);
        private readonly TextBlock _batchRule = MakeStatusText();
        private readonly Button _apply = MakeButton("Apply 应用", true);
        private readonly Button _reset = MakeButton("Reset 复位");
        private readonly Button _preview = MakeButton("预览");
        private readonly Button _online = MakeButton("在线采集", true);
        private readonly Button _oneShot = MakeButton("OneShot", true);
        private readonly Button _pause = MakeButton("暂停");
        private readonly Button _resume = MakeButton("恢复");
        private readonly Button _cancel = MakeButton("取消");
        private readonly Button _stop = MakeButton("停止", false, "danger");
        private readonly Image _previewImage = new Image { Stretch = Stretch.Uniform, MinHeight = 130 };
        private readonly TextBlock _parameterSummary = MakeStatusText();
        private readonly TextBlock _previewCaption = MakeStatusText();

        private readonly Image _cloudImage = new Image { Stretch = Stretch.Uniform };
        private readonly TextBlock _cloudStats = MakeStatusText();
        private readonly TextBlock _timingStats = MakeStatusText();
        private readonly Button _savePcd = MakeButton("保存 PCD");
        private readonly Button _savePly = MakeButton("保存 PLY");
        private readonly Button _clearCloud = MakeButton("清空点云", false, "danger-outline");
        private readonly TextBlock _sessionStats = MakeStatusText();

        private readonly ListBox _timelineList = MakeLogList();
        private readonly ListBox _logList = MakeLogList();
        private readonly Button _exportLog = MakeButton("导出日志 CSV");
        private readonly Button _clearLog = MakeButton("清空日志", false, "danger-outline");
        private readonly TextBlock _headerState = MakeStatusText();
        private readonly TextBlock _elapsed = MakeStatusText();

        internal MainWindow()
        {
            Title = "SGRTSdk WPF Demo — BPS 采集工作台";
            Width = 1480;
            Height = 920;
            MinWidth = 1180;
            MinHeight = 720;
            WindowStartupLocation = WindowStartupLocation.CenterScreen;
            Background = UiTheme.Bg;
            Foreground = UiTheme.Text;
            FontFamily = UiTheme.UiFont;
            FontSize = 13;
            Resources.Add(typeof(ScrollBar), UiTheme.ScrollBarStyle);

            _scenarioCombo.ItemsSource = Enum.GetValues<MockScenario>();
            _mockStart.Name = "MockStartButton";
            _apply.Name = "ApplyButton";
            _preview.Name = "PreviewButton";
            _online.Name = "OnlineButton";
            _oneShot.Name = "OneShotButton";
            _stop.Name = "StopButton";
            _parameterSummary.Name = "ParameterSummary";
            _previewCaption.Name = "PreviewStatus";
            _scenarioCombo.SelectedItem = MockScenario.Normal;
            _reconMethod.Items.Add("GrayCode + PhaseShift");
            _reconMethod.Items.Add("MultiFreq Heterodyne (6 帧)");
            _reconMethod.SelectedIndex = 0;
            _timelineList.ItemsSource = _timeline;
            _logList.ItemsSource = _logs;

            BuildLayout();
            WireEvents();
            ResetParametersToDefaults();
            UpdateParameterRule();
            UpdateCommandState();
            _deviceState.Text = "Mock 就绪（未连接）";
            _validation.Text = "默认使用与真机相同的 BPSSDK.dll 公共 API（MOCK-* 保留 SN），只生成模拟数据。真机模式需填写 SN；标定路径只在使用时加载。";
            _validation.Foreground = MutedBrush;
            AddTimeline("系统", "工作台已启动。点击“一键 Mock 启动”或填写 SN 连接真机。");

            Loaded += (_, _) =>
            {
                BpsSession.LogReceived += OnSdkLog;
                try { BpsSession.InitializeEventLoop(); }
                catch (Exception e) { AddLog("WARN", "SDK", "Qt 事件循环初始化失败: " + e.Message); }
                try { BpsSession.EnableLogging(); }
                catch (Exception e) { AddLog("WARN", "SDK", "结构化日志不可用: " + e.Message); }
                _uiTimer.Start();
                _mock = new MockBpsSource();
                HookMock(_mock);
                _sessionClock.Restart();
            };
            Closing += OnClosing;
        }

        private void BuildLayout()
        {
            var root = new Grid();
            root.RowDefinitions.Add(new RowDefinition { Height = new GridLength(58) });
            root.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
            root.RowDefinitions.Add(new RowDefinition { Height = new GridLength(210) });
            root.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(282) });
            root.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            root.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(330) });

            var header = new Border
            {
                Background = UiTheme.HeaderBg,
                BorderBrush = UiTheme.Border,
                BorderThickness = new Thickness(0, 0, 0, 1),
                Padding = new Thickness(14, 9, 14, 9)
            };
            var headerGrid = new Grid();
            headerGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
            headerGrid.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(360) });
            var title = new TextBlock
            {
                Text = "SGRTSdk  ·  BPS 采集工作台",
                FontSize = 15,
                FontWeight = FontWeights.SemiBold,
                Foreground = UiTheme.Primary,
                VerticalAlignment = VerticalAlignment.Center
            };
            Grid.SetColumn(title, 0);
            headerGrid.Children.Add(title);
            var statePanel = new StackPanel { Orientation = Orientation.Horizontal, HorizontalAlignment = HorizontalAlignment.Right };
            _headerState.FontSize = 13;
            _headerState.VerticalAlignment = VerticalAlignment.Center;
            _elapsed.FontFamily = UiTheme.MonoFont;
            _elapsed.Margin = new Thickness(14, 0, 0, 0);
            _elapsed.VerticalAlignment = VerticalAlignment.Center;
            statePanel.Children.Add(_headerState);
            statePanel.Children.Add(_elapsed);
            Grid.SetColumn(statePanel, 1);
            headerGrid.Children.Add(statePanel);
            header.Child = headerGrid;
            Grid.SetRow(header, 0);
            Grid.SetColumnSpan(header, 3);
            root.Children.Add(header);

            var left = MakePanel("设备 / 状态", BuildDevicePanel());
            Grid.SetRow(left, 1);
            Grid.SetRowSpan(left, 2);
            Grid.SetColumn(left, 0);
            root.Children.Add(left);

            var center = MakePanel("参数 / 采集", BuildAcquisitionPanel());
            Grid.SetRow(center, 1);
            Grid.SetColumn(center, 1);
            root.Children.Add(center);

            var right = MakePanel("点云 / 统计", BuildCloudPanel());
            Grid.SetRow(right, 1);
            Grid.SetColumn(right, 2);
            root.Children.Add(right);

            var bottom = MakePanel("状态时间线 / 日志 / 导出", BuildBottomPanel());
            Grid.SetRow(bottom, 2);
            Grid.SetColumnSpan(bottom, 3);
            root.Children.Add(bottom);
            Content = root;
        }

        private UIElement BuildDevicePanel()
        {
            var scroll = new ScrollViewer { VerticalScrollBarVisibility = ScrollBarVisibility.Auto, Padding = new Thickness(10) };
            var panel = new StackPanel();
            panel.Children.Add(_mockCheck);
            _scenarioCombo.SelectionChanged += (_, _) =>
            {
                if (_mockMode && !_connected)
                {
                    _cameraSn.Text = "MOCK-" + ((MockScenario)_scenarioCombo.SelectedItem).ToString().ToUpperInvariant();
                }
            };
            panel.Children.Add(_scenarioCombo);
            panel.Children.Add(_mockStart);
            AddSeparator(panel);
            panel.Children.Add(SectionTitle("真机枚举（不自动打开）"));
            panel.Children.Add(_enumerate);
            panel.Children.Add(_deviceList);
            panel.Children.Add(_useSelected);
            AddSeparator(panel);
            panel.Children.Add(Labeled("相机 SN", _cameraSn));
            panel.Children.Add(Labeled("相机型号（可选校验）", _cameraModel));
            panel.Children.Add(Labeled("投影仪 SN（空=自动）", _projectorSn));
            panel.Children.Add(Labeled("标定 XML", _calibrationPath));
            panel.Children.Add(_browseCalibration);
            panel.Children.Add(new Border
            {
                Child = _validation,
                Background = UiTheme.InfoBg,
                BorderBrush = UiTheme.InfoBorder,
                BorderThickness = new Thickness(1),
                CornerRadius = new CornerRadius(6),
                Padding = new Thickness(12, 8, 12, 8),
                Margin = new Thickness(0, 6, 0, 0)
            });
            var connectRow = ButtonRow(_connect, _disconnect);
            connectRow.Margin = new Thickness(0, 8, 0, 0);
            panel.Children.Add(connectRow);
            AddSeparator(panel);
            panel.Children.Add(_deviceState);
            panel.Children.Add(_connectionDetail);
            panel.Children.Add(new TextBlock
            {
                Text = "真机连接不弹文件选择框。请先枚举并选择 SN；仅在点击“浏览…”或“保存”时打开对话框。",
                TextWrapping = TextWrapping.Wrap,
                FontSize = 11,
                Foreground = UiTheme.TextSecondary,
                Margin = new Thickness(0, 10, 0, 0)
            });
            scroll.Content = panel;
            return scroll;
        }

        private UIElement BuildAcquisitionPanel()
        {
            var scroll = new ScrollViewer { VerticalScrollBarVisibility = ScrollBarVisibility.Auto, Padding = new Thickness(10) };
            var panel = new StackPanel();
            panel.Children.Add(MakeGroup("相机", new UIElement[] { _cameraExposure, _cameraGain, _cameraFrameRate }));
            panel.Children.Add(MakeGroup("投影仪", new UIElement[]
            {
                _ledR, _ledG, _ledB, _brightness, _projectorExposure, _pattern
            }));
            var reconPanel = new StackPanel();
            reconPanel.Children.Add(new TextBlock { Text = "重建方法", Foreground = UiTheme.TextSecondary });
            reconPanel.Children.Add(_reconMethod);
            _reconMethod.SelectionChanged += (_, _) => UpdateParameterRule();
            reconPanel.Children.Add(_grayCode);
            reconPanel.Children.Add(_phaseShift);
            reconPanel.Children.Add(_threshold);
            reconPanel.Children.Add(_minDepth);
            reconPanel.Children.Add(_maxDepth);
            reconPanel.Children.Add(_decimate);
            reconPanel.Children.Add(_batchRule);
            panel.Children.Add(MakeGroup("重建参数", new UIElement[] { reconPanel }));
            panel.Children.Add(ButtonRow(_apply, _reset));
            panel.Children.Add(_parameterSummary);
            AddSeparator(panel);
            panel.Children.Add(ButtonRow(_preview, _online, _oneShot));
            panel.Children.Add(ButtonRow(_pause, _resume, _cancel, _stop));
            var previewBorder = new Border
            {
                Child = _previewImage,
                Background = UiTheme.CameraBg,
                BorderBrush = UiTheme.Border,
                BorderThickness = new Thickness(1),
                Margin = new Thickness(0, 8, 0, 0),
                Height = 150
            };
            panel.Children.Add(previewBorder);
            panel.Children.Add(_previewCaption);
            scroll.Content = panel;
            return scroll;
        }

        private UIElement BuildCloudPanel()
        {
            var panel = new StackPanel { Margin = new Thickness(10) };
            var imageBorder = new Border
            {
                Child = _cloudImage,
                Background = UiTheme.CloudBg,
                BorderBrush = UiTheme.Border,
                BorderThickness = new Thickness(1),
                Height = 225
            };
            panel.Children.Add(imageBorder);
            var statsBorder = new Border
            {
                Child = new ScrollViewer { Content = _cloudStats, VerticalScrollBarVisibility = ScrollBarVisibility.Auto },
                Background = UiTheme.SurfaceAlt,
                BorderBrush = UiTheme.Divider,
                BorderThickness = new Thickness(1),
                CornerRadius = new CornerRadius(6),
                Padding = new Thickness(8),
                Margin = new Thickness(0, 7, 0, 0),
                MaxHeight = 205
            };
            _cloudStats.LineHeight = 19;
            panel.Children.Add(statsBorder);
            panel.Children.Add(_timingStats);
            panel.Children.Add(_sessionStats);
            panel.Children.Add(ButtonRow(_savePcd, _savePly));
            panel.Children.Add(_clearCloud);
            panel.Children.Add(new TextBlock
            {
                Text = "缩略图为 X/Z 投影抽样（最多 12000 点）；保存文件始终使用最近一批完整点云。单位：mm。",
                TextWrapping = TextWrapping.Wrap,
                Foreground = UiTheme.TextSecondary,
                FontSize = 11,
                Margin = new Thickness(0, 4, 0, 0)
            });
            return new ScrollViewer
            {
                Content = panel,
                VerticalScrollBarVisibility = ScrollBarVisibility.Auto
            };
        }

        private UIElement BuildBottomPanel()
        {
            var panel = new StackPanel { Margin = new Thickness(10, 4, 10, 8) };
            var tabs = new TabControl { Style = UiTheme.TabControlStyle };
            var timelineTab = new TabItem { Header = "状态时间线", Content = _timelineList, Style = UiTheme.TabItemStyle };
            var logTab = new TabItem { Header = "SDK 日志", Content = _logList, Style = UiTheme.TabItemStyle };
            var exportTab = new TabItem { Header = "导出", Style = UiTheme.TabItemStyle };
            var exportPanel = new StackPanel { Margin = new Thickness(12) };
            exportPanel.Children.Add(new TextBlock
            {
                Text = "导出带时间戳、级别、来源和消息的 CSV 日志。点云请使用右侧 PCD / PLY 按钮保存。",
                TextWrapping = TextWrapping.Wrap,
                Foreground = UiTheme.TextSecondary
            });
            exportPanel.Children.Add(ButtonRow(_exportLog, _clearLog));
            exportTab.Content = exportPanel;
            tabs.Items.Add(timelineTab);
            tabs.Items.Add(logTab);
            tabs.Items.Add(exportTab);
            panel.Children.Add(tabs);
            return panel;
        }

        private void WireEvents()
        {
            _mockStart.Click += async (_, _) => await RunOperationAsync("Mock 启动", StartMockOneClickAsync);
            _enumerate.Click += async (_, _) => await RunOperationAsync("枚举相机", EnumerateAsync);
            _useSelected.Click += (_, _) => UseSelectedDevice();
            _browseCalibration.Click += (_, _) => BrowseCalibration();
            _connect.Click += async (_, _) => await RunOperationAsync("连接", ConnectAsync);
            _disconnect.Click += async (_, _) => await RunOperationAsync("断开", DisconnectAsync);
            _apply.Click += async (_, _) => await RunOperationAsync("应用参数", ApplyAsync);
            _reset.Click += async (_, _) => await RunOperationAsync("复位参数", ResetAsync);
            _preview.Click += async (_, _) => await RunOperationAsync("预览", () => RunDeviceActionAsync(() =>
            {
                if (_mockMode) _mock!.StartPreview(); else _session!.StartPreview();
            }));
            _online.Click += async (_, _) => await RunOperationAsync("在线采集", () => RunDeviceActionAsync(() =>
            {
                if (_mockMode) _mock!.StartOnline(); else _session!.StartOnline();
            }));
            _oneShot.Click += async (_, _) => await RunOperationAsync("OneShot", OneShotAsync);
            _pause.Click += async (_, _) => await RunOperationAsync("暂停", () => RunDeviceActionAsync(() =>
            {
                if (_mockMode) _mock!.Pause(); else _session!.Pause();
            }));
            _resume.Click += async (_, _) => await RunOperationAsync("恢复", () => RunDeviceActionAsync(() =>
            {
                if (_mockMode) _mock!.Resume(); else _session!.Resume();
            }));
            _cancel.Click += async (_, _) => await CancelAsync();
            _stop.Click += async (_, _) => await RunOperationAsync("停止", () => RunDeviceActionAsync(StopDevice));
            _mockCheck.Checked += async (_, _) => await ChangeModeAsync(true);
            _mockCheck.Unchecked += async (_, _) => await ChangeModeAsync(false);
            _savePcd.Click += async (_, _) => await SaveCloudAsync(true);
            _savePly.Click += async (_, _) => await SaveCloudAsync(false);
            _clearCloud.Click += (_, _) => ClearCloud();
            _exportLog.Click += (_, _) => ExportLog();
            _clearLog.Click += (_, _) => { _logs.Clear(); _timeline.Clear(); };
            _uiTimer.Tick += (_, _) => OnUiTimer();
        }

        private Task StartMockOneClickAsync()
        {
            if (!_mockMode) throw new InvalidOperationException("请先切换到 Mock 模式。");
            DisconnectCore();
            _mode = "Mock";
            _mockMode = true;
            _mockCheck.IsChecked = true;
            _cameraSn.Text = "MOCK-" + ((MockScenario)_scenarioCombo.SelectedItem).ToString().ToUpperInvariant();
            _cameraModel.Text = "SGRT Demo Simulator";
            _projectorSn.Text = "MOCK-PROJECTOR";
            _mock = new MockBpsSource();
            HookMock(_mock);
            _mock.Connect((MockScenario)_scenarioCombo.SelectedItem);
            SetConnected(true);
            ResetParametersToDefaults();
            ApplyDraftToMock();
            _mock.StartOnline();
            _sessionClock.Restart();
            _headerState.Text = "Mock · ONLINE";
            AddTimeline("Mock", $"一键启动完成：{_mock.SerialNumber}，模拟点云持续生成。");
            return Task.CompletedTask;
        }

        private async Task EnumerateAsync()
        {
            BpsDeviceInfo[] cameras = await Task.Run(() => BpsSession.EnumerateCameras());
            _cameras = cameras;
            _deviceList.Items.Clear();
            foreach (BpsDeviceInfo camera in cameras)
            {
                _deviceList.Items.Add($"{camera.serialNumber}  {camera.modelName}  {(camera.connected != 0 ? "已连接" : "断开")}");
            }
            string message = cameras.Length == 0 ? "未枚举到相机（无硬件时属正常）。" : $"枚举到 {cameras.Length} 台相机。";
            AddTimeline("设备", message);
            if (cameras.Length > 0) _deviceList.SelectedIndex = 0;
            UpdateCommandState();
        }

        private void UseSelectedDevice()
        {
            if (_deviceList.SelectedIndex < 0 || _deviceList.SelectedIndex >= _cameras.Length) return;
            BpsDeviceInfo camera = _cameras[_deviceList.SelectedIndex];
            _cameraSn.Text = camera.serialNumber;
            _cameraModel.Text = camera.modelName;
            _validation.Text = $"已选择 SN={camera.serialNumber}，型号={camera.modelName}。";
            _validation.Foreground = OkBrush;
            AddTimeline("设备", $"填入所选设备 SN / 型号：{camera.serialNumber}");
        }

        private void BrowseCalibration()
        {
            var dialog = new OpenFileDialog
            {
                Title = "选择标定 XML（可选，真机重建前加载）",
                Filter = "Calibration XML|*.xml|All files|*.*",
                CheckFileExists = true
            };
            if (dialog.ShowDialog(this) == true) _calibrationPath.Text = dialog.FileName;
        }

        private async Task ConnectAsync()
        {
            if (_mockMode)
            {
                DisconnectCore();
                _mock = new MockBpsSource();
                HookMock(_mock);
                _mock.Connect((MockScenario)_scenarioCombo.SelectedItem);
                _mode = "Mock";
                SetConnected(true);
                ApplyDraftToMock();
                _sessionClock.Restart();
                return;
            }

            string cameraSn = _cameraSn.Text.Trim();
            string cameraModel = _cameraModel.Text.Trim();
            string projectorSn = _projectorSn.Text.Trim();
            string calibration = _calibrationPath.Text.Trim();
            if (cameraSn.Length == 0) throw new InvalidOperationException("相机 SN 不能为空。请先枚举并选择设备。");
            if (cameraSn.StartsWith("MOCK-", StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("MOCK-* 是 Demo 模拟保留 SN，真机模式不会打开它。请切换 Mock 或填写真实 SN。");
            if (!string.IsNullOrEmpty(calibration) && !File.Exists(calibration))
                throw new FileNotFoundException("标定 XML 不存在。", calibration);

            BpsDeviceInfo[] cameras = await Task.Run(() => BpsSession.EnumerateCameras());
            _cameras = cameras;
            BpsDeviceInfo? selected = null;
            foreach (BpsDeviceInfo camera in cameras)
            {
                if (string.Equals(camera.serialNumber, cameraSn, StringComparison.OrdinalIgnoreCase))
                {
                    selected = camera;
                    break;
                }
            }
            if (selected is null)
                throw new InvalidOperationException($"枚举结果中不存在相机 SN“{cameraSn}”。请检查 SN、接线或 Mock 开关。");
            if (selected.Value.connected == 0)
                throw new InvalidOperationException($"相机 SN“{cameraSn}”当前为断开状态。");
            if (!string.IsNullOrEmpty(cameraModel)
                && !string.Equals(selected.Value.modelName, cameraModel, StringComparison.OrdinalIgnoreCase))
            {
                throw new InvalidOperationException($"SN / 型号不匹配：SN={cameraSn}，枚举型号={selected.Value.modelName}，填写型号={cameraModel}。");
            }

            DisconnectCore();
            int generation = _generation;
            BpsDeviceConfig config = BpsDeviceConfig.Create(cameraSn, projectorSn);
            config.framesPerBatch = FramesPerBatch();
            config.projectorPatternIndex = (int)_pattern.Value;
            config.exposureUs = (int)_projectorExposure.Value;
            config.cameraExposureUs = (float)_cameraExposure.Value;
            config.cameraGain = (float)_cameraGain.Value;
            config.projectorTrigger = (int)BpsProjectorTrigger.Internal;

            BpsSession session = await Task.Run(() => new BpsSession(config));
            _session = session;
            _mode = "真机";
            HookSession(session, generation);
            BpsCameraParams cameraParams = await Task.Run(() => session.GetCameraParamsV2());
            BpsProjectorParams projectorParams = await Task.Run(() => session.GetProjectorParamsV2());
            await Task.Run(() =>
            {
                session.SetFramesPerBatch(FramesPerBatch());
                session.SetReconParams(BuildReconParams());
                session.SetCameraParamsV2(BuildCameraParams(cameraParams));
                session.SetProjectorParamsV2(BuildProjectorParams(projectorParams));
                if (!string.IsNullOrEmpty(calibration)) session.LoadCalibration(calibration);
            });
            SetConnected(true);
            SetCameraParameters(cameraParams.exposureUs, cameraParams.gainDb);
            SetProjectorParameters(projectorParams);
            _sessionClock.Restart();
            _headerState.Text = $"真机 · {cameraSn}";
            _validation.Text = string.IsNullOrEmpty(calibration)
                ? "设备已连接；尚未加载标定，可预览。重建前请填写标定 XML。"
                : "设备已连接，标定路径已记录（启动重建时真正加载）。";
            _validation.Foreground = string.IsNullOrEmpty(calibration) ? MutedBrush : OkBrush;
            AddTimeline("设备", $"真机连接成功：SN={cameraSn}，型号={selected.Value.modelName}，投影仪 SN={projectorSn}");
        }

        private Task DisconnectAsync()
        {
            string mode = _mode;
            DisconnectCore();
            AddTimeline("设备", $"{mode} 会话已断开。");
            return Task.CompletedTask;
        }

        private void DisconnectCore()
        {
            _generation++;
            _oneShotPending = false;
            _sessionClock.Stop();
            _sessionClock.Reset();
            try { _mock?.Disconnect(); } catch (Exception e) { AddLog("WARN", "Mock", e.Message); }
            _mock = null;
            if (_session is not null)
            {
                try
                {
                    if (_session.IsPreviewing) _session.StopPreview();
                    if (_session.IsReconRunning) _session.Stop();
                }
                catch (Exception e) { AddLog("WARN", "BPS", "停止会话时: " + e.Message); }
                _session.Dispose();
                _session = null;
            }
            _connected = false;
            _lastStatsFps = 0;
            _lastStatsBatches = 0;
            _lastStatsDropped = 0;
            _headerState.Text = "未连接";
            _deviceState.Text = "未连接";
            _connectionDetail.Text = "";
            UpdateCommandState();
        }

        private Task ChangeModeAsync(bool mockMode)
        {
            if (_mockMode == mockMode || _busy) return Task.CompletedTask;
            DisconnectCore();
            _mockMode = mockMode;
            _mode = mockMode ? "Mock" : "真机";
            if (mockMode)
            {
                _cameraSn.Text = "MOCK-" + ((MockScenario)_scenarioCombo.SelectedItem).ToString().ToUpperInvariant();
                _cameraModel.Text = "SGRT Demo Simulator";
                _projectorSn.Text = "MOCK-PROJECTOR";
            }
            else
            {
                _cameraSn.Text = "";
                _cameraModel.Text = "";
                _projectorSn.Text = "";
            }
            _validation.Text = mockMode
                ? "Mock 通过同一 BPSSDK.dll 公共 API 运行，不访问真实设备。"
                : "真机模式：请枚举并选择 SN。不会自动弹出文件选择框。";
            _validation.Foreground = MutedBrush;
            UpdateCommandState();
            return Task.CompletedTask;
        }

        private async Task ApplyAsync()
        {
            if (!_connected) throw new InvalidOperationException("请先连接设备。");
            await RunDeviceActionAsync(StopDevice);
            if (_mockMode)
            {
                ApplyDraftToMock();
                AddTimeline("参数", "Mock 参数草稿已更新（模拟器使用固定帧率）。");
                return;
            }
            BpsSession session = _session!;
            await Task.Run(() =>
            {
                session.SetFramesPerBatch(FramesPerBatch());
                session.SetReconParams(BuildReconParams());
                session.SetCameraParamsV2(BuildCameraParams(session.GetCameraParamsV2()));
                session.SetProjectorParamsV2(BuildProjectorParams(session.GetProjectorParamsV2()));
            });
            AddTimeline("参数", "参数已应用；所有运行态模式/Trigger 参数在停止后生效。");
        }

        private async Task ResetAsync()
        {
            if (_connected && !_mockMode)
            {
                BpsSession session = _session!;
                BpsCameraParams camera = await Task.Run(() => session.GetCameraParamsV2());
                BpsProjectorParams projector = await Task.Run(() => session.GetProjectorParamsV2());
                SetCameraParameters(camera.exposureUs, camera.gainDb);
                SetProjectorParameters(projector);
            }
            else
            {
                ResetParametersToDefaults();
            }
            AddTimeline("参数", _mockMode ? "Mock 参数已恢复默认值。" : "已从设备读回当前参数；重建参数恢复引擎默认。");
        }

        private async Task OneShotAsync()
        {
            if (!_connected) throw new InvalidOperationException("请先连接设备。");
            if (_mockMode)
            {
                _mock!.StartOneShot();
                _oneShotPending = true;
                _headerState.Text = "Mock · ONESHOT";
                return;
            }
            BpsSession session = _session!;
            _oneShotPending = true;
            _headerState.Text = "真机 · ONESHOT";
            int generation = _generation;
            BpsCloudEventArgs cloud = await Task.Run(() => session.CaptureOneShot(
                (int)BpsReconMode.OneShot, 15000, 1_500_000));
            _oneShotPending = false;
            if (generation == _generation)
            {
                AcceptCloud(cloud.Points, cloud.Fps, cloud.Sequence);
                AddTimeline("采集", $"OneShot 完成：{cloud.Count:N0} 点。");
            }
        }

        private async Task CancelAsync()
        {
            if (!_connected) return;
            if (_mockMode)
            {
                _mock!.CancelPending();
                _oneShotPending = false;
                _headerState.Text = "Mock · READY";
                return;
            }
            if (_oneShotPending && _session is not null)
            {
                BpsSession session = _session;
                await Task.Run(() => session.CancelPending());
                _oneShotPending = false;
                AddTimeline("采集", "已发送 CancelPending；OneShot 将停止并返回 Cancelled。");
                return;
            }
            await RunDeviceActionAsync(StopDevice);
        }

        private async Task RunDeviceActionAsync(Action action)
        {
            if (!_connected) throw new InvalidOperationException("请先连接设备。");
            await _apiGate.WaitAsync();
            try { await Task.Run(action); }
            finally { _apiGate.Release(); }
        }

        private async Task RunOperationAsync(string name, Func<Task> operation)
        {
            if (_busy || _closing) return;
            _busy = true;
            UpdateCommandState();
            try { await operation(); }
            catch (Exception e) { ShowError(name, e); }
            finally
            {
                _busy = false;
                UpdateCommandState();
            }
        }

        private void StopDevice()
        {
            if (_mockMode) _mock?.Stop();
            else
            {
                if (_session?.IsPreviewing == true) _session.StopPreview();
                if (_session?.IsReconRunning == true) _session.Stop();
            }
            _oneShotPending = false;
            string mode = _mode;
            Dispatch(() => _headerState.Text = $"{mode} · READY");
        }

        private void HookMock(MockBpsSource mock)
        {
            mock.CloudReceived += (points, fps, sequence) => AcceptCloud(points, fps, sequence);
            mock.FrameReceived += frame => Dispatch(() => ShowPreview(frame.Data, frame.Width, frame.Height, frame.Step, frame.PixelFormat, frame.Fps));
            mock.StatusReceived += (code, message) => Dispatch(() => HandleStatus(code, message));
        }

        private void HookSession(BpsSession session, int generation)
        {
            session.CloudReceived += (sender, e) =>
            {
                if (!ReferenceEquals(sender, session) || generation != _generation || _oneShotPending) return;
                long sequence = Interlocked.Increment(ref _nativeCloudOrdinal);
                AcceptCloud(e.Points, e.Fps, sequence);
            };
            session.FrameReceived += (sender, e) =>
            {
                if (!ReferenceEquals(sender, session) || generation != _generation) return;
                Dispatch(() => ShowPreview(e.Data, e.Width, e.Height, e.Step, e.PixelFormat, e.Fps));
            };
            session.StatusReceived += (sender, e) =>
            {
                if (!ReferenceEquals(sender, session) || generation != _generation) return;
                Dispatch(() => HandleStatus(e.Code, e.Message));
            };
        }

        private void OnSdkLog(object? sender, BpsLogEventArgs e)
        {
            string time = DateTimeOffset.FromUnixTimeMilliseconds(e.TimestampMs).ToLocalTime().ToString("HH:mm:ss.fff");
            Dispatch(() =>
            {
                AddLog(time + " " + (e.Level >= 4 ? "ERROR" : e.Level >= 3 ? "WARN" : "INFO"), e.Module, e.Message);
                if (e.Level >= 4) AddTimeline("错误", e.Message);
            });
        }

        private void AcceptCloud(float[] points, double fps, long sequence)
        {
            _latestCloud = points;
            long now = Stopwatch.GetTimestamp();
            double interval = _lastNativeCloudTicks == 0 ? 0 : (now - _lastNativeCloudTicks) * 1000.0 / Stopwatch.Frequency;
            _lastNativeCloudTicks = now;
            _lastCloudIntervalMs = interval;
            if (Interlocked.Exchange(ref _cloudAnalysisBusy, 1) != 0) return;
            int generation = _generation;
            _ = Task.Run(() =>
            {
                try
                {
                    CloudSnapshot snapshot = CloudPresentation.Analyze(points, fps, sequence, interval);
                    Dispatch(() =>
                    {
                        if (generation == _generation && !_closing) UpdateCloud(snapshot);
                    });
                }
                catch (Exception e) { Dispatch(() => ShowError("点云分析", e)); }
                finally { Interlocked.Exchange(ref _cloudAnalysisBusy, 0); }
            });
        }

        private void UpdateCloud(CloudSnapshot snapshot)
        {
            _snapshot = snapshot;
            _lastStatsFps = snapshot.Fps;
            _cloudImage.Source = CloudPresentation.Render(snapshot, 310, 225);
            _cloudStats.Text = $"点数        {snapshot.PointCount:N0}\n"
                + $"有限点      {snapshot.FinitePoints:N0}\n"
                + $"包围盒 X    {snapshot.MinX:F2} … {snapshot.MaxX:F2}\n"
                + $"包围盒 Y    {snapshot.MinY:F2} … {snapshot.MaxY:F2}\n"
                + $"包围盒 Z    {snapshot.MinZ:F2} … {snapshot.MaxZ:F2}\n"
                + $"尺寸        {snapshot.Width:F2} × {snapshot.Height:F2} × {snapshot.Depth:F2}\n"
                + $"FPS         {snapshot.Fps:F2}\n"
                + $"云序号      {snapshot.Sequence}";
        }

        private void ShowPreview(byte[] data, int width, int height, int step, int pixelFormat, double fps)
        {
            if (width <= 0 || height <= 0 || step < width) return;
            int channels = pixelFormat == BpsPixelFormats.Bgr8 ? 3 : 1;
            PixelFormat format = channels == 3 ? PixelFormats.Bgr24 : PixelFormats.Gray8;
            int stride = width * channels;
            byte[] packed;
            if (step == stride)
            {
                packed = data;
            }
            else
            {
                packed = new byte[stride * height];
                for (int y = 0; y < height; y++)
                    Buffer.BlockCopy(data, y * step, packed, y * stride, stride);
            }
            var bitmap = new WriteableBitmap(width, height, 96, 96, format, null);
            bitmap.WritePixels(new Int32Rect(0, 0, width, height), packed, stride, 0);
            bitmap.Freeze();
            _previewImage.Source = bitmap;
            _previewCaption.Text = $"预览 {width}×{height} · {(channels == 3 ? "BGR8" : "Mono8")} · {fps:F1} fps";
        }

        private void HandleStatus(int code, string message)
        {
            string level = code >= 3000 ? "ERROR" : code >= 2000 ? "WARN" : "INFO";
            AddLog(level, "BPS/Mock", $"{code}: {message}");
            AddTimeline(level, $"{code} {message}");
            switch (code)
            {
                case BpsStatusCodes.ReconStarted:
                    _headerState.Text = $"{_mode} · RUNNING";
                    break;
                case BpsStatusCodes.ReconStopped:
                    _headerState.Text = $"{_mode} · READY";
                    _oneShotPending = false;
                    break;
                case BpsStatusCodes.ReconPaused:
                    _headerState.Text = $"{_mode} · PAUSED";
                    break;
                case BpsStatusCodes.ReconResumed:
                    _headerState.Text = $"{_mode} · RUNNING";
                    break;
                case BpsStatusCodes.OneShotDone:
                    _oneShotPending = false;
                    _headerState.Text = $"{_mode} · ONESHOT DONE";
                    break;
                case BpsStatusCodes.ErrCamera:
                case BpsStatusCodes.ErrDevice:
                    _deviceState.Text = "设备断开 / 错误";
                    _deviceState.Foreground = ErrorBrush;
                    _headerState.Text = $"{_mode} · DEVICE ERROR";
                    if (_mockMode && message.Contains("disconnected", StringComparison.OrdinalIgnoreCase))
                    {
                        _connected = false;
                        _mock = null;
                        _connectionDetail.Text = message;
                        UpdateCommandState();
                    }
                    break;
                case BpsStatusCodes.ErrReconAbort:
                    _headerState.Text = $"{_mode} · ABORTED (3005)";
                    _oneShotPending = false;
                    break;
            }
        }

        private void OnUiTimer()
        {
            try { BpsSession.PumpEventLoop(); }
            catch (Exception e) { AddLog("WARN", "SDK", "Qt 事件派发失败: " + e.Message); }
            if (_connected) _elapsed.Text = _sessionClock.Elapsed.ToString(@"hh\:mm\:ss");
            else _elapsed.Text = "--:--:--";
            _timingStats.Text = $"批次间隔   {_lastCloudIntervalMs:F1} ms\n"
                + $"统计 FPS   {_lastStatsFps:F2}";
            _sessionStats.Text = $"累计批次   {_lastStatsBatches:N0}\n"
                + $"丢弃批次   {_lastStatsDropped:N0}";
            if (!_mockMode && _connected && !_closing && _session is not null && Interlocked.Exchange(ref _statsQueryBusy, 1) == 0)
            {
                BpsSession session = _session;
                _ = Task.Run(() =>
                {
                    try
                    {
                        BpsStats stats = session.GetStats();
                        Dispatch(() =>
                        {
                            if (ReferenceEquals(session, _session))
                            {
                                _lastStatsFps = stats.Fps;
                                _lastStatsBatches = stats.Batches;
                                _lastStatsDropped = stats.DroppedBatches;
                            }
                        });
                    }
                    catch (Exception e) { Dispatch(() => AddLog("WARN", "BPS", "统计读取失败: " + e.Message)); }
                    finally { Interlocked.Exchange(ref _statsQueryBusy, 0); }
                });
            }
        }

        private void SetConnected(bool connected)
        {
            _connected = connected;
            _deviceState.Text = connected ? "已连接" : "未连接";
            _deviceState.Foreground = connected ? OkBrush : ErrorBrush;
            _connectionDetail.Text = connected
                ? $"SN: {_cameraSn.Text}\n型号: {_cameraModel.Text}\n标定: {(string.IsNullOrWhiteSpace(_calibrationPath.Text) ? "未设置" : _calibrationPath.Text)}"
                : "";
            UpdateCommandState();
        }

        private void UpdateCommandState()
        {
            bool idle = !_busy && !_closing;
            _mockCheck.IsEnabled = idle;
            _scenarioCombo.IsEnabled = idle && _mockMode;
            _mockStart.IsEnabled = idle && _mockMode;
            _enumerate.IsEnabled = idle && !_mockMode;
            _useSelected.IsEnabled = idle && !_mockMode;
            _cameraSn.IsEnabled = idle;
            _cameraModel.IsEnabled = idle;
            _projectorSn.IsEnabled = idle;
            _calibrationPath.IsEnabled = idle;
            _browseCalibration.IsEnabled = idle;
            _connect.IsEnabled = idle && !_connected;
            _disconnect.IsEnabled = idle && _connected;
            _connect.Content = _mockMode ? "连接 Mock" : "连接真机";
            ParameterControl[] parameters = { _cameraExposure, _cameraGain, _cameraFrameRate, _ledR, _ledG, _ledB,
                _brightness, _projectorExposure, _pattern, _grayCode, _phaseShift, _threshold, _minDepth, _maxDepth, _decimate };
            foreach (ParameterControl parameter in parameters) parameter.SetEnabled(idle);
            _reconMethod.IsEnabled = idle;
            _apply.IsEnabled = idle && _connected;
            _reset.IsEnabled = idle;
            _preview.IsEnabled = idle && _connected;
            _online.IsEnabled = idle && _connected;
            _oneShot.IsEnabled = idle && _connected;
            _pause.IsEnabled = idle && _connected && !_mockMode;
            _resume.IsEnabled = idle && _connected && !_mockMode;
            _stop.IsEnabled = idle && _connected;
            _cancel.IsEnabled = !_closing && _connected && (_busy || (!_mockMode && _oneShotPending));
            _savePcd.IsEnabled = !_busy && _latestCloud is { Length: > 0 };
            _savePly.IsEnabled = _savePcd.IsEnabled;
            _clearCloud.IsEnabled = !_busy;
        }

        private int FramesPerBatch() => _reconMethod.SelectedIndex == 1
            ? 6
            : (int)_grayCode.Value + (int)_phaseShift.Value;

        private BpsReconParams BuildReconParams() => new BpsReconParams
        {
            method = _reconMethod.SelectedIndex,
            device = (int)BpsComputeDevice.Cpu,
            nGrayCode = _reconMethod.SelectedIndex == 1 ? 0 : (int)_grayCode.Value,
            nPhaseShift = _reconMethod.SelectedIndex == 1 ? 0 : (int)_phaseShift.Value,
            projFrequency = 16,
            lowFrequency = 1,
            modulationThreshold = _threshold.Value,
            minDepth = _minDepth.Value,
            maxDepth = _maxDepth.Value,
            cloudOutputDecimate = (int)_decimate.Value
        };

        private BpsCameraParams BuildCameraParams(BpsCameraParams current) => new BpsCameraParams
        {
            exposureUs = (float)_cameraExposure.Value,
            gainDb = (float)_cameraGain.Value,
            validFields = BpsCameraFields.Exposure | BpsCameraFields.Gain,
            triggerSource = current.triggerSource,
            triggerActivation = current.triggerActivation,
            captureMode = current.captureMode,
            width = current.width,
            height = current.height
        };

        private BpsProjectorParams BuildProjectorParams(BpsProjectorParams current) => new BpsProjectorParams
        {
            ledCurrent = new[] { (int)_ledR.Value, (int)_ledG.Value, (int)_ledB.Value },
            ledBrightnessPercent = (int)_brightness.Value,
            patternIndex = (int)_pattern.Value,
            exposureUs = (int)_projectorExposure.Value,
            framePeriodUs = current.framePeriodUs,
            triggerSource = current.triggerSource,
            triggerActivation = current.triggerActivation,
            validFields = BpsProjectorFields.LedR | BpsProjectorFields.LedG | BpsProjectorFields.LedB
                | BpsProjectorFields.Brightness | BpsProjectorFields.Pattern
                | BpsProjectorFields.Exposure
        };

        private void ApplyDraftToMock()
        {
            // Mock exposes parameter state for UI exercises; its synthetic cloud uses a fixed cadence.
            _parameterSummary.Text = $"Mock 参数：曝光 {_cameraExposure.Value:F0} μs，增益 {_cameraGain.Value:F1} dB，"
                + $"LED {_ledR.Value:F0}/{_ledG.Value:F0}/{_ledB.Value:F0}，每批 {FramesPerBatch()} 帧。";
        }

        private void SetCameraParameters(float exposure, float gain)
        {
            _cameraExposure.Value = exposure > 0 ? exposure : 20000;
            _cameraGain.Value = gain >= 0 ? gain : 6;
        }

        private void SetProjectorParameters(BpsProjectorParams parameters)
        {
            int[] led = parameters.ledCurrent ?? Array.Empty<int>();
            _ledR.Value = led.Length > 0 ? led[0] : 128;
            _ledG.Value = led.Length > 1 ? led[1] : 128;
            _ledB.Value = led.Length > 2 ? led[2] : 128;
            _brightness.Value = parameters.ledBrightnessPercent;
            _projectorExposure.Value = parameters.exposureUs > 0 ? parameters.exposureUs : 100000;
            _pattern.Value = parameters.patternIndex;
        }

        private void ResetParametersToDefaults()
        {
            _cameraExposure.Value = 20000;
            _cameraGain.Value = 6;
            _cameraFrameRate.Value = 30;
            _ledR.Value = _ledG.Value = _ledB.Value = 128;
            _brightness.Value = 80;
            _projectorExposure.Value = 100000;
            _pattern.Value = 4;
            _reconMethod.SelectedIndex = 0;
            _grayCode.Value = 5;
            _phaseShift.Value = 4;
            _threshold.Value = 70;
            _minDepth.Value = 200;
            _maxDepth.Value = 2000;
            _decimate.Value = 1;
            UpdateParameterRule();
        }

        private void UpdateParameterRule()
        {
            bool heterodyne = _reconMethod.SelectedIndex == 1;
            _grayCode.SetEnabled(!_busy && !heterodyne);
            _phaseShift.SetEnabled(!_busy && !heterodyne);
            _batchRule.Text = heterodyne
                ? "外差法：每批固定 6 帧；OneShot 可丢弃首批以避开启动瞬态。"
                : $"GrayCode + PhaseShift：每批 = {_grayCode.Value:F0} + {_phaseShift.Value:F0} = {FramesPerBatch()} 帧。";
            _batchRule.TextWrapping = TextWrapping.Wrap;
            _batchRule.Foreground = MutedBrush;
        }

        private void ClearCloud()
        {
            _latestCloud = null;
            _snapshot = null;
            _cloudImage.Source = null;
            _cloudStats.Text = "尚无点云。";
            _timingStats.Text = "批次间隔   --\n统计 FPS   --";
            UpdateCommandState();
        }

        private async Task SaveCloudAsync(bool pcd)
        {
            float[]? points = _latestCloud;
            if (points is null || points.Length == 0) throw new InvalidOperationException("当前没有可保存的点云。");
            string extension = pcd ? "pcd" : "ply";
            var dialog = new SaveFileDialog
            {
                Title = pcd ? "保存点云 PCD" : "保存点云 PLY",
                Filter = pcd ? "PCD point cloud|*.pcd" : "PLY point cloud|*.ply",
                FileName = $"cloud_{DateTime.Now:yyyyMMdd_HHmmss}.{extension}",
                AddExtension = true,
                DefaultExt = extension
            };
            if (dialog.ShowDialog(this) != true) return;
            string path = dialog.FileName;
            await Task.Run(() =>
            {
                if (pcd) CloudExporter.SavePcd(path, points);
                else CloudExporter.SavePly(path, points);
            });
            AddTimeline("导出", $"已保存 {points.Length / 3:N0} 点：{path}");
        }

        private async void ExportLog()
        {
            try
            {
                var dialog = new SaveFileDialog
                {
                    Title = "导出日志 CSV",
                    Filter = "CSV log|*.csv",
                    FileName = $"sgrt_log_{DateTime.Now:yyyyMMdd_HHmmss}.csv",
                    DefaultExt = "csv",
                    AddExtension = true
                };
                if (dialog.ShowDialog(this) != true) return;
                string[] lines = new string[_logs.Count];
                _logs.CopyTo(lines, 0);
                await Task.Run(() => CloudExporter.ExportLog(dialog.FileName, lines));
                AddTimeline("导出", "日志已导出: " + dialog.FileName);
            }
            catch (Exception e) { ShowError("导出日志", e); }
        }

        private void ShowError(string operation, Exception e)
        {
            string message = $"{operation}失败：{e.GetType().Name}: {e.Message}";
            AddLog("ERROR", operation, message);
            AddTimeline("错误", message);
            _validation.Text = message;
            _validation.Foreground = ErrorBrush;
            if (e is SgrtSdkException sdk)
                _connectionDetail.Text = $"SDK 错误：module={sdk.Module}, code={sdk.NativeCode}\n{sdk.NativeMessage}";
            System.Diagnostics.Debug.WriteLine(message);
        }

        private void AddLog(string level, string source, string message)
        {
            string line = $"{DateTime.Now:HH:mm:ss.fff},{level},{source},{message.Replace('\r', ' ').Replace('\n', ' ')}";
            _logs.Add(line);
            while (_logs.Count > 2000) _logs.RemoveAt(0);
            if (_logList.Items.Count > 0) _logList.ScrollIntoView(_logList.Items[_logList.Items.Count - 1]);
        }

        private void AddTimeline(string level, string message)
        {
            _timeline.Add($"[{DateTime.Now:HH:mm:ss.fff}] {level,-6} {message}");
            while (_timeline.Count > 300) _timeline.RemoveAt(0);
            if (_timelineList.Items.Count > 0) _timelineList.ScrollIntoView(_timelineList.Items[_timelineList.Items.Count - 1]);
        }

        private void Dispatch(Action action)
        {
            try
            {
                if (Dispatcher.HasShutdownStarted) return;
                if (Dispatcher.CheckAccess()) action();
                else Dispatcher.BeginInvoke(action);
            }
            catch (Exception e) { System.Diagnostics.Debug.WriteLine("UI dispatch failed: " + e); }
        }

        private async void OnClosing(object? sender, CancelEventArgs e)
        {
            if (_closing) return;
            _closing = true;
            _uiTimer.Stop();
            BpsSession.LogReceived -= OnSdkLog;
            e.Cancel = true;
            await Task.Yield();
            try
            {
                await _apiGate.WaitAsync(TimeSpan.FromSeconds(3));
                try { DisconnectCore(); }
                finally { _apiGate.Release(); }
                try { BpsSession.DisableLogging(); } catch { }
            }
            catch (Exception ex) { System.Diagnostics.Debug.WriteLine("Close cleanup failed: " + ex); }
            finally { Closing -= OnClosing; Close(); }
        }

        private static TextBox MakeTextBox(string text) => new TextBox
        {
            Text = text,
            Style = UiTheme.TextBoxStyle,
            Margin = new Thickness(0, 2, 0, 5)
        };

        private static Button MakeButton(string text, bool primary = false, string variant = "")
        {
            Style style = variant switch
            {
                "danger" => UiTheme.DangerButtonStyle,
                "danger-outline" => UiTheme.DangerOutlineButtonStyle,
                _ => primary ? UiTheme.PrimaryButtonStyle : UiTheme.ButtonStyle
            };
            return new Button
            {
                Content = text,
                Style = style,
                Margin = new Thickness(0, 2, 4, 2)
            };
        }

        private static StackPanel ButtonRow(params UIElement[] buttons)
        {
            var panel = new StackPanel { Orientation = Orientation.Horizontal, Margin = new Thickness(0, 2, 0, 2) };
            foreach (UIElement button in buttons) panel.Children.Add(button);
            return panel;
        }

        private static StackPanel Labeled(string label, UIElement content)
        {
            var panel = new StackPanel { Margin = new Thickness(0, 3, 0, 0) };
            panel.Children.Add(new TextBlock
            {
                Text = label,
                FontSize = 11,
                Foreground = UiTheme.TextSecondary
            });
            panel.Children.Add(content);
            return panel;
        }

        private static TextBlock MakeStatusText() => new TextBlock
        {
            TextWrapping = TextWrapping.Wrap,
            FontFamily = UiTheme.MonoFont,
            FontSize = 12,
            Foreground = UiTheme.TextSecondary,
            LineHeight = 18,
            Margin = new Thickness(0, 3, 0, 3)
        };

        private static TextBlock SectionTitle(string text) => new TextBlock
        {
            Text = text,
            FontSize = 15,
            FontWeight = FontWeights.SemiBold,
            Foreground = UiTheme.Primary,
            Margin = new Thickness(0, 2, 0, 5)
        };

        private static Border MakePanel(string title, UIElement content)
        {
            var panel = new Border
            {
                Background = UiTheme.Surface,
                BorderBrush = UiTheme.Border,
                BorderThickness = new Thickness(1),
                CornerRadius = new CornerRadius(6),
                Margin = new Thickness(5),
                Padding = new Thickness(4)
            };
            var grid = new Grid();
            grid.RowDefinitions.Add(new RowDefinition { Height = new GridLength(32) });
            grid.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
            var header = new Border
            {
                Background = UiTheme.HeaderBg,
                BorderBrush = UiTheme.Divider,
                BorderThickness = new Thickness(0, 0, 0, 1),
                CornerRadius = new CornerRadius(5, 5, 0, 0),
                Padding = new Thickness(10, 6, 10, 6)
            };
            header.Child = new TextBlock
            {
                Text = title,
                FontSize = 15,
                FontWeight = FontWeights.SemiBold,
                Foreground = UiTheme.Primary,
                VerticalAlignment = VerticalAlignment.Center
            };
            Grid.SetRow(header, 0);
            grid.Children.Add(header);
            Grid.SetRow(content, 1);
            grid.Children.Add(content);
            panel.Child = grid;
            return panel;
        }

        private static GroupBox MakeGroup(string title, UIElement[] children)
        {
            var panel = new StackPanel { Margin = new Thickness(4) };
            foreach (UIElement child in children) panel.Children.Add(child);
            return new GroupBox
            {
                Header = title,
                Content = panel,
                Style = UiTheme.GroupBoxStyle
            };
        }

        private static ListBox MakeLogList() => new ListBox
        {
            Style = UiTheme.LogListStyle,
            HorizontalContentAlignment = HorizontalAlignment.Stretch
        };

        private static void AddSeparator(StackPanel panel) => panel.Children.Add(new Separator
        {
            Background = UiTheme.Divider,
            Margin = new Thickness(0, 7, 0, 7)
        });
    }
}
