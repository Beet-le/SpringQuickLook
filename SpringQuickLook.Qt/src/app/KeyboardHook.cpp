#include "app/KeyboardHook.h"

#include "app/NativeSelection.h"
#include "app/Settings.h"

namespace {

constexpr ULONGLONG kHoldToPreviewMs = 750;
constexpr ULONGLONG kValidKeyDelayMs = 1000;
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
                case VK_SPACE:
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
        m_spaceIsDown = vk != VK_SPACE && m_spaceIsDown;
    }
}