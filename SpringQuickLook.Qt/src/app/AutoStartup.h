#pragma once

// Startup-folder shortcut management, mirroring the C# AutoStartupHelper
// (IShellLinkW .lnk with the /autorun argument).
namespace AutoStartup {

bool isAutorun();
bool create();
bool remove();

} // namespace AutoStartup