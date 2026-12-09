using SpringQuickLook.Common.Helpers;
using SpringQuickLook.Plugin.PDFViewer;
using Syncfusion;
using Syncfusion.OfficeChartToImageConverter;
using Syncfusion.Presentation;
using Syncfusion.PresentationToPdfConverter;
using Syncfusion.UI.Xaml.CellGrid.Helpers;
using Syncfusion.UI.Xaml.Spreadsheet;
using Syncfusion.UI.Xaml.Spreadsheet.GraphicCells;
using Syncfusion.UI.Xaml.SpreadsheetHelper;
using Syncfusion.Windows.Controls.RichTextBoxAdv;
using System;
using System.IO;
using System.Threading;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;

namespace SpringQuickLook.Plugin.OfficeViewer;

internal static class SyncfusionControl
{
    /// <param name="onDeferredContentReady">
    /// Raised on the UI thread once deferred content (the converted slide deck)
    /// has been attached, or when the conversion failed. Null for viewers that
    /// are ready as soon as they are returned.
    /// </param>
    public static Control Open(string path, Action onDeferredContentReady = null)
    {
        // The Syncfusion method we are currently using does not support reading read-only file
        if ((File.GetAttributes(path) & FileAttributes.ReadOnly) == FileAttributes.ReadOnly)
        {
            return new ContentControl()
            {
                Content = new StackPanel()
                {
                    Children =
                    {
                        new Label { Content = "Read-only file is not supported." },
                        new Button
                        {
                            Content = "Remove read-only file attribute",
                            Margin = new Thickness(0, 10, 0, 0),
                            Command = new RelayCommand(() =>
                            {
                                try
                                {
                                    FileAttributes attributes = File.GetAttributes(path);

                                    if ((attributes & FileAttributes.ReadOnly) == FileAttributes.ReadOnly)
                                    {
                                        // Try to remove read-only file attribute
                                        File.SetAttributes(path, attributes & ~FileAttributes.ReadOnly);
                                        MessageBox.Show("Removed readonly file attribute successfully, please try to open again.", "Success", MessageBoxButton.OK, MessageBoxImage.Information);
                                    }
                                }
                                catch (Exception ex)
                                {
                                    MessageBox.Show(ex.Message, "Error", MessageBoxButton.OK, MessageBoxImage.Error);
                                }
                            }),
                        }
                    }
                }
            };
        }

        return (Path.GetExtension(path)?.ToLower()) switch
        {
            ".doc" or ".docx" or ".docm" or ".rtf" => OpenWord(path),
            ".xls" or ".xlsx" or ".xlsm" => OpenExcel(path),
            ".pptx" or ".pptm" or ".potx" or ".potm" => OpenPowerpoint(path, onDeferredContentReady),
            _ => new Label { Content = "File not supported." },
        };
    }

    private static Control OpenWord(string path)
    {
        var editor = new SfRichTextBoxAdv
        {
            IsReadOnly = true,
            Background = Brushes.Transparent,
            EnableMiniToolBar = false,
        };

        editor.LoadAsync(path);

        return editor;
    }

    private static Control OpenExcel(string path)
    {
        // Pre-load Syncfusion.Tools.Wpf.dll or it will throw error
        var _ = new ToolsWPFAssembly();

        var sheet = new SfSpreadsheet
        {
            AllowCellContextMenu = false,
            AllowTabItemContextMenu = false,
            Background = Brushes.Transparent,
            DisplayAlerts = false
        };

        sheet.AddGraphicChartCellRenderer(new GraphicChartCellRenderer());

        sheet.Open(path);

        sheet.WorkbookLoaded += (sender, e) =>
        {
            sheet.SuspendFormulaCalculation();

            sheet.Protect(true, true, string.Empty);
            sheet.Workbook.Worksheets.ForEach(s => sheet.ProtectSheet(s, string.Empty));
            sheet.GridCollection.ForEach(kv => kv.Value.ShowHidePopup(false));
        };

        return sheet;
    }

    private static Control OpenPowerpoint(string path, Action onReady)
    {
        var viewer = new PdfViewerControl();

        // Presentation-to-PDF conversion is CPU-heavy: large decks take tens of
        // seconds and hundreds of MB of transient buffers. It used to run
        // inline on the UI thread, freezing the whole window until the last
        // slide was rendered. Run it on a dedicated below-normal STA worker
        // instead: Syncfusion's chart-to-image rendering requires STA, and the
        // window stays responsive (busy overlay) while the deck is prepared.
        var thread = new Thread(() =>
        {
            MemoryStream tempPdf = null;

            try
            {
                var ppt = Presentation.Open(path);
                ppt.ChartToImageConverter = new ChartToImageConverter();

                var settings = new PresentationToPdfConverterSettings
                {
                    OptimizeIdenticalImages = true,
                    ShowHiddenSlides = true
                };

                var pdf = PresentationToPdfConverter.Convert(ppt, settings);

                tempPdf = new MemoryStream();
                pdf.Save(tempPdf);
                pdf.Close(true);
                pdf.Dispose();
                ppt.Close();
                ppt.Dispose();

                if (viewer.IsDisposed)
                {
                    tempPdf.Dispose();
                    return;
                }

                viewer.Dispatcher.BeginInvoke(new Action(() =>
                {
                    try
                    {
                        if (viewer.IsDisposed)
                        {
                            tempPdf.Dispose();
                            return;
                        }

                        // PdfViewerControl takes ownership of the stream and disposes it
                        viewer.LoadPdf(tempPdf);
                    }
                    finally
                    {
                        if (!viewer.IsDisposed)
                            onReady?.Invoke();
                    }
                }), DispatcherPriority.Loaded);
            }
            catch (Exception e)
            {
                tempPdf?.Dispose();
                ProcessHelper.WriteLog(e.ToString());

                if (viewer.IsDisposed)
                    return;

                viewer.Dispatcher.BeginInvoke(new Action(() =>
                {
                    try
                    {
                        if (!viewer.IsDisposed)
                        {
                            viewer.Content = new TextBlock
                            {
                                Text = $"Failed to render the presentation: {e.Message}",
                                HorizontalAlignment = HorizontalAlignment.Center,
                                VerticalAlignment = VerticalAlignment.Center,
                                TextWrapping = System.Windows.TextWrapping.Wrap,
                                Margin = new Thickness(24),
                            };
                        }
                    }
                    finally
                    {
                        if (!viewer.IsDisposed)
                            onReady?.Invoke();
                    }
                }), DispatcherPriority.Loaded);
            }
        })
        {
            IsBackground = true,
            Name = "PresentationToPdfConversion",
            Priority = ThreadPriority.BelowNormal,
        };
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();

        return viewer;
    }
}

file sealed class RelayCommand(Action execute, Func<bool> canExecute = null) : ICommand
{
    private readonly Action _execute = execute ?? throw new ArgumentNullException(nameof(execute));
    private readonly Func<bool> _canExecute = canExecute;

    public bool CanExecute(object parameter) => _canExecute == null || _canExecute();

    public void Execute(object parameter) => _execute();

    public event EventHandler CanExecuteChanged
    {
        add => CommandManager.RequerySuggested += value;
        remove => CommandManager.RequerySuggested -= value;
    }
}
