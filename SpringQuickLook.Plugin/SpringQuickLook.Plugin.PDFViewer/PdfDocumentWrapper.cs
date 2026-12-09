// Copyright © 2017-2026 QL-Win Contributors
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

using System;
using System.IO;
using PdfiumViewer;

namespace SpringQuickLook.Plugin.PDFViewer;

public class PdfDocumentWrapper : IDisposable
{
    private readonly string _password;

    public PdfDocumentWrapper(Stream stream, string password = null)
    {
        _password = password;

        // The stream is owned by this wrapper: PdfiumViewer reads it lazily
        // via seek callbacks and never closes it, so it stays open until Dispose.
        // Holding the original stream directly avoids duplicating the whole
        // file into a MemoryStream (which also leaked the FileStream handle).
        PdfStream = stream;
        PdfDocument = PdfDocument.Load(PdfStream, password);
    }

    public PdfDocument PdfDocument { get; private set; }

    public Stream PdfStream { get; private set; }

    public void Dispose()
    {
        PdfDocument?.Dispose();
        PdfDocument = null;
        PdfStream?.Dispose();
        PdfStream = null;
    }

    public void Refresh()
    {
        var oldD = PdfDocument;

        PdfStream.Position = 0;
        PdfDocument = PdfDocument.Load(PdfStream, _password);

        oldD?.Dispose();
    }
}