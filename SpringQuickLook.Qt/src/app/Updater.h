#pragma once

class TrayIcon;

// Update check ported from the C# Updater: queries the GitHub releases API and
// notifies via the tray. The detailed markdown release-notes preview is deferred.
namespace Updater {

void checkForUpdates(TrayIcon* tray, bool silent = false);

} // namespace Updater