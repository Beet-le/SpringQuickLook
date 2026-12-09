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

using SpringQuickLook.Common.NativeMethods;
using System;
using System.Diagnostics;
using System.Runtime;
using System.IO;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using System.Windows;

namespace SpringQuickLook.Common.Helpers;

public static class ProcessHelper
{
    private const int ErrorInsufficientBuffer = 0x7A;

    private static long _lastAggressiveGcTicks;

    // Number of visible preview windows. While it is zero, the idle watchdog
    // below keeps the working set trimmed.
    private static int _visibleViewerCount;

    // Working-set trims do not pause the application, so a trailing series of
    // them is cheap; some plugins (PDF rendering, office layout) keep touching
    // memory for several seconds after their window closes, which would fault
    // the pages right back in after a single early trim.
    private static readonly int[] TrimScheduleMs = [3000, 7000, 11000, 15000, 19000, 23000, 27000];

    // Some plugins keep working long after their window is gone (archive
    // scanning, asynchronous previews), faulting pages back in even beyond the
    // fixed schedule above. While no preview window is shown, trim again every
    // few seconds so the idle footprint stays flat whichever format was shown.
    private static readonly Timer IdleTrimTimer = new(IdleTrimTick, null, 5000, 5000);

    public static void NotifyViewerVisibilityChanged(bool isVisible)
    {
        if (isVisible)
        {
            Interlocked.Increment(ref _visibleViewerCount);
        }
        else if (Interlocked.Decrement(ref _visibleViewerCount) < 0)
        {
            // Visibility events can arrive unbalanced during shutdown or when a
            // window is replaced; clamp so the idle watchdog does not stay off.
            Interlocked.Exchange(ref _visibleViewerCount, 0);
        }
    }

    private static void IdleTrimTick(object state)
    {
        if (Volatile.Read(ref _visibleViewerCount) <= 0)
            TrimWorkingSet();
    }

    public static void PerformAggressiveGC(bool includeLatePass = false)
    {
        // Trim repeatedly over the post-close window so every plugin's teardown
        // work (whatever format was previewed) ends with its pages evicted.
        foreach (var delayMs in TrimScheduleMs)
            Task.Delay(delayMs).ContinueWith(_ => TrimWorkingSet());

        // The compacting collection is expensive; keep it throttled so rapid
        // preview toggling cannot schedule a blocking GC mid-render.
        var now = DateTime.UtcNow.Ticks;
        var last = Interlocked.Read(ref _lastAggressiveGcTicks);
        if (now - last < TimeSpan.FromSeconds(30).Ticks)
            return;
        if (Interlocked.CompareExchange(ref _lastAggressiveGcTicks, now, last) != last)
            return;

        // Delay some time to make sure that all windows are closed and no
        // preview is being rendered, then compact the LOH as well: startup
        // transient buffers (embedded-assembly extraction, first-window
        // initialization) leave large dead byte[] behind. A plain Gen2 collect
        // frees the objects but keeps the LOH segment; CompactOnce returns it.
        Task.Delay(2000).ContinueWith(_ => CompactAndTrim());

        // Late startup allocations (toasts, first render caches) only settle
        // after the first pass; give them one more pass so the idle footprint
        // starts low instead of waiting for the first window close.
        if (includeLatePass)
            Task.Delay(12000).ContinueWith(_ => CompactAndTrim());
    }

    private static void CompactAndTrim()
    {
        try
        {
            var before = GC.GetTotalMemory(false);

            // Finalizers (file handles, GDI+ objects) can keep buffers reachable
            // until they run; drain them before the compaction pass.
            GC.Collect(GC.MaxGeneration, GCCollectionMode.Forced, blocking: true);
            GC.WaitForPendingFinalizers();

            // Forced matters: Optimized lets the GC skip the collection entirely,
            // which would also swallow the pending CompactOnce request.
            GCSettings.LargeObjectHeapCompactionMode = GCLargeObjectHeapCompactionMode.CompactOnce;
            GC.Collect(GC.MaxGeneration, GCCollectionMode.Forced, blocking: true);

            var after = GC.GetTotalMemory(false);
            if (before - after > 1024 * 1024)
                WriteLog($"Aggressive GC reclaimed {(before - after) / (1024 * 1024)} MB of managed memory.");
        }
        catch (Exception)
        {
            // GC passes are best effort.
        }

        // Hand the compacted heap back to the OS instead of waiting for paging
        // pressure; the next preview will fault the pages back in on demand.
        TrimWorkingSet();
    }

    private static void TrimWorkingSet()
    {
        try
        {
            _ = Kernel32.SetProcessWorkingSetSize(Kernel32.GetCurrentProcess(), -1, -1);
        }
        catch (Exception)
        {
            // Best effort only.
        }
    }

    public static bool IsRunningAsUWP()
    {
        if (Environment.OSVersion.Version < new Version(6, 2)) // Windows 8
            return false;

        try
        {
            uint len = 0;
            var r = Kernel32.GetCurrentPackageFullName(ref len, null);

            return r == ErrorInsufficientBuffer;
        }
        catch (EntryPointNotFoundException)
        {
            return false;
        }
    }

    public static bool IsOnWindows10S()
    {
        const uint PRODUCT_CLOUD = 0x000000B2; // Windows 10 S
        const uint PRODUCT_CLOUDN = 0x000000B3; // Windows 10 S N

        Kernel32.GetProductInfo(Environment.OSVersion.Version.Major,
            Environment.OSVersion.Version.Minor, 0, 0, out var osType);

        return osType == PRODUCT_CLOUD || osType == PRODUCT_CLOUDN;
    }

    public static bool IsShuttingDown()
    {
        var isShuttingDownProperty =
            typeof(Application).GetProperty("IsShuttingDown", BindingFlags.NonPublic | BindingFlags.Static);
        if (isShuttingDownProperty == null)
            throw new Exception("Unable to detect Application.IsShuttingDown.");
        return (bool)isShuttingDownProperty.GetValue(Application.Current);
    }

    public static void WriteLog(string msg)
    {
        Debug.WriteLine(msg);

        var logFilePath = Path.Combine(SettingHelper.LocalDataPath, @"SpringQuickLook.Exception.log");

        using var writer = new StreamWriter(new FileStream(logFilePath, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.Read));
        writer.BaseStream.Seek(0, SeekOrigin.End);

        writer.WriteLine($"========{DateTime.Now}========");
        writer.WriteLine(msg);
        writer.WriteLine();
    }
}
