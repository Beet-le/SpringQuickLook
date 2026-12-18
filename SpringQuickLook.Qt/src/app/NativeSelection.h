#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

// Loads the existing SpringQuickLook.Native64.dll (cdecl exports) to detect the
// focused window type and to retrieve the current Explorer selection via COM.
namespace NativeSelection {

enum class FocusedWindowType {
    Invalid = 0,
    Desktop,
    Explorer,
    Dialog,
    Everything,
    DOpus,
    MultiCommander,
    IDM,
    FilePilot,
    DeskBox,
};

bool init(); // load library + call Init(); false when the DLL is unavailable
FocusedWindowType focusedWindowType();

// Blocking COM call; must run on a thread with COM initialized (STA).
// Resolves .lnk shortcuts, mirroring the C# NativeMethods.SpringQuickLook wrapper.
QString currentSelection();
// All previewable files currently selected/copied (Windows: single selection;
// other platforms: every file on the clipboard file list, in display order).
QStringList currentSelectionList();

} // namespace NativeSelection

// Worker living on a dedicated STA thread so COM never blocks the GUI thread.
class SelectionWorker : public QObject
{
    Q_OBJECT
public slots:
    void fetch();
signals:
    void ready(const QString& path);
};