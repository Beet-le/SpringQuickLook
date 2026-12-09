// Headless Office -> PDF bridge for SpringQuickLook.Qt.
// Usage: SpringQuickLook.OfficeBridge.exe <input> <output.pdf>
// Exit codes: 0 = ok, 1 = conversion failed, 2 = bad arguments.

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
using System.IO;

namespace SpringQuickLook.OfficeBridge;

internal static class Program
{
    // Same license as the C# OfficeViewer plugin (SyncfusionKey.cs).
    private const string LicenseKey =
        "Ngo9BigBOggjHTQxAR8/V1JGaF5cXGpCf1FpRmJGdld5fUVHYVZUTXxaS00DNHVRdkdmWH1fd3RcQmlfUE1zXkdWYEs=";

    [STAThread]
    private static int Main(string[] args)
    {
        if (args.Length < 2)
        {
            Console.Error.WriteLine("usage: OfficeBridge <input> <output.pdf>");
            return 2;
        }

        try
        {
            SyncfusionLicenseProvider.RegisterLicense(LicenseKey);
            var input = args[0];
            var output = args[1];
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
                    Console.Error.WriteLine("unsupported extension");
                    return 2;
            }

            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine(ex.ToString());
            return 1;
        }
    }

    private static void ConvertWord(string input, string output)
    {
        using var word = new WordDocument(input, Syncfusion.DocIO.FormatType.Automatic);
        using var converter = new DocToPDFConverter();
        using var pdf = converter.ConvertToPDF(word);
        pdf.Save(output);
    }

    private static void ConvertExcel(string input, string output)
    {
        using var engine = new ExcelEngine();
        var workbook = engine.Excel.Workbooks.Open(input);
        using var converter = new ExcelToPdfConverter(workbook);
        using var pdf = converter.Convert();
        pdf.Save(output);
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
        };
        using var pdf = PresentationToPdfConverter.Convert(ppt, settings);
        pdf.Save(output);
    }
}