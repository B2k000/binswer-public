// SPDX-License-Identifier: MIT

namespace Binswer;

internal static class Program
{
    [STAThread]
    private static void Main()
    {
        Application.SetHighDpiMode(HighDpiMode.PerMonitorV2);
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);

        var profile = Path.Combine(Path.GetTempPath(), "binswer-" + Guid.NewGuid().ToString("N"));
        try
        {
            using var browser = new BrowserWindow(profile);
            Application.Run(browser);
        }
        finally
        {
            // Dispose the controllers before trying to remove their ephemeral data folder.
            for (var attempt = 0; attempt < 5; attempt++)
            {
                try
                {
                    if (Directory.Exists(profile))
                        Directory.Delete(profile, recursive: true);
                    break;
                }
                catch (Exception error) when (error is IOException or UnauthorizedAccessException)
                {
                    if (attempt < 4)
                        Thread.Sleep(125);
                }
            }
        }
    }
}
