// Headless Office -> PDF bridge for SpringQuickLook.Qt.
// Usage: SpringQuickLook.OfficeBridge.exe <input> <output.pdf>
//        SpringQuickLook.OfficeBridge.exe --server [parentPid]
// Single-shot exit codes: 0 = ok, 1 = conversion failed, 2 = bad arguments.
// Server mode converts many files in one process (avoids the ~2s cold start
// of .NET + Syncfusion per preview) and exits after 20s idle or when the
// parent process goes away.

using Syncfusion.DocIO;
using Syncfusion.DocIO.DLS;
using Syncfusion.DocToPDFConverter;
using Syncfusion.ExcelToPdfConverter;
using Syncfusion.Licensing;
using Syncfusion.OfficeChartToImageConverter;
using Syncfusion.Pdf;
using Syncfusion.Presentation;
using Syncfusion.PresentationToPdfConverter;
using Syncfusion.XlsIO;
using System;
using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;

namespace SpringQuickLook.OfficeBridge;

internal static class Program
{
    // Same license as the C# OfficeViewer plugin (SyncfusionKey.cs).
    private const string LicenseKey =
        "Ngo9BigBOggjHTQxAR8/V1JGaF5cXGpCf1FpRmJGdld5fUVHYVZUTXxaS00DNHVRdkdmWH1fd3RcQmlfUE1zXkdWYEs=";

    private const int ServerIdleTimeoutMs = 20000;

    [DllImport("psapi.dll")]
    private static extern bool EmptyWorkingSet(IntPtr hProcess);

    [STAThread]
    private static int Main(string[] args)
    {
        if (args.Length >= 1 && args[0] == "--server")
        {
            var parentPid = 0;
            if (args.Length >= 2)
                int.TryParse(args[1], out parentPid);
            return RunServer(parentPid);
        }

        if (args.Length < 2)
        {
            Console.Error.WriteLine("usage: OfficeBridge <input> <output.pdf>");
            return 2;
        }

        try
        {
            SyncfusionLicenseProvider.RegisterLicense(LicenseKey);
            ConvertDocument(args[0], args[1]);
            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine(ex.ToString());
            return 1;
        }
    }

    // Protocol (one line per request on stdin, one line per response on stdout):
    //   request:  <base64(utf8 input)> <base64(utf8 output)>
    //   response: OK        or        ERR <base64(utf8 error text)>
    private static int RunServer(int parentPid)
    {
        SyncfusionLicenseProvider.RegisterLicense(LicenseKey);

        var requests = new BlockingCollection<string>();
        var reader = new Thread(() =>
        {
            try
            {
                string line;
                while ((line = Console.In.ReadLine()) != null)
                    requests.Add(line);
            }
            catch
            {
                // stdin closed / broken: fall through to completion.
            }
            try { requests.CompleteAdding(); } catch { }
        })
        {
            IsBackground = true,
            Name = "OfficeBridge stdin reader",
        };
        reader.Start();

        Process parent = null;
        if (parentPid > 0)
        {
            try { parent = Process.GetProcessById(parentPid); }
            catch { return 0; } // parent already gone
        }

        var stdout = Console.Out;
        var idle = Stopwatch.StartNew();
        while (true)
        {
            string line;
            try
            {
                if (requests.TryTake(out line, 250))
                {
                    idle.Restart();
                    stdout.WriteLine(HandleRequest(line));
                    stdout.Flush();

                    // Give the managed heap a chance to release page buffers and
                    // trim the working set so a warm server stays small in RAM.
                    GC.Collect();
                    GC.WaitForPendingFinalizers();
                    GC.Collect();
                    EmptyWorkingSet(Process.GetCurrentProcess().Handle);
                    idle.Restart();
                    continue;
                }
            }
            catch (ObjectDisposedException)
            {
                break;
            }
            catch (InvalidOperationException)
            {
                // Completed reading.
                break;
            }

            if (requests.IsCompleted)
                break;
            if (parent != null)
            {
                try
                {
                    if (parent.HasExited)
                        break;
                }
                catch
                {
                    break;
                }
            }
            if (idle.ElapsedMilliseconds >= ServerIdleTimeoutMs)
                break;
        }
        return 0;
    }

    private static string HandleRequest(string line)
    {
        try
        {
            var parts = line.Split(' ');
            if (parts.Length < 2)
                return "ERR " + ToBase64("bad request");
            var input = Encoding.UTF8.GetString(Convert.FromBase64String(parts[0]));
            var output = Encoding.UTF8.GetString(Convert.FromBase64String(parts[1]));
            ConvertDocument(input, output);
            return "OK";
        }
        catch (Exception ex)
        {
            return "ERR " + ToBase64(ex.ToString());
        }
    }

    private static string ToBase64(string text)
    {
        return Convert.ToBase64String(Encoding.UTF8.GetBytes(text));
    }

    private static void ConvertDocument(string input, string output)
    {
        Directory.CreateDirectory(Path.GetDirectoryName(Path.GetFullPath(output)));

        switch (Path.GetExtension(input)?.ToLowerInvariant())
        {
            case ".doc":
            case ".docm":
            case ".docx":
            case ".rtf":
                ConvertWord(input, output);
                break;
            case ".xls":
            case ".xlsx":
            case ".xlsm":
                ConvertExcel(input, output);
                break;
            case ".pptx":
            case ".pptm":
            case ".potx":
            case ".potm":
                ConvertPresentation(input, output);
                break;
            default:
                throw new InvalidOperationException("unsupported extension");
        }
    }

    private static void ConvertWord(string input, string output)
    {
        using var word = new WordDocument(input, Syncfusion.DocIO.FormatType.Automatic);
        using var converter = new DocToPDFConverter();
        converter.Settings.OptimizeIdenticalImages = true;
        using var pdf = converter.ConvertToPDF(word);
        SavePdf(pdf, output);
    }

    private static void ConvertExcel(string input, string output)
    {
        using var engine = new ExcelEngine();
        var workbook = engine.Excel.Workbooks.Open(input);
        // Fit every sheet to one page wide (Excel's "Fit All Columns on One
        // Page"): the converter otherwise paginates wide sheets at 100% zoom,
        // splitting tables across pages and cutting titles/columns in half.
        foreach (IWorksheet sheet in workbook.Worksheets)
        {
            sheet.PageSetup.FitToPagesWide = 1;
            sheet.PageSetup.FitToPagesTall = 0;
        }
        using var converter = new ExcelToPdfConverter(workbook);
        using var pdf = converter.Convert();
        SavePdf(pdf, output);
        workbook.Close();
    }

    private static void ConvertPresentation(string input, string output)
    {
        using var ppt = Presentation.Open(input);
        ppt.ChartToImageConverter = new ChartToImageConverter();
        var settings = new PresentationToPdfConverterSettings
        {
            OptimizeIdenticalImages = true,
            ShowHiddenSlides = true,
            // Preview-quality JPEGs: noticeably smaller PDFs than the default
            // 100, which keeps pdfium's memory and load time down.
            ImageQuality = 85,
        };
        using var pdf = PresentationToPdfConverter.Convert(ppt, settings);
        SavePdf(pdf, output);
    }

    // Save to a sibling temp file and move into place atomically so a killed
    // process never leaves a truncated output that looks complete.
    private static void SavePdf(PdfDocument pdf, string output)
    {
        var temp = output + ".tmp";
        pdf.Save(temp);
        if (File.Exists(output))
            File.Delete(output);
        File.Move(temp, output);
    }
}
