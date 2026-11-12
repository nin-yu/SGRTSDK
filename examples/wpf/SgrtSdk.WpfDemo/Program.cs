// SgrtSdk.WpfDemo —— 最小 WPF 示例（无 XAML）。
//
// 按钮 1：用合成 Gray16 图验证 KvProcessor，并画出检测十字。
// 按钮 2：枚举 BPS 相机并显示数量/SN（无设备时显示 0）。
//
// 运行前确保原生 DLL 与其依赖在 PATH 中，例如：
//   set PATH=D:\qt\code\SGRTSdk\out\SGRTSdk\bin\x64;%PATH%

using System;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Shapes;
using SgrtSdk.Bps;
using SgrtSdk.Kv;
using SgrtSdk.Wpf;

namespace SgrtSdk.WpfDemo
{
    internal static class Program
    {
        [STAThread]
        private static void Main()
        {
            var app = new Application();
            app.Run(new MainWindow());
        }
    }

    internal sealed class MainWindow : Window
    {
        private const int Size = 512;
        private const int Radius = 32;

        private readonly Image _image = new Image { Stretch = Stretch.None };
        private readonly Canvas _overlay = new Canvas { Width = Size, Height = Size };
        private readonly TextBlock _status = new TextBlock
        {
            Margin = new Thickness(8),
            FontFamily = new FontFamily("Consolas"),
            TextWrapping = TextWrapping.Wrap
        };

        private KvProcessor? _kv;
        private int _frame;

        internal MainWindow()
        {
            Title = "SGRTSdk WPF Demo";
            Width = 640;
            Height = 720;
            Background = Brushes.Black;

            var imageHost = new Grid
            {
                Width = Size,
                Height = Size,
                HorizontalAlignment = HorizontalAlignment.Center,
                VerticalAlignment = VerticalAlignment.Top,
                Margin = new Thickness(0, 8, 0, 8)
            };
            imageHost.Children.Add(_image);
            imageHost.Children.Add(_overlay);

            var kvButton = new Button
            {
                Content = "处理一帧合成 kV 图",
                Margin = new Thickness(8, 4, 8, 4),
                Padding = new Thickness(12, 6, 12, 6)
            };
            kvButton.Click += (_, _) => RunKvDemo();

            var bpsButton = new Button
            {
                Content = "枚举 BPS 相机",
                Margin = new Thickness(8, 4, 8, 4),
                Padding = new Thickness(12, 6, 12, 6)
            };
            bpsButton.Click += (_, _) => RunBpsEnumeration();

            var buttons = new StackPanel { Orientation = Orientation.Horizontal };
            buttons.Children.Add(kvButton);
            buttons.Children.Add(bpsButton);

            var root = new DockPanel();
            DockPanel.SetDock(buttons, Dock.Bottom);
            DockPanel.SetDock(_status, Dock.Bottom);
            root.Children.Add(buttons);
            root.Children.Add(_status);
            root.Children.Add(imageHost);
            Content = root;

            Closed += (_, _) => _kv?.Dispose();
        }

        private void RunKvDemo()
        {
            try
            {
                _kv ??= new KvProcessor();
                int cy = Size / 2 + (int)(60.0 * Math.Sin(_frame++ * 0.5));
                BitmapSource frame = CreateFrame(Size / 2, cy, Radius);
                _image.Source = frame;

                KvDetectResult r = _kv.Process(frame, _frame * 200L);
                DrawCross(r);

                _status.Text =
                    $"KV: state={r.state} valid={r.valid} " +
                    $"center=({r.FullX:F1},{r.FullY:F1}) r={r.radius} " +
                    $"disp={r.displacementMm:F3}mm conf={r.confidence:F3}";
            }
            catch (Exception e)
            {
                _status.Text = $"KV failed: {e.GetType().Name}: {e.Message}";
            }
        }

        private void RunBpsEnumeration()
        {
            try
            {
                BpsDeviceInfo[] cameras = BpsSession.EnumerateCameras();
                if (cameras.Length == 0)
                {
                    _status.Text = "BPS: 未发现相机（无硬件时属正常）";
                    return;
                }

                var lines = new System.Text.StringBuilder($"BPS: {cameras.Length} 台相机\n");
                foreach (BpsDeviceInfo cam in cameras)
                {
                    lines.AppendLine($"  SN={cam.serialNumber} model={cam.modelName} " +
                                     $"vendor={cam.Vendor} if={cam.InterfaceType}");
                }
                _status.Text = lines.ToString();
            }
            catch (Exception e)
            {
                _status.Text = $"BPS failed: {e.GetType().Name}: {e.Message}";
            }
        }

        private void DrawCross(KvDetectResult r)
        {
            _overlay.Children.Clear();
            if (!r.IsTracking) return;

            const double half = 14;
            var brush = Brushes.Lime;
            double x = r.FullX;
            double y = r.FullY;

            _overlay.Children.Add(new Line
            {
                X1 = x - half, Y1 = y, X2 = x + half, Y2 = y,
                Stroke = brush, StrokeThickness = 2
            });
            _overlay.Children.Add(new Line
            {
                X1 = x, Y1 = y - half, X2 = x, Y2 = y + half,
                Stroke = brush, StrokeThickness = 2
            });
        }

        private static BitmapSource CreateFrame(int cx, int cy, int radius)
        {
            var px = new ushort[Size * Size];
            for (int y = 0; y < Size; ++y)
            {
                for (int x = 0; x < Size; ++x)
                {
                    int dx = x - cx, dy = y - cy;
                    px[y * Size + x] = (ushort)(dx * dx + dy * dy <= radius * radius ? 2000 : 200);
                }
            }
            BitmapSource bmp = BitmapSource.Create(
                Size, Size, 96, 96, PixelFormats.Gray16, null, px, Size * 2);
            bmp.Freeze();
            return bmp;
        }
    }
}
