using System;
using System.Collections.Generic;
using System.Windows;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace SgrtSdk.WpfDemo
{
    internal sealed class CloudSnapshot
    {
        internal CloudSnapshot(float[] sample, int pointCount, int finitePoints,
                               double minX, double minY, double minZ,
                               double maxX, double maxY, double maxZ,
                               double fps, long sequence, double intervalMs)
        {
            Sample = sample;
            PointCount = pointCount;
            FinitePoints = finitePoints;
            MinX = minX;
            MinY = minY;
            MinZ = minZ;
            MaxX = maxX;
            MaxY = maxY;
            MaxZ = maxZ;
            Fps = fps;
            Sequence = sequence;
            IntervalMs = intervalMs;
        }

        internal float[] Sample { get; }
        internal int PointCount { get; }
        internal int FinitePoints { get; }
        internal double MinX { get; }
        internal double MinY { get; }
        internal double MinZ { get; }
        internal double MaxX { get; }
        internal double MaxY { get; }
        internal double MaxZ { get; }
        internal double Fps { get; }
        internal long Sequence { get; }
        internal double IntervalMs { get; }
        internal double Width => MaxX - MinX;
        internal double Height => MaxY - MinY;
        internal double Depth => MaxZ - MinZ;
    }

    internal static class CloudPresentation
    {
        internal static CloudSnapshot Analyze(float[] points, double fps, long sequence,
                                               double intervalMs)
        {
            const int maxSamples = 12000;
            int pointCount = points.Length / 3;
            int stride = Math.Max(1, (int)Math.Ceiling(pointCount / (double)maxSamples));
            var sample = new List<float>(Math.Min(pointCount, maxSamples) * 3);
            double minX = double.PositiveInfinity, minY = minX, minZ = minX;
            double maxX = double.NegativeInfinity, maxY = maxX, maxZ = maxX;
            int finite = 0;
            for (int i = 0; i < pointCount; i++)
            {
                int p = i * 3;
                double x = points[p], y = points[p + 1], z = points[p + 2];
                if (double.IsNaN(x) || double.IsInfinity(x)
                    || double.IsNaN(y) || double.IsInfinity(y)
                    || double.IsNaN(z) || double.IsInfinity(z)) continue;
                finite++;
                minX = Math.Min(minX, x); maxX = Math.Max(maxX, x);
                minY = Math.Min(minY, y); maxY = Math.Max(maxY, y);
                minZ = Math.Min(minZ, z); maxZ = Math.Max(maxZ, z);
                if (i % stride == 0)
                {
                    sample.Add((float)x);
                    sample.Add((float)y);
                    sample.Add((float)z);
                }
            }
            if (finite == 0)
            {
                minX = minY = minZ = maxX = maxY = maxZ = 0;
            }
            return new CloudSnapshot(sample.ToArray(), pointCount, finite,
                                     minX, minY, minZ, maxX, maxY, maxZ,
                                     fps, sequence, intervalMs);
        }

        internal static BitmapSource Render(CloudSnapshot cloud, int width, int height)
        {
            var visual = new DrawingVisual();
            double spanX = Math.Max(cloud.Width, 1e-3);
            double spanZ = Math.Max(cloud.Depth, 1e-3);
            double scale = Math.Min((width - 56) / spanX, (height - 56) / spanZ);
            double offsetX = (width - spanX * scale) / 2;
            double offsetZ = (height - spanZ * scale) / 2;
            Color background = ((SolidColorBrush)UiTheme.CloudBg).Color;
            using (DrawingContext dc = visual.RenderOpen())
            {
                dc.DrawRectangle(new SolidColorBrush(background), null, new Rect(0, 0, width, height));
                var gridBrush = new SolidColorBrush(((SolidColorBrush)UiTheme.TextSecondary).Color) { Opacity = 0.35 };
                var gridPen = new Pen(gridBrush, 0.5);
                for (int i = 0; i <= 8; i++)
                {
                    double x = 28 + i * (width - 56) / 8.0;
                    double y = 28 + i * (height - 56) / 8.0;
                    dc.DrawLine(gridPen, new Point(x, 28), new Point(x, height - 28));
                    dc.DrawLine(gridPen, new Point(28, y), new Point(width - 28, y));
                }
                dc.DrawLine(new Pen(UiTheme.TextMuted, 1), new Point(28, height - 28), new Point(width - 28, height - 28));
                dc.DrawLine(new Pen(UiTheme.TextMuted, 1), new Point(28, height - 28), new Point(28, 28));
                if (cloud.FinitePoints > 0)
                {
                    for (int i = 0; i < cloud.Sample.Length; i += 3)
                    {
                        double x = offsetX + (cloud.Sample[i] - cloud.MinX) * scale;
                        double z = offsetZ + (cloud.Sample[i + 2] - cloud.MinZ) * scale;
                        double t = (cloud.Sample[i + 1] - cloud.MinY) / Math.Max(cloud.Height, 1e-3);
                        Color from = ((SolidColorBrush)UiTheme.Primary).Color;
                        Color to = ((SolidColorBrush)UiTheme.Success).Color;
                        Color color = Color.FromRgb(
                            (byte)(from.R + (to.R - from.R) * t),
                            (byte)(from.G + (to.G - from.G) * t),
                            (byte)(from.B + (to.B - from.B) * t));
                        dc.DrawEllipse(new SolidColorBrush(color), null, new Point(x, z), 1.1, 1.1);
                    }
                }
                var label = new FormattedText("TOP VIEW  X / Z  (mm)",
                    System.Globalization.CultureInfo.CurrentCulture,
                    FlowDirection.LeftToRight, new Typeface("Consolas"), 11,
                    UiTheme.TextMuted, 1.0);
                dc.DrawText(label, new Point(32, 5));
                var scaleText = new FormattedText(
                    $"X [{cloud.MinX:F1}, {cloud.MaxX:F1}]   Z [{cloud.MinZ:F1}, {cloud.MaxZ:F1}]",
                    System.Globalization.CultureInfo.CurrentCulture,
                    FlowDirection.LeftToRight, new Typeface("Consolas"), 10,
                    UiTheme.TextMuted, 1.0);
                dc.DrawText(scaleText, new Point(28, height - 23));
            }
            var bitmap = new RenderTargetBitmap(width, height, 96, 96, PixelFormats.Pbgra32);
            bitmap.Render(visual);
            bitmap.Freeze();
            return bitmap;
        }
    }
}
