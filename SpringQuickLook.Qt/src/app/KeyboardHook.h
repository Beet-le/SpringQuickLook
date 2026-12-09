#pragma once

#include <QObject>

#include <windows.h>

// Global WH_KEYBOARD_LL hook + the KeystrokeDispatcher logic from the C# edition:
// valid-key filtering, 1s invalid-key suppression, 750ms space-hold-to-close,
// foreground window validation and foreground-change reset.
class KeyboardHook : public QObject
{
    Q_OBJECT
public:
    explicit KeyboardHook(QObject* parent = nullptr);
    ~KeyboardHook() override;

    bool install();

signals:
    void togglePreview();
    void closePreview();
    void switchPreview();
    void reloadPreview();
    void fullscreenPreview();
    void runAndClose();
    // System foreground window changed (EVENT_SYSTEM_FOREGROUND).
    void foregroundChanged();

private:
    static LRESULT CALLBACK hookProc(int code, WPARAM wParam, LPARAM lParam);
    static void CALLBACK winEventProc(HWINEVENTHOOK hook, DWORD event, HWND hwnd,
                                      LONG idObject, LONG idChild, DWORD thread, DWORD time);
    void dispatch(int vk, bool keyDown);

    static KeyboardHook* s_instance;

    HHOOK m_hook = nullptr;
    HWINEVENTHOOK m_winEventHook = nullptr;
    bool m_spaceIsDown = false;
    bool m_isPreviewRequest = false;
    ULONGLONG m_spaceHoldTick = 0;
    ULONGLONG m_lastInvalidTick = 0;
};