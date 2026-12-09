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

using SpringQuickLook.Common.ExtensionMethods;
using SpringQuickLook.Common.Helpers;
using SpringQuickLook.Common.Plugin;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Windows;
using UnblockZoneIdentifier;

namespace SpringQuickLook;

public sealed class PluginManager
{
    private static PluginManager _instance;
    private static readonly object InstanceLock = new();

    private readonly object _syncRoot = new();

    // Every plugin assembly found on disk. Assemblies are only loaded when a
    // preview resolves to them: on .NET Framework a loaded assembly can never
    // be unloaded, so eagerly loading all of them is a permanent memory cost.
    private readonly List<PluginDescriptor> _descriptors = [];

    // Third-party plugins (not listed in PluginLazyLoadMap): their matching
    // rules are unknown, so they keep the old behaviour of loading before the
    // first preview instead of waiting for a mapped path.
    private readonly HashSet<string> _unmappedPluginNames = new(StringComparer.OrdinalIgnoreCase);

    private bool _failedPluginsNotified;

    private PluginManager()
    {
        DiscoverPlugins(App.UserPluginPath);
        DiscoverPlugins(Path.Combine(App.AppPath, @"SpringQuickLook.Plugin\"));

        // Plugins with startup side effects (PluginInstaller clears leftovers
        // of a previous update). Everything else stays on disk.
        EnsurePluginsLoaded(PluginLazyLoadMap.StartupPluginNames);
    }

    internal IViewer DefaultPlugin { get; } = new Plugin.InfoPanel.Plugin();

    internal List<IViewer> LoadedPlugins { get; private set; } = [];

    internal static PluginManager GetInstance()
    {
        if (_instance != null)
            return _instance;

        lock (InstanceLock)
        {
            return _instance ??= new PluginManager();
        }
    }

    internal IViewer FindMatch(string path)
    {
        if (string.IsNullOrEmpty(path))
            return null;

        // Unknown (third-party) plugins always participate, as before.
        EnsurePluginsLoaded(_unmappedPluginNames);

        var candidates = PluginLazyLoadMap.Resolve(path);
        EnsurePluginsLoaded(candidates);

        var matched = MatchLoaded(path);

        if (matched == null && candidates == null)
        {
            // Path not covered by the map: content-probing plugins handle most
            // of these (text, media, PDF, extension-less images) without
            // pulling in the whole plugin set.
            EnsurePluginsLoaded(PluginLazyLoadMap.ProbePluginNames);
            matched = MatchLoaded(path);
        }

        if (matched == null)
        {
            // Last resort for exotic paths: load everything, which reproduces
            // the precedence of the previous always-load-all design.
            EnsurePluginsLoaded(AllPluginNames());
            matched = MatchLoaded(path);
        }

        return (matched ?? DefaultPlugin).GetType().CreateInstance<IViewer>();
    }

    /// <summary>
    /// Finds an already loaded plugin instance by assembly name, loading its
    /// assembly first when needed (used by the more-menu cross-plugin links).
    /// </summary>
    internal IViewer FindLoadedPluginByName(string pluginName)
    {
        if (string.IsNullOrEmpty(pluginName))
            return null;

        EnsurePluginsLoaded([pluginName]);

        return LoadedPlugins.FirstOrDefault(plugin =>
            string.Equals(plugin.GetType().Assembly.GetName().Name, pluginName,
                StringComparison.OrdinalIgnoreCase));
    }

    private IEnumerable<string> AllPluginNames()
    {
        lock (_syncRoot)
        {
            return _descriptors.Select(descriptor => descriptor.Name).ToArray();
        }
    }

    private void DiscoverPlugins(string folder)
    {
        if (!Directory.Exists(folder))
            return;

        foreach (var lib in Directory.GetFiles(folder, "SpringQuickLook.Plugin.*.dll", SearchOption.AllDirectories))
        {
            var name = Path.GetFileNameWithoutExtension(lib);

            // First folder wins when the same assembly exists twice (user
            // plugins are discovered before the bundled ones).
            if (_descriptors.Any(d => string.Equals(d.Name, name, StringComparison.OrdinalIgnoreCase)))
                continue;

            _descriptors.Add(new PluginDescriptor { Name = name, DllPath = lib });

            if (!PluginLazyLoadMap.KnownPluginNames.Contains(name))
                _unmappedPluginNames.Add(name);
        }
    }

    private void EnsurePluginsLoaded(IEnumerable<string> pluginNames)
    {
        if (pluginNames == null)
            return;

        var pending = new List<PluginDescriptor>();

        lock (_syncRoot)
        {
            foreach (var name in pluginNames)
            {
                if (string.IsNullOrEmpty(name))
                    continue;

                foreach (var descriptor in _descriptors)
                {
                    if (descriptor.IsLoaded ||
                        !string.Equals(descriptor.Name, name, StringComparison.OrdinalIgnoreCase))
                        continue;

                    // Mark before loading so a broken plugin is not retried on
                    // every preview (matches the old startup behaviour).
                    descriptor.IsLoaded = true;
                    pending.Add(descriptor);
                    break;
                }
            }
        }

        if (pending.Count == 0)
            return;

        var loadedViewers = new List<IViewer>();
        var failedPlugins = new List<(string Plugin, Exception Error)>();

        foreach (var descriptor in pending)
            LoadPluginAssembly(descriptor, loadedViewers, failedPlugins);

        if (loadedViewers.Count > 0)
        {
            lock (_syncRoot)
            {
                // Same ordering as the old eager loader: priority descending,
                // ties broken by assembly name (the previous file enumeration).
                LoadedPlugins = [.. LoadedPlugins
                    .Concat(loadedViewers)
                    .OrderByDescending(plugin => plugin.Priority)
                    .ThenBy(plugin => plugin.GetType().Assembly.GetName().Name,
                        StringComparer.OrdinalIgnoreCase)];
            }
        }

        if (failedPlugins.Count > 0)
            ReportFailedPlugins(failedPlugins);
    }

    private static void LoadPluginAssembly(PluginDescriptor descriptor,
        List<IViewer> sink, List<(string Plugin, Exception Error)> failedPlugins)
    {
        try
        {
            Assembly.LoadFrom(descriptor.DllPath)
                .GetExportedTypes()
                .Where(t => !t.IsInterface && !t.IsAbstract
                    && typeof(IViewer).IsAssignableFrom(t))
                .ToList()
                .ForEach(t =>
                {
                    var viewer = t.CreateInstance<IViewer>();

                    try
                    {
                        viewer.Init();
                    }
                    catch (Exception ex)
                    {
                        ProcessHelper.WriteLog($"Failed to initialize plugin {descriptor.Name}: {ex}");
                    }

                    sink.Add(viewer);
                });
        }
        // 0x80131515: ERROR_ASSEMBLY_FILE_BLOCKED - Windows blocked the assembly due to security policy
        catch (FileLoadException ex) when (ex.HResult == unchecked((int)0x80131515) && SettingHelper.IsPortableVersion())
        {
            if (!HandleSecurityBlockedException()) throw;
        }
        catch (Exception ex)
        {
            ProcessHelper.WriteLog($"Failed to load plugin {Path.GetFileName(descriptor.DllPath)}: {ex}");
            failedPlugins.Add((Path.GetFileName(descriptor.DllPath), ex));
        }
    }

    private IViewer MatchLoaded(string path)
    {
        var snapshot = LoadedPlugins;

        return snapshot.FirstOrDefault(plugin =>
        {
            var can = false;
            try
            {
                var timer = new Stopwatch();
                timer.Start();

                can = plugin.CanHandle(path);

                timer.Stop();
                Debug.WriteLine($"{plugin.GetType()}: {can}, {timer.ElapsedMilliseconds}ms");
            }
            catch (Exception)
            {
                // ignored
            }

            return can;
        });
    }

    private void ReportFailedPlugins(List<(string Plugin, Exception Error)> failedPlugins)
    {
        lock (_syncRoot)
        {
            if (_failedPluginsNotified)
                return;

            _failedPluginsNotified = true;
        }

        var message = "The following plugins failed to load:\n\n" +
            string.Join("\n", failedPlugins.Select(f => $"• {f.Plugin}"));

        MessageBox.Show(
            message,
            "Some Plugins Failed to Load",
            MessageBoxButton.OK,
            MessageBoxImage.Warning);
    }

    /// <summary>
    /// Handles the case when Windows has blocked plugin files due to security policy.
    /// Attempts automatic unblock first, then shows manual instructions if that fails.
    /// </summary>
    /// <returns>
    /// <para>true if automatic unblock succeeded and app is restarting.</para>
    /// <para>false if manual intervention is needed and exception should be thrown.</para>
    /// </returns>
    private static bool HandleSecurityBlockedException()
    {
        var triedUnblock = SettingHelper.Get("TriedUnblock", false);
        if (!triedUnblock)
        {
            SettingHelper.Set("TriedUnblock", true);
            if (TryUnblockFilesAndRestart()) return true;
        }

        // Show manual unblock instructions if automatic unblock failed or was already attempted
        MessageBox.Show(
            """
            Windows has blocked the plugins.
            To fix this, please follow these steps:
            1. Right-click the downloaded SpringQuickLook zip file and select 'Properties'
            2. At the bottom of the Properties window, check 'Unblock'
            3. Click 'Apply' and 'OK'
            4. Extract the zip file again
            SpringQuickLook will now close. Please launch it from the unblocked folder.
            """,
            "Security Block Detected",
            MessageBoxButton.OK,
            MessageBoxImage.Error);

        return false;
    }

    /// <summary>
    /// Attempts to automatically unblock all files in the application directory using PowerShell's Unblock-File cmdlet.
    /// If successful, restarts the application to apply the changes.
    /// </summary>
    /// <returns>
    /// <para>true if the unblock command succeeded and application restart was initiated.</para>
    /// <para>false if the unblock command failed, in which case manual unblock instructions should be shown.</para>
    /// </returns>
    private static bool TryUnblockFilesAndRestart()
    {
        ProcessHelper.WriteLog("Attempting automatic unblock of plugins...");

        try
        {
            var rootDir = Path.GetDirectoryName(Assembly.GetExecutingAssembly().Location);

            if (!string.IsNullOrEmpty(rootDir) && Directory.Exists(rootDir))
            {
                foreach (var filePath in Directory.GetFiles(rootDir, "*.*", SearchOption.AllDirectories))
                {
                    if (ZoneIdentifierManager.IsZoneBlocked(filePath))
                    {
                        _ = ZoneIdentifierManager.UnblockZone(filePath);
                    }
                }
            }

            MessageBox.Show(
                """
                SpringQuickLook has detected that Windows blocked the plugins, and has attempted to unblock them.
                The application will now restart to check if the unblocking was successful.
                """,
                "Security Unblock Attempt",
                MessageBoxButton.OK,
                MessageBoxImage.Information);

            // Restart the application using TrayIconManager
            TrayIconManager.GetInstance().Restart(forced: true);
            return true;
        }
        catch (Exception e)
        {
            ProcessHelper.WriteLog($"Failed to perform automatic unblock: {e}");
            return false;
        }
    }

    private sealed class PluginDescriptor
    {
        public string Name { get; set; }

        public string DllPath { get; set; }

        public bool IsLoaded { get; set; }
    }
}