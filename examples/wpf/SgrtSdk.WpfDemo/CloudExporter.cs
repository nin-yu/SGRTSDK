using System;
using System.Collections.Generic;
using System.IO;
using System.Text;

namespace SgrtSdk.WpfDemo
{
    internal static class CloudExporter
    {
        internal static void SavePcd(string path, float[] points)
        {
            int count = points.Length / 3;
            using var stream = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None);
            using var writer = new BinaryWriter(stream, Encoding.ASCII, true);
            string header = $"# .PCD v0.7 - Point Cloud Data file format\n"
                + $"VERSION 0.7\nFIELDS x y z\nSIZE 4 4 4\nTYPE F F F\nCOUNT 1 1 1\n"
                + $"WIDTH {count}\nHEIGHT 1\nVIEWPOINT 0 0 0 1 0 0 0\nPOINTS {count}\nDATA binary\n";
            byte[] headerBytes = Encoding.ASCII.GetBytes(header);
            writer.Write(headerBytes);
            for (int i = 0; i < points.Length; i++) writer.Write(points[i]);
        }

        internal static void SavePly(string path, float[] points)
        {
            int count = points.Length / 3;
            using var stream = new FileStream(path, FileMode.Create, FileAccess.Write, FileShare.None);
            using var writer = new BinaryWriter(stream, Encoding.ASCII, true);
            string header = "ply\nformat binary_little_endian 1.0\n"
                + $"element vertex {count}\nproperty float x\nproperty float y\nproperty float z\nend_header\n";
            byte[] headerBytes = Encoding.ASCII.GetBytes(header);
            writer.Write(headerBytes);
            for (int i = 0; i < points.Length; i++) writer.Write(points[i]);
        }

        internal static void ExportLog(string path, IEnumerable<string> lines)
        {
            using var writer = new StreamWriter(path, false, new UTF8Encoding(true));
            writer.WriteLine("timestamp,level,source,message");
            foreach (string line in lines)
            {
                writer.WriteLine(string.Join(",", Quote(line.Split(',', 4))));
            }
        }

        private static IEnumerable<string> Quote(IEnumerable<string> fields)
        {
            foreach (string field in fields)
            {
                yield return "\"" + field.Replace("\"", "\"\"") + "\"";
            }
        }
    }
}
