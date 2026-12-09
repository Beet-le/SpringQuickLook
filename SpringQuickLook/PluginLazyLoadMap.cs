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
using System.Collections.Generic;
using System.IO;

namespace SpringQuickLook;

/// <summary>
/// Maps a preview path to the plugin assemblies that might handle it, so that
/// PluginManager can load only the plugins a preview actually needs instead of
/// every assembly at startup (loaded assemblies can never be unloaded on
/// .NET Framework, so each one is a permanent memory cost).
/// The table must cover every built-in plugin's CanHandle rules; anything it
/// misses still works, it just falls back to loading the remaining plugins.
/// </summary>
internal static class PluginLazyLoadMap
{
    internal static class Names
    {
        public const string App = "SpringQuickLook.Plugin.AppViewer";
        public const string Archive = "SpringQuickLook.Plugin.ArchiveViewer";
        public const string Binary = "SpringQuickLook.Plugin.BinaryViewer";
        public const string Cert = "SpringQuickLook.Plugin.CertViewer";
        public const string Chm = "SpringQuickLook.Plugin.ChmViewer";
        public const string Clsid = "SpringQuickLook.Plugin.CLSIDViewer";
        public const string Csv = "SpringQuickLook.Plugin.CsvViewer";
        public const string Db = "SpringQuickLook.Plugin.DbViewer";
        public const string Dump = "SpringQuickLook.Plugin.DumpViewer";
        public const string Elf = "SpringQuickLook.Plugin.ELFViewer";
        public const string Folder = "SpringQuickLook.Plugin.FolderViewer";
        public const string Font = "SpringQuickLook.Plugin.FontViewer";
        public const string Git = "SpringQuickLook.Plugin.GitViewer";
        public const string Helix = "SpringQuickLook.Plugin.HelixViewer";
        public const string Html = "SpringQuickLook.Plugin.HtmlViewer";
        public const string Image = "SpringQuickLook.Plugin.ImageViewer";
        public const string Mail = "SpringQuickLook.Plugin.MailViewer";
        public const string Markdown = "SpringQuickLook.Plugin.MarkdownViewer";
        public const string MediaInfo = "SpringQuickLook.Plugin.MediaInfoViewer";
        public const string Office = "SpringQuickLook.Plugin.OfficeViewer";
        public const string OfficeNative = "SpringQuickLook.Plugin.OfficeViewer.Native";
        public const string Pdf = "SpringQuickLook.Plugin.PDFViewer";
        public const string Pe = "SpringQuickLook.Plugin.PEViewer";
        public const string Installer = "SpringQuickLook.Plugin.PluginInstaller";
        public const string Prefetch = "SpringQuickLook.Plugin.PrefetchViewer";
        public const string Text = "SpringQuickLook.Plugin.TextViewer";
        public const string Thumbnail = "SpringQuickLook.Plugin.ThumbnailViewer";
        public const string Video = "SpringQuickLook.Plugin.VideoViewer";
    }

    /// <summary>Every plugin shipped with the application. Anything else found
    /// in the plugin folders is treated as a third-party plugin and loaded
    /// eagerly (its matching rules are unknown).</summary>
    public static readonly HashSet<string> KnownPluginNames = new(StringComparer.OrdinalIgnoreCase)
    {
        Names.App, Names.Archive, Names.Binary, Names.Cert, Names.Chm, Names.Clsid,
        Names.Csv, Names.Db, Names.Dump, Names.Elf, Names.Folder, Names.Font,
        Names.Git, Names.Helix, Names.Html, Names.Image, Names.Mail, Names.Markdown,
        Names.MediaInfo, Names.Office, Names.OfficeNative, Names.Pdf, Names.Pe,
        Names.Installer, Names.Prefetch, Names.Text, Names.Thumbnail, Names.Video,
    };

    /// <summary>Plugins with startup side effects; loaded when the manager is
    /// created. PluginInstaller.Init() deletes files left over by an update.</summary>
    public static readonly string[] StartupPluginNames =
    [
        Names.Installer,
    ];

    /// <summary>Content-probing plugins (no fixed extension list, or one that
    /// also accepts extension-less paths). Tried before falling back to
    /// loading every remaining plugin for unrecognized paths.</summary>
    public static readonly string[] ProbePluginNames =
    [
        Names.Image,  // magic-number sniffing for extension-less files
        Names.Pdf,    // %PDF magic
        Names.Video,  // MediaInfo stream probing
        Names.Text,   // first-16KB text probing
    ];

    private static readonly Dictionary<string, string[]> ByFileName = BuildByFileName();
    private static readonly Dictionary<string, string[]> ByExtension = BuildByExtension();

    /// <summary>
    /// Returns the plugins that may handle <paramref name="path" />, or null
    /// when the path is not covered by the map (callers then try the probing
    /// plugins first and finally every remaining plugin).
    /// </summary>
    public static string[] Resolve(string path)
    {
        if (Directory.Exists(path))
            return [Names.Git, Names.Folder];

        // Shell CLSIDs are passed as "::{guid}" (CLSIDViewer).
        if (path.StartsWith("::", StringComparison.Ordinal))
            return [Names.Clsid];

        if (path.StartsWith("http://", StringComparison.OrdinalIgnoreCase) ||
            path.StartsWith("https://", StringComparison.OrdinalIgnoreCase))
            return [Names.Html];

        var fileName = Path.GetFileName(path);
        if (fileName.Length > 0 && ByFileName.TryGetValue(fileName, out var byName))
            return byName;

        // Double extensions used by package formats (.apk.1 / .hap.1 installer
        // payloads) are handled by AppViewer.
        if (path.EndsWith(".apk.1", StringComparison.OrdinalIgnoreCase))
            return [Names.App, Names.Archive];
        if (path.EndsWith(".hap.1", StringComparison.OrdinalIgnoreCase))
            return [Names.App, Names.Archive];

        var extension = Path.GetExtension(path);
        if (extension.Length > 0 && ByExtension.TryGetValue(extension, out var byExtension))
            return byExtension;

        return null;
    }

    private static Dictionary<string, string[]> BuildByExtension()
    {
        var map = new Dictionary<string, string[]>(StringComparer.OrdinalIgnoreCase);

        void Add(string[] plugins, params string[] extensions)
        {
            foreach (var extension in extensions)
                map[extension] = plugins;
        }

        // AppViewer: package/installer formats (.nupkg/.snupkg also open in
        // ArchiveViewer, AppViewer has the higher priority).
        Add([Names.App, Names.Archive],
            ".apk", ".aab", ".appx", ".appxbundle", ".msi", ".msp", ".msix", ".msixbundle",
            ".dmg", ".ipa", ".hap", ".ddeb", ".deb", ".appimage", ".rpm", ".wgt", ".wgtu",
            ".nupkg", ".snupkg");

        // ArchiveViewer (.7z etc. plus compound-file extensions).
        Add([Names.Archive],
            ".asar", ".7z", ".bz2", ".cb7", ".cbr", ".cbt", ".cbz", ".crx", ".gz", ".jar",
            ".lz", ".rar", ".tar", ".tgz", ".vsix", ".xz", ".zip", ".whl", ".egg", ".pyz",
            ".cfb", ".eif", ".pak");

        // BinaryViewer / ELFViewer (.bin is sniffed by ELFViewer first, its
        // priority is higher than BinaryViewer's).
        Add([Names.Binary], ".hex");
        Add([Names.Elf, Names.Binary], ".bin");
        Add([Names.Elf], ".axf", ".elf", ".o", ".out", ".prx", ".puff", ".ko", ".mod", ".so");

        Add([Names.Cert],
            ".p7s", ".pkcs7", ".p12", ".pfx", ".cer", ".crt", ".pem",
            ".mobileprovision", ".certSigningRequest");

        Add([Names.Chm], ".chm");

        Add([Names.Csv], ".csv", ".tsv", ".psv");

        Add([Names.Db], ".sqlite", ".sqlite3", ".db", ".db3", ".sdb", ".litedb", ".lite");

        Add([Names.Dump], ".dmp", ".dump", ".mdmp", ".hdmp", ".minidump");

        Add([Names.Font], ".ttf", ".otf", ".woff", ".woff2", ".ttc");

        Add([Names.Helix],
            ".stl", ".obj", ".3ds", ".lwo", ".ply", ".fbx", ".3mf", ".blend",
            ".glb", ".gltf", ".dae", ".dxf", ".pcd");

        Add([Names.Html], ".mht", ".mhtml", ".htm", ".html");
        Add([Names.Html, Names.Text], ".url");

        // ImageViewer's WellKnownExtensions set.
        Add([Names.Image],
            ".apng", ".ari", ".arw", ".avif", ".ani", ".bay", ".bmp", ".cap", ".cr2",
            ".cr3", ".crw", ".cur", ".clip", ".dcr", ".dcs", ".dds", ".dng", ".drf",
            ".dcm", ".dicom", ".eip", ".emf", ".erf", ".exr", ".excalidraw", ".fff",
            ".gfie", ".gfi", ".gif", ".hdr", ".heic", ".heif", ".ico", ".icon", ".icns",
            ".iiq", ".jfif", ".jp2", ".jpeg", ".jpg", ".jxl", ".j2k", ".jpf", ".jpx",
            ".jpm", ".jxr", ".k25", ".kdc", ".mef", ".mos", ".mrw", ".mj2", ".miff",
            ".nef", ".nrw", ".obm", ".orf", ".pbm", ".pcx", ".pef", ".pgm", ".png",
            ".pnm", ".ppm", ".psb", ".psd", ".ptx", ".pxn", ".qoi", ".r3d", ".raf",
            ".raw", ".rw2", ".rwl", ".rwz", ".sr2", ".srf", ".srw", ".svg", ".svgz",
            ".tga", ".tif", ".tiff", ".wdp", ".webp", ".wmf", ".x3f", ".xcf", ".xbm",
            ".xpm");

        // .mdc exists both as Minolta raw (.mdc) and in MarkdownViewer's list;
        // ImageViewer wins by assembly name order, same as the old eager load.
        Add([Names.Image, Names.Markdown], ".mdc");

        Add([Names.Mail], ".eml", ".msg");

        Add([Names.Markdown, Names.Text],
            ".md", ".markdown", ".mdx", ".mmd", ".mkd", ".mdwn", ".mdown", ".mdtxt",
            ".mdtext", ".qmd", ".rmd", ".rmarkdown", ".apib", ".adoc", ".asciidoc",
            ".rst", ".ipynb", ".mermaid");

        // Media containers and audio streams; VideoViewer probes with MediaInfo
        // and also accepts audio-only files. MediaInfoViewer rides along so the
        // "show media info" entry keeps working from the more-menu.
        Add([Names.Video, Names.MediaInfo],
            ".mp4", ".m4v", ".mkv", ".avi", ".mov", ".wmv", ".flv", ".webm", ".mpg",
            ".mpeg", ".m2ts", ".mts", ".3gp", ".3g2", ".ogv", ".rm", ".rmvb", ".asf",
            ".vob", ".f4v", ".divx", ".xvid", ".dv", ".mxf", ".vro", ".wtv", ".dav",
            ".mk3d", ".mp3", ".wav", ".flac", ".aac", ".m4a", ".ogg", ".oga", ".opus",
            ".wma", ".ape", ".alac", ".aiff", ".aif", ".au", ".mid", ".midi", ".amr",
            ".ac3", ".dts", ".tta", ".wv", ".dsf", ".dff", ".mka", ".ra", ".caf",
            ".w64", ".voc");

        // .ts is both MPEG transport stream and TypeScript; VideoViewer's probe
        // decides, TextViewer keeps plain source files working.
        Add([Names.Video, Names.MediaInfo, Names.Text], ".ts");

        // Office documents handled by the Syncfusion viewer, with the native
        // preview handler as fallback. .rtf also exists in TextViewer.
        Add([Names.Office, Names.OfficeNative],
            ".doc", ".docm", ".docx", ".xls", ".xlsx", ".xlsm", ".pptx", ".pptm",
            ".potx", ".potm");
        Add([Names.Office, Names.OfficeNative, Names.Text], ".rtf");
        Add([Names.OfficeNative],
            ".ppt", ".pot", ".pps", ".xlsb", ".odt", ".ods", ".odp", ".vsd", ".vsdx");

        Add([Names.Pdf], ".pdf");

        Add([Names.Pe],
            ".exe", ".sys", ".scr", ".ocx", ".cpl", ".bpl", ".dll", ".winmd", ".ax",
            ".drv", ".vxd", ".mui", ".mun", ".tlb", ".efi", ".mz");

        Add([Names.Prefetch], ".pf");

        Add([Names.Thumbnail],
            ".cdr", ".fig", ".kra", ".pdn", ".pip", ".pix", ".sketch", ".xd", ".xmind");

        // Plain-text formats TextViewer recognizes by extension (everything
        // else text-like is caught by its 16KB probe in the fallback path).
        Add([Names.Text],
            ".txt", ".text", ".log", ".ini", ".inf", ".cfg", ".conf", ".config",
            ".json", ".jsonc", ".json5", ".xml", ".xsd", ".xsl", ".xslt", ".yaml",
            ".yml", ".toml", ".properties", ".gradle", ".cmake", ".mk", ".make",
            ".sln", ".csproj", ".vbproj", ".fsproj", ".vcxproj", ".props", ".targets",
            ".nuspec", ".manifest", ".xaml", ".axaml", ".diff", ".patch", ".m3u",
            ".m3u8", ".pls", ".sql", ".ps1", ".psm1", ".psd1", ".bat", ".cmd", ".vbs",
            ".vba", ".sh", ".bash", ".zsh", ".fish", ".cs", ".vb", ".fs", ".py",
            ".pyw", ".js", ".mjs", ".cjs", ".tsx", ".jsx", ".vue", ".svelte", ".java",
            ".kt", ".kts", ".groovy", ".scala", ".go", ".rs", ".rb", ".php", ".pl",
            ".pm", ".lua", ".r", ".jl", ".swift", ".m", ".mm", ".c", ".h", ".cc",
            ".cpp", ".cxx", ".hpp", ".hxx", ".hh", ".asm", ".s", ".inc", ".rc",
            ".resx", ".resources", ".settings", ".run", ".lock", ".tex", ".bib",
            ".org", ".wiki", ".krc", ".reg", ".env", ".gitignore", ".gitattributes",
            ".gitmodules", ".gitconfig", ".editorconfig", ".npmrc", ".yarnrc",
            ".nvmrc", ".babelrc", ".eslintrc", ".prettierrc", ".dockerignore",
            ".htaccess", ".htpasswd", ".mailmap", ".clang-format", ".clang-tidy",
            ".stylelintrc");

        Add([Names.Installer], ".qlplugin");

        return map;
    }

    private static Dictionary<string, string[]> BuildByFileName()
    {
        // Extension-less well-known files (Path.GetExtension returns "" for
        // dotfiles like ".gitignore", so these are matched by file name).
        string[] text =
        [
            "Makefile", "GNUmakefile", "Dockerfile", "Containerfile", "LICENSE",
            "LICENCE", "COPYING", "README", "CHANGELOG", "AUTHORS", "NOTICE",
            "Vagrantfile", "Gemfile", "Rakefile", "Procfile", "Brewfile",
        ];

        var map = new Dictionary<string, string[]>(StringComparer.OrdinalIgnoreCase)
        {
            [".DS_Store"] = [Names.Archive],
            ["Thumbs.db"] = [Names.Archive],
        };

        foreach (var name in text)
            map[name] = [Names.Text];

        return map;
    }
}