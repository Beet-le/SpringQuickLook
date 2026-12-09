//
// This file is part of SpringQuickLook program.
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <http://www.gnu.org/licenses/>.

using SpringQuickLook.Common.Plugin;
using SpringQuickLook.Plugin.PDFViewer;
using System.IO;
using System.Linq;
using System.Windows;

namespace SpringQuickLook.Plugin.OfficeViewer;

public class Plugin : IViewer
{
    private readonly string[] _formats =
        [".doc", ".docm", ".docx", ".rtf", ".xls", ".xlsx", ".xlsm", ".pptx", ".pptm", ".potx", ".potm"];

    // Presentations are shown through a PdfViewerControl; keep a reference so
    // Cleanup can release the PDFium document and the converted stream.
    private PdfViewerControl _pdfViewer;

    public int Priority => 0;

    public void Init()
    {
        SyncfusionKey.Register();
    }

    public bool CanHandle(string path)
    {
        return !Directory.Exists(path) && _formats.Contains(Path.GetExtension(path).ToLower());
    }

    public void Prepare(string path, ContextObject context)
    {
        context.SetPreferredSizeFit(new Size { Width = 1920, Height = 1440 }, 0.9d);
    }

    public void View(string path, ContextObject context)
    {
        // PowerPoint decks are converted to PDF before they can be displayed.
        // The conversion runs on a worker thread (see SyncfusionControl), so
        // the window appears immediately with the busy overlay and becomes
        // interactive once onDeferredContentReady fires.
        var viewer = SyncfusionControl.Open(path, onDeferredContentReady: () => context.IsBusy = false);

        _pdfViewer = viewer as PdfViewerControl;

        context.ViewerContent = viewer;
        context.Title = $"{Path.GetFileName(path)}";

        // Word and Excel viewers are usable as soon as they are returned.
        if (_pdfViewer == null)
            context.IsBusy = false;
    }

    public void Cleanup()
    {
        _pdfViewer?.Dispose();
        _pdfViewer = null;
    }
}
