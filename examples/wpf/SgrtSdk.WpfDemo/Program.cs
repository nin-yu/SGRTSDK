// SgrtSdk.WpfDemo —— 最小 WPF 示例（无 XAML）。
//
// 枚举 BPS 相机并显示数量/SN（无设备时显示 0）。
//
// 运行前确保原生 DLL 与其依赖在 PATH 中，例如：
//   set PATH=D:\qt\code\SGRTSdk\out\SGRTSdk\bin\core;D://qt//code//SGRTSdk//out//SGRTSdk//bin//driver;%PATH%

using System;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using SgrtSdk.Bps;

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
        private readonly TextBlock _status = new TextBlock
        {
            Margin = new Thickness(8),
            FontFamily = new FontFamily("Consolas"),
            TextWrapping = TextWrapping.Wrap,
            Text = "点击按钮枚举 BPS 相机。"
        };

        internal MainWindow()
        {
            Title = "SGRTSdk WPF Demo";
            Width = 640;
            Height = 320;

            var bpsButton = new Button
            {
                Content = "枚举 BPS 相机",
                Margin = new Thickness(8, 4, 8, 4),
                Padding = new Thickness(12, 6, 12, 6)
            };
            bpsButton.Click += (_, _) => RunBpsEnumeration();

            var root = new DockPanel();
            DockPanel.SetDock(bpsButton, Dock.Bottom);
            root.Children.Add(bpsButton);
            root.Children.Add(_status);
            Content = root;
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
    }
}
