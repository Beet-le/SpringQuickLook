#include <QtGlobal>

#ifdef Q_OS_WIN

#include "app/KeyboardHook.h"

#include "app/NativeSelection.h"
#include "app/Settings.h"

#include <QTimer>

namespace {

constexpr ULONGLONG kHoldToPreviewMs = 750;
constexpr ULONGLONG kValidKeyDelayMs = 1000;
// Some keyboards/input stacks emit auto-repeat as down/up pairs while Space is
// held. A Space key-up is therefore deferred briefly: a following Space key-down
// collapses the pair into a held key (same idea as the X11 timestamp pairing).
constexpr int kSpaceReleaseDebounceMs = 300;
// 'QLTR' marker: synthetic hotkeys replayed by the app itself must be ignored.
constexpr ULONG_PTR kReplayExtraInfo = 0x514C5452;

bool isModifierKey(int vk)
{
    return vk == VK_SHIFT || vk == VK_CONTROL || vk == VK_MENU
        || vk == VK_LWIN || vk == VK_RWIN;
}

bool isValidKey(int vk)
{
    switch (vk) {
    case VK_UP:
    case VK_DOWN:
    case VK_LEFT:
    case VK_RIGHT:
    case VK_RETURN:
    case VK_SPACE:
    case VK_ESCAPE:
    case VK_F5:
    case VK_F11:
        return true;
    default:
        return false;
    }
}

bool isWindowsKeyPressed()
{
    return (GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000);
}

bool hasModifiers()
{
    return (GetAsyncKeyState(VK_CONTROL) & 0x8000)
        || (GetAsyncKeyState(VK_SHIFT) & 0x8000)
        || (GetAsyncKeyState(VK_MENU) & 0x8000);
}

bool foregroundBelongsToSelf()
{
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

} // namespace

KeyboardHook* KeyboardHook::s_instance = nullptr;

KeyboardHook::KeyboardHook(QObject* parent)
    : QObject(parent)
{
    s_instance = this;
    m_spaceUpTimer = new QTimer(this);
    m_spaceUpTimer->setSingleShot(true);
    connect(m_spaceUpTimer, &QTimer::timeout, this, [this] { flushPendingSpaceUp(); });
}

KeyboardHook::~KeyboardHook()
{
    if (m_hook)
        UnhookWindowsHookEx(m_hook);
    if (m_winEventHook)
        UnhookWinEvent(m_winEventHook);
    s_instance = nullptr;
}

bool KeyboardHook::install()
{
    m_hook = SetWindowsHookExW(WH_KEYBOARD_LL, hookProc, GetModuleHandleW(nullptr), 0);
    if (!m_hook)
        return false;

    m_winEventHook = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                                     nullptr, winEventProc, 0, 0, WINEVENT_OUTOFCONTEXT);
    return true;
}

LRESULT CALLBACK KeyboardHook::hookProc(int code, WPARAM wParam, LPARAM lParam)
{
    if (code < 0 || !s_instance)
        return CallNextHookEx(nullptr, code, wParam, lParam);

    const auto* kb = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);

    if (isWindowsKeyPressed() || kb->dwExtraInfo == kReplayExtraInfo)
        return CallNextHookEx(nullptr, code, wParam, lParam);

    const bool keyDown = wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN;
    const bool keyUp = wParam == WM_KEYUP || wParam == WM_SYSKEYUP;
    if (keyDown || keyUp)
        s_instance->dispatch(static_cast<int>(kb->vkCode), keyDown);

    // Never swallow keys; the C# edition always forwards them too.
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

void CALLBACK KeyboardHook::winEventProc(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD)
{
    // A new foreground window invalidates the previous invalid-key context.
    if (!s_instance)
        return;
    s_instance->m_lastInvalidTick = 0;
    emit s_instance->foregroundChanged();
}

void KeyboardHook::dispatch(int vk, bool keyDown)
{
    const ULONGLONG now = GetTickCount64();

    if (vk == VK_SPACE && !keyDown) {
        // Defer the release: it may be the first half of an auto-repeat pair.
        if (!m_spaceIsDown)
            return;
        m_spaceUpPending = true;
        m_pendingPreviewRequest = m_isPreviewRequest;
        m_pendingUpTick = now;
        m_spaceUpTimer->start(kSpaceReleaseDebounceMs);
        return;
    }
    if (keyDown && vk == VK_SPACE && m_spaceUpPending) {
        // Auto-repeat pair: collapse it into the held press.
        m_spaceUpPending = false;
        m_spaceUpTimer->stop();
        return;
    }
    flushPendingSpaceUp();

    if (isModifierKey(vk))
        return;

    if (!isValidKey(vk)) {
        if (keyDown && !hasModifiers())
            m_lastInvalidTick = now;
        return;
    }

    if (keyDown && hasModifiers())
        return;

    if (now - m_lastInvalidTick < kValidKeyDelayMs)
        return;
    m_lastInvalidTick = 0;

    if (keyDown && vk == VK_SPACE) {
        if (m_spaceIsDown)
            return;
        m_spaceHoldTick = now;
    }

    if (keyDown) {
        m_isPreviewRequest = NativeSelection::focusedWindowType() != NativeSelection::FocusedWindowType::Invalid
            || foregroundBelongsToSelf();
    }

    if (m_isPreviewRequest) {
        if (keyDown || vk != VK_SPACE || now - m_spaceHoldTick >= kHoldToPreviewMs) {
            if (keyDown) {
                switch (vk) {
                case VK_RETURN: emit runAndClose(); break;
                case VK_SPACE: emit togglePreview(); break;
                case VK_F5: emit reloadPreview(); break;
                case VK_F11: emit fullscreenPreview(); break;
                default: break;
                }
                if (vk == VK_SPACE)
                    m_spaceIsDown = true;
            } else {
                switch (vk) {
                case VK_UP:
                case VK_DOWN:
                case VK_LEFT:
                case VK_RIGHT:
                    emit switchPreview();
                    break;
                case VK_ESCAPE:
                    emit closePreview();
                    break;
                default: break;
                }
            }
        }
    }

    if (!keyDown) {
        m_isPreviewRequest = false;
        m_spaceIsDown = vk != VK_SPACE && m_spaceIsDown;
    }
}

void KeyboardHook::flushPendingSpaceUp()
{
    if (!m_spaceUpPending)
        return;
    m_spaceUpPending = false;
    if (m_spaceUpTimer)
        m_spaceUpTimer->stop();
    // Measure the hold at the release event, not at flush time: the GUI thread
    // can stall (e.g. first window creation) while the debounce timer is pending.
    const bool heldLongEnough = m_pendingUpTick - m_spaceHoldTick >= kHoldToPreviewMs;
    if (m_pendingPreviewRequest && heldLongEnough
        && Settings::getBool(QStringLiteral("AutoCloseHolding"), true))
        emit togglePreview();
    m_pendingPreviewRequest = false;
    m_isPreviewRequest = false;
    m_spaceIsDown = false;
}

#else // !Q_OS_WIN

#include "app/KeyboardHook.h"

#include "app/Settings.h"

#include <QStringList>

#include <X11/Xatom.h>
#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/record.h>
#include <X11/keysym.h>

#include <chrono>
#include <cstring>
#include <unistd.h>

#include <sys/select.h>

namespace {

// Xlib's default error handler terminates the process. Window probes against
// an active window that vanished in the meantime must not kill the app.
int ignoreXError(Display*, XErrorEvent*)
{
    return 0;
}

// Same timings as the Windows dispatch (KeystrokeDispatcher in the C# edition).
constexpr qint64 kHoldToPreviewMs = 750;
constexpr qint64 kValidKeyDelayMs = 1000;

constexpr unsigned int kModifierMask = ShiftMask | ControlMask | Mod1Mask | Mod4Mask;

qint64 nowMs()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

enum class LogicalKey {
    Unknown = 0, // Xlib defines None as a macro, so avoid that name
    Up,
    Down,
    Left,
    Right,
    Return,
    Space,
    Escape,
    F5,
    F11,
};

LogicalKey keysymToLogical(KeySym ks)
{
    switch (ks) {
    case XK_Up: return LogicalKey::Up;
    case XK_Down: return LogicalKey::Down;
    case XK_Left: return LogicalKey::Left;
    case XK_Right: return LogicalKey::Right;
    case XK_Return:
    case XK_KP_Enter: return LogicalKey::Return;
    case XK_space:
    case XK_KP_Space: return LogicalKey::Space;
    case XK_Escape: return LogicalKey::Escape;
    case XK_F5: return LogicalKey::F5;
    case XK_F11: return LogicalKey::F11;
    default: return LogicalKey::Unknown;
    }
}

bool isModifierKeysym(KeySym ks)
{
    switch (ks) {
    case XK_Shift_L: case XK_Shift_R:
    case XK_Control_L: case XK_Control_R:
    case XK_Alt_L: case XK_Alt_R:
    case XK_Meta_L: case XK_Meta_R:
    case XK_Super_L: case XK_Super_R:
    case XK_Hyper_L: case XK_Hyper_R:
    case XK_ISO_Level3_Shift:
    case XK_Caps_Lock: case XK_Num_Lock:
        return true;
    default:
        return false;
    }
}

Window activeWindow(Display* dpy)
{
    const Atom netActive = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", True);
    if (netActive != None) {
        Atom actualType = None;
        int actualFormat = 0;
        unsigned long nItems = 0;
        unsigned long bytesAfter = 0;
        unsigned char* prop = nullptr;
        if (XGetWindowProperty(dpy, DefaultRootWindow(dpy), netActive, 0, 1, False, XA_WINDOW,
                               &actualType, &actualFormat, &nItems, &bytesAfter, &prop) == Success
            && prop) {
            const Window w = nItems > 0 ? *reinterpret_cast<Window*>(prop) : None;
            XFree(prop);
            if (w != None)
                return w;
        }
    }
    Window focus = None;
    int revert = 0;
    XGetInputFocus(dpy, &focus, &revert);
    if (focus == None || focus == PointerRoot)
        return None; // no real focused window (e.g. WM-less Xvfb / pure Wayland)
    return focus;
}

bool windowBelongsToSelf(Display* dpy, Window w)
{
    const Atom netPid = XInternAtom(dpy, "_NET_WM_PID", True);
    if (netPid == None)
        return false;
    Atom actualType = None;
    int actualFormat = 0;
    unsigned long nItems = 0;
    unsigned long bytesAfter = 0;
    unsigned char* prop = nullptr;
    bool self = false;
    if (XGetWindowProperty(dpy, w, netPid, 0, 1, False, XA_CARDINAL, &actualType, &actualFormat,
                           &nItems, &bytesAfter, &prop) == Success
        && prop) {
        if (nItems > 0 && actualFormat == 32)
            self = *reinterpret_cast<unsigned long*>(prop) == static_cast<unsigned long>(getpid());
        XFree(prop);
    }
    return self;
}

bool isFileManagerClass(const QString& lowerClass)
{
    static const QStringList kFileManagers = {
        QStringLiteral("nautilus"), QStringLiteral("dolphin"), QStringLiteral("thunar"),
        QStringLiteral("nemo"), QStringLiteral("caja"), QStringLiteral("pcmanfm"),
        QStringLiteral("spacefm"), QStringLiteral("doublecmd"), QStringLiteral("krusader"),
        QStringLiteral("konqueror"), QStringLiteral("fman"),
    };
    for (const QString& fm : kFileManagers) {
        if (lowerClass.contains(fm))
            return true;
    }
    return false;
}

// XRecord delivers raw device events on the recorder thread. data is a raw
// 32-byte wire-format xEvent (not an Xlib XEvent union): type@0, detail
// (keycode)@1, time@4 (u32), state@28 (u16) for key events.
void recordCallback(XPointer closure, XRecordInterceptData* data)
{
    auto* self = reinterpret_cast<KeyboardHook*>(closure);
    if (data->category == XRecordFromServer && data->data) {
        const auto* raw = static_cast<const unsigned char*>(data->data);
        const int type = raw[0] & 0x7f;
        if (type == KeyPress || type == KeyRelease) {
            const int keycode = raw[1];
            uint32_t time = 0;
            uint16_t state = 0;
            std::memcpy(&time, raw + 4, sizeof(time));
            std::memcpy(&state, raw + 28, sizeof(state));
            self->onXRecordEvent(keycode, type == KeyPress, unsigned(state), time);
        }
    }
    XRecordFreeData(data);
}

} // namespace

KeyboardHook* KeyboardHook::s_instance = nullptr;

KeyboardHook::KeyboardHook(QObject* parent)
    : QObject(parent)
{
    s_instance = this;
}

KeyboardHook::~KeyboardHook()
{
    m_stop.store(true);
    if (m_recordThread.joinable())
        m_recordThread.join();
    if (m_ctrlDisplay) {
        Display* ctrl = static_cast<Display*>(m_ctrlDisplay);
        if (m_context) {
            XRecordDisableContext(ctrl, static_cast<XRecordContext>(m_context));
            XRecordFreeContext(ctrl, static_cast<XRecordContext>(m_context));
            m_context = 0;
        }
        XCloseDisplay(ctrl);
        m_ctrlDisplay = nullptr;
    }
    s_instance = nullptr;
}

bool KeyboardHook::install()
{
    // X11 global key capture through the RECORD extension (works on X11
    // sessions, XWayland and WSLg). Pure Wayland has no X server: install()
    // then reports false and the preview window's own keys still work.
    XSetErrorHandler(ignoreXError);
    Display* ctrl = XOpenDisplay(nullptr);
    if (!ctrl)
        return false;

    int major = 0;
    int minor = 0;
    if (!XRecordQueryVersion(ctrl, &major, &minor)) {
        XCloseDisplay(ctrl);
        return false;
    }

    // Map keycodes once; the recorder callback only touches plain memory.
    m_keyMap.clear();
    m_modifierKeycodes.clear();
    for (int kc = 8; kc < 256; ++kc) {
        const KeySym ks = XkbKeycodeToKeysym(ctrl, static_cast<KeyCode>(kc), 0, 0);
        if (ks == NoSymbol)
            continue;
        const LogicalKey key = keysymToLogical(ks);
        if (key != LogicalKey::Unknown)
            m_keyMap.insert(kc, int(key));
        if (isModifierKeysym(ks))
            m_modifierKeycodes.insert(kc);
    }

    auto* range = XRecordAllocRange();
    if (!range) {
        XCloseDisplay(ctrl);
        return false;
    }
    range->device_events.first = KeyPress;
    range->device_events.last = KeyRelease;
    XRecordClientSpec clients = XRecordAllClients;
    const XRecordContext ctx = XRecordCreateContext(ctrl, 0, &clients, 1, &range, 1);
    XFree(range);
    if (!ctx) {
        XCloseDisplay(ctrl);
        return false;
    }
    XSync(ctrl, False);

    m_ctrlDisplay = ctrl;
    m_context = static_cast<unsigned long>(ctx);
    m_stop.store(false);
    m_recordThread = std::thread([this] { recordLoop(); });
    return true;
}

// Recorder thread: async RECORD loop so a deferred key release is flushed as
// soon as the event batch ends (a real release has no paired repeat press).
void KeyboardHook::recordLoop()
{
    Display* data = XOpenDisplay(nullptr);
    if (!data)
        return;
    if (!XRecordEnableContextAsync(data, static_cast<XRecordContext>(m_context),
                                   recordCallback, reinterpret_cast<XPointer>(this))) {
        XCloseDisplay(data);
        return;
    }

    const int fd = ConnectionNumber(data);
    while (!m_stop.load()) {
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(fd, &fds);
        timeval tv{0, 50000}; // 50 ms wakeups keep shutdown responsive
        const int ready = select(fd + 1, &fds, nullptr, nullptr, &tv);
        if (ready > 0 && FD_ISSET(fd, &fds)) {
            XRecordProcessReplies(data);
            flushPendingRelease();
        }
    }
    XCloseDisplay(data);
}

void KeyboardHook::onXRecordEvent(int keycode, bool keyDown, unsigned int state,
                                  unsigned long time)
{
    if (keyDown) {
        if (m_pendingRelease && m_pendingCode == keycode && m_pendingTime == time) {
            // Auto-repeat pair (synthetic release + press with one timestamp):
            // collapse it into a held key, like Windows' repeated WM_KEYDOWN.
            m_pendingRelease = false;
            dispatchKey(keycode, true, state);
            return;
        }
        flushPendingRelease();
        dispatchKey(keycode, true, state);
        return;
    }

    // Defer the release until the next event shows whether it is the first
    // half of an auto-repeat pair.
    flushPendingRelease();
    m_pendingRelease = true;
    m_pendingCode = keycode;
    m_pendingState = state;
    m_pendingTime = time;
}

void KeyboardHook::flushPendingRelease()
{
    if (!m_pendingRelease)
        return;
    m_pendingRelease = false;
    dispatchKey(m_pendingCode, false, m_pendingState);
}

bool KeyboardHook::isPreviewContext()
{
    Display* dpy = static_cast<Display*>(m_ctrlDisplay);
    if (!dpy)
        return true;
    const Window active = activeWindow(dpy);
    if (active == None)
        return true; // no EWMH focus info (e.g. pure Wayland): keep clipboard preview usable
    if (windowBelongsToSelf(dpy, active))
        return true; // the preview window itself has focus: arrows/Esc/F5/F11 act on it
    XClassHint hint{};
    if (XGetClassHint(dpy, active, &hint)) {
        QString cls;
        if (hint.res_class)
            cls += QString::fromLatin1(hint.res_class);
        if (hint.res_name)
            cls += QLatin1Char(' ') + QString::fromLatin1(hint.res_name);
        if (hint.res_name)
            XFree(hint.res_name);
        if (hint.res_class)
            XFree(hint.res_class);
        cls = cls.toLower();
        if (!cls.trimmed().isEmpty())
            return isFileManagerClass(cls);
    }
    // Unknown foreground class: mirror the "Empty workspace" allowance and
    // let the clipboard check in WindowManager decide whether there is a target.
    return true;
}

void KeyboardHook::dispatchKey(int keycode, bool keyDown, unsigned int state)
{
    const qint64 now = nowMs();

    if (m_modifierKeycodes.contains(keycode))
        return;

    const auto it = m_keyMap.constFind(keycode);
    if (it == m_keyMap.constEnd()) {
        if (keyDown && !(state & kModifierMask))
            m_lastInvalidTick = now;
        return;
    }
    const LogicalKey key = static_cast<LogicalKey>(it.value());

    if (keyDown && (state & kModifierMask))
        return;

    if (now - m_lastInvalidTick < kValidKeyDelayMs)
        return;
    m_lastInvalidTick = 0;

    if (keyDown && key == LogicalKey::Space) {
        if (m_spaceIsDown)
            return;
        m_spaceHoldTick = now;
    }

    if (keyDown)
        m_isPreviewRequest = isPreviewContext();

    if (m_isPreviewRequest) {
        if (keyDown || key != LogicalKey::Space || now - m_spaceHoldTick >= kHoldToPreviewMs) {
            if (keyDown) {
                switch (key) {
                case LogicalKey::Return: emit runAndClose(); break;
                case LogicalKey::Space: emit togglePreview(); break;
                case LogicalKey::F5: emit reloadPreview(); break;
                case LogicalKey::F11: emit fullscreenPreview(); break;
                default: break;
                }
                if (key == LogicalKey::Space)
                    m_spaceIsDown = true;
            } else {
                switch (key) {
                case LogicalKey::Up:
                case LogicalKey::Down:
                case LogicalKey::Left:
                case LogicalKey::Right:
                    emit switchPreview();
                    break;
                case LogicalKey::Escape:
                    emit closePreview();
                    break;
                case LogicalKey::Space:
                    if (Settings::getBool(QStringLiteral("AutoCloseHolding"), true))
                        emit togglePreview();
                    break;
                default: break;
                }
            }
        }
    }

    if (!keyDown) {
        m_isPreviewRequest = false;
        m_spaceIsDown = key != LogicalKey::Space && m_spaceIsDown;
    }
}

#endif // Q_OS_WIN