using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using SgrtSdk.Bps;

namespace SgrtSdk.WpfDemo
{
    internal static class Program
    {
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern bool SetDllDirectory(string lpPathName);

        [STAThread]
        private static void Main()
        {
            AppDomain.CurrentDomain.UnhandledException += (_, e) =>
            {
                File.WriteAllText(Path.Combine(AppContext.BaseDirectory, "wpf-error.log"),
                    "Unhandled exception:\n" + (e.ExceptionObject?.ToString() ?? "unknown"));
            };
            bool mock = !Array.Exists(Environment.GetCommandLineArgs(),
                arg => string.Equals(arg, "--real", StringComparison.OrdinalIgnoreCase));
            string root = Path.Combine(AppContext.BaseDirectory, "native", mock ? "mock" : "real");
            if (!Directory.Exists(root))
                throw new DirectoryNotFoundException("Native runtime not found. Run scripts\\build_mock.bat or build_native.bat first: " + root);
            SetDllDirectory(root);
            NativeLibrary.SetDllImportResolver(typeof(BpsSession).Assembly, (name, _, _) =>
            {
                if (!name.Equals("BPSSDK.dll", StringComparison.OrdinalIgnoreCase) &&
                    !name.Equals("RegistrationDLL.dll", StringComparison.OrdinalIgnoreCase))
                    return IntPtr.Zero;
                string nativePath = Path.Combine(root, name);
                return File.Exists(nativePath) ? NativeLibrary.Load(nativePath) : IntPtr.Zero;
            });
            string path = Environment.GetEnvironmentVariable("PATH") ?? string.Empty;
            Environment.SetEnvironmentVariable("PATH", root + ";" + Path.Combine(root, "driver") + ";" + path);

            var app = new Application();
            app.Run(new MainWindow());
        }
    }
}
