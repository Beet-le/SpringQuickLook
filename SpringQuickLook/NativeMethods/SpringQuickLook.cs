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
using System.Collections.Concurrent;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Text;
using System.Threading;

namespace SpringQuickLook.NativeMethods;

internal static class SpringQuickLook
{
    private const int MaxPath = 32767;

    [DllImport("SpringQuickLook.Native32.dll", EntryPoint = "Init",
        CallingConvention = CallingConvention.Cdecl)]
    private static extern void Init_32();

    [DllImport("SpringQuickLook.Native32.dll", EntryPoint = "GetFocusedWindowType",
        CallingConvention = CallingConvention.Cdecl)]
    private static extern FocusedWindowType GetFocusedWindowTypeNative_32();

    [DllImport("SpringQuickLook.Native32.dll", EntryPoint = "GetCurrentSelection",
        CallingConvention = CallingConvention.Cdecl)]
    private static extern void GetCurrentSelectionNative_32([MarshalAs(UnmanagedType.LPWStr)] StringBuilder sb);

    [DllImport("SpringQuickLook.Native64.dll", EntryPoint = "Init",
        CallingConvention = CallingConvention.Cdecl)]
    private static extern void Init_64();

    [DllImport("SpringQuickLook.Native64.dll", EntryPoint = "GetFocusedWindowType",
        CallingConvention = CallingConvention.Cdecl)]
    private static extern FocusedWindowType GetFocusedWindowTypeNative_64();

    [DllImport("SpringQuickLook.Native64.dll", EntryPoint = "GetCurrentSelection",
        CallingConvention = CallingConvention.Cdecl)]
    private static extern void GetCurrentSelectionNative_64([MarshalAs(UnmanagedType.LPWStr)] StringBuilder sb);

    [DllImport("SpringQuickLook.NativeArm64.dll", EntryPoint = "Init",
    CallingConvention = CallingConvention.Cdecl)]
    private static extern void Init_arm64();

    [DllImport("SpringQuickLook.NativeArm64.dll", EntryPoint = "GetFocusedWindowType",
        CallingConvention = CallingConvention.Cdecl)]
    private static extern FocusedWindowType GetFocusedWindowTypeNative_arm64();

    [DllImport("SpringQuickLook.NativeArm64.dll", EntryPoint = "GetCurrentSelection",
        CallingConvention = CallingConvention.Cdecl)]
    private static extern void GetCurrentSelectionNative_arm64([MarshalAs(UnmanagedType.LPWStr)] StringBuilder sb);

    internal static void Init()
    {
        try
        {
            if (App.IsArm64)
                Init_arm64();
            else if (App.Is64Bit)
                Init_64();
            else
                Init_32();
        } catch (Exception e)
        {
            Debug.WriteLine(e);
        }
    }

    internal static FocusedWindowType GetFocusedWindowType()
    {
        try
        {
            if (App.IsArm64)
                return GetFocusedWindowTypeNative_arm64();
            else
                return App.Is64Bit ? GetFocusedWindowTypeNative_64() : GetFocusedWindowTypeNative_32();
        }
        catch (Exception e)
        {
            Debug.WriteLine(e);
            return FocusedWindowType.Invalid;
        }
    }

    private static readonly SelectionChannel _selectionChannel = new();

    internal static string GetCurrentSelection()
    {
        var result = _selectionChannel.Invoke();

        if (result.Length > 2 && result[0] == '"' && result[result.Length - 1] == '"')
        {
            // We got a quoted string which breaks ResolveShortcut
            result = result.Substring(1, result.Length - 2);
        }
        return ResolveShortcut(result);
    }

    /// <summary>
    /// Runs COM selection queries on one dedicated STA thread with a reused
    /// 64-KiB buffer, instead of creating a thread + buffer on every call
    /// (FocusMonitor polls this every 500 ms while a preview is open).
    /// </summary>
    private sealed class SelectionChannel
    {
        private readonly Thread _thread;
        private readonly BlockingCollection<Action> _queue = [];
        private readonly StringBuilder _buffer = new(MaxPath);

        public SelectionChannel()
        {
            _thread = new Thread(Loop)
            {
                IsBackground = true,
                Name = "SpringQuickLook.Selection",
            };
            _thread.SetApartmentState(ApartmentState.STA);
            _thread.Start();
        }

        private void Loop()
        {
            // _buffer is only touched on this thread, so it can be reused safely.
            foreach (var action in _queue.GetConsumingEnumerable())
                action();
        }

        public string Invoke()
        {
            using var done = new ManualResetEventSlim();
            string result = null;

            _queue.Add(() =>
            {
                try
                {
                    _buffer.Clear();
                    if (App.IsArm64)
                        GetCurrentSelectionNative_arm64(_buffer);
                    else if (App.Is64Bit)
                        GetCurrentSelectionNative_64(_buffer);
                    else
                        GetCurrentSelectionNative_32(_buffer);
                    result = _buffer.ToString();
                }
                catch (Exception e)
                {
                    Debug.WriteLine(e);
                    result = string.Empty;
                }
                finally
                {
                    done.Set();
                }
            });

            done.Wait();
            return result ?? string.Empty;
        }
    }

    private static string ResolveShortcut(string path)
    {
        if (string.IsNullOrEmpty(path)) return path;

        if (Path.GetExtension(path).ToLower() != ".lnk") return path;

        var link = new ShellLink();
        try
        {
            ((IPersistFile)link).Load(path, 0);
            var sb = new StringBuilder(MaxPath);
            ((IShellLinkW)link).GetPath(sb, sb.Capacity, out _, 0);

            return sb.Length == 0 ? path : sb.ToString();
        }
        finally
        {
            Marshal.ReleaseComObject(link);
        }
    }

    internal enum FocusedWindowType
    {
        Invalid,
        Desktop,
        Explorer,
        Dialog,
        Everything,
        DOpus,
        MultiCommander,
        IDM,
        FilePilot,
        DeskBox,
    }
}
