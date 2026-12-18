#pragma once

#include <QObject>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <QHash>
#include <QSet>

#include <atomic>
#include <thread>
#endif

// Global keyboard hook + the KeystrokeDispatcher logic from the C# edition:
// valid-key filtering, 1s invalid-key suppression, 750ms space-hold-to-close,
// foreground window validation and foreground-change reset.
// Windows uses WH_KEYBOARD_LL; X11 (incl. XWayland / WSLg) uses the XRecord
// extension. Where neither exists install() fails and the preview window still
// handles its in-window keys (Esc close).
class KeyboardHook : public QObject
{
    Q_OBJECT
public:
    explicit KeyboardHook(QObject* parent = nullptr);
    ~KeyboardHook() override;

    bool install();

#ifndef Q_OS_WIN
    // XRecord event entry point; runs on the recorder thread.
    void onXRecordEvent(int keycode, bool keyDown, unsigned int state, unsigned long time);
#endif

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
#ifdef Q_OS_WIN
    static LRESULT CALLBACK hookProc(int code, WPARAM wParam, LPARAM lParam);
    static void CALLBACK winEventProc(HWINEVENTHOOK hook, DWORD event, HWND hwnd,
                                      LONG idObject, LONG idChild, DWORD thread, DWORD time);
    void dispatch(int vk, bool keyDown);
    void flushPendingSpaceUp();

    HHOOK m_hook = nullptr;
    HWINEVENTHOOK m_winEventHook = nullptr;
    bool m_spaceIsDown = false;
    bool m_isPreviewRequest = false;
    bool m_spaceUpPending = false;
    bool m_pendingPreviewRequest = false;
    class QTimer* m_spaceUpTimer = nullptr;
    ULONGLONG m_spaceHoldTick = 0;
    ULONGLONG m_pendingUpTick = 0;
    ULONGLONG m_lastInvalidTick = 0;
#else
    void recordLoop();
    void flushPendingRelease();
    void dispatchKey(int keycode, bool keyDown, unsigned int state);
    bool isPreviewContext();

    QHash<int, int> m_keyMap;     // X keycode -> logical key
    QSet<int> m_modifierKeycodes; // Shift/Ctrl/Alt/Super/... keycodes
    void* m_ctrlDisplay = nullptr; // Display* control connection
    unsigned long m_context = 0;   // XRecordContext
    std::thread m_recordThread;
    std::atomic<bool> m_stop{false};
    // Auto-repeat pair filtering: X11 emits KeyRelease+KeyPress with the same
    // timestamp while a key is held.
    bool m_pendingRelease = false;
    int m_pendingCode = 0;
    unsigned int m_pendingState = 0;
    unsigned long m_pendingTime = 0;
    bool m_spaceIsDown = false;
    bool m_isPreviewRequest = false;
    qint64 m_spaceHoldTick = 0;
    qint64 m_lastInvalidTick = 0;
#endif

    static KeyboardHook* s_instance;
};
