using System;
using System.IO;
using System.Text;

namespace SgrtSdk.WpfDemo
{
    internal static class Program
    {
        private static int Main()
        {
            string directory = Path.Combine(AppContext.BaseDirectory, "export-smoke");
            Directory.CreateDirectory(directory);
            try
            {
                float[] points = { 1.0f, 2.0f, 3.0f, 4.5f, -5.25f, 6.75f };
                VerifyBinaryCloud(Path.Combine(directory, "cloud.pcd"), points, "DATA binary\n",
                    "WIDTH 2\n", "POINTS 2\n");
                VerifyBinaryCloud(Path.Combine(directory, "cloud.ply"), points, "end_header\n",
                    "element vertex 2\n", "property float z\n");
                VerifyLog(Path.Combine(directory, "log.csv"));
                Console.WriteLine("CLOUD EXPORTER SMOKE OK");
                return 0;
            }
            catch (Exception exception)
            {
                Console.Error.WriteLine("CLOUD EXPORTER SMOKE FAIL: " + exception);
                return 1;
            }
            finally
            {
                if (Directory.Exists(directory)) Directory.Delete(directory, true);
            }
        }

        private static void VerifyBinaryCloud(string path, float[] points, string endMarker,
                                             params string[] requiredHeaders)
        {
            if (path.EndsWith(".pcd", StringComparison.OrdinalIgnoreCase))
                CloudExporter.SavePcd(path, points);
            else
                CloudExporter.SavePly(path, points);
            byte[] bytes = File.ReadAllBytes(path);
            string content = Encoding.ASCII.GetString(bytes);
            foreach (string header in requiredHeaders)
            {
                if (!content.Contains(header, StringComparison.Ordinal)) {
                    throw new InvalidDataException($"{Path.GetFileName(path)} missing header: {header.Trim()}");
                }
            }
            int markerIndex = content.IndexOf(endMarker, StringComparison.Ordinal);
            if (markerIndex < 0) throw new InvalidDataException("missing binary header terminator");
            int payloadOffset = Encoding.ASCII.GetByteCount(content.Substring(0, markerIndex)) + endMarker.Length;
            int expectedPayload = points.Length * sizeof(float);
            if (bytes.Length - payloadOffset != expectedPayload) {
                throw new InvalidDataException($"bad payload length {bytes.Length - payloadOffset}/{expectedPayload}");
            }
            for (int i = 0; i < points.Length; ++i)
            {
                float actual = BitConverter.ToSingle(bytes, payloadOffset + i * sizeof(float));
                if (actual != points[i]) throw new InvalidDataException($"payload[{i}]={actual}, expected {points[i]}");
            }
        }

        private static void VerifyLog(string path)
        {
            CloudExporter.ExportLog(path, new[]
            {
                "12:00:00.000,INFO,BPS,1001: ready, all",
                "12:00:01.000,ERROR,Export,bad \"quoted\""
            });
            string content = File.ReadAllText(path, Encoding.UTF8).Replace("\r\n", "\n");
            const string expected = "timestamp,level,source,message\n"
                + "\"12:00:00.000\",\"INFO\",\"BPS\",\"1001: ready, all\"\n"
                + "\"12:00:01.000\",\"ERROR\",\"Export\",\"bad \"\"quoted\"\"\"\n";
            if (content != expected) throw new InvalidDataException("unexpected CSV content:\n" + content);
        }
    }
}
