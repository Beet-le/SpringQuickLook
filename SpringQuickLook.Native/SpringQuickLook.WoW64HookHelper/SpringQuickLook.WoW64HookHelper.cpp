// Copyright © 2017-2025 QL-Win Contributors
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

#include "stdafx.h"

#include "SpringQuickLook.WoW64HookHelper.h"
#include <winuser.h>
#include <cwchar>

typedef void (__cdecl *PGCS)(PWCHAR);

#define RUN_ARG L"033A853A-E4B2-4552-9A91-E88789761C48"

#define SHARED_MEM_NAME L"QUICKLOOK_WOW64HOOKHELPER_MEM"
#define MSG_WINDOW_CLASS L"QUICKLOOK_WOW64HOOKHELPER_MSG_CLASS"

HMODULE pDll = nullptr;
PGCS pGCS = nullptr;
HWND hMsgWindow = nullptr;
UINT WM_HOOK_NOTIFY = 0;

int APIENTRY wWinMain(_In_ HINSTANCE hInstance,
                           _In_opt_                           HINSTANCE hPrevInstance,
                           _In_                           LPWSTR lpCmdLine,
                           _In_                           int nCmdShow)
{
    // do not run when double-clicking
    if (wcsstr(GetCommandLine(), RUN_ARG) == nullptr)
    {
        MessageBox(nullptr, L"This executable is not designed to launch directly.", L"SpringQuickLook.WoW64HookHelper", 0);
        return 0;
    }

    pDll = LoadLibrary(L"SpringQuickLook.Native32.dll");
    if (pDll == nullptr)
        return 0;

    pGCS = reinterpret_cast<PGCS>(GetProcAddress(pDll, "GetCurrentSelection"));
    if (pGCS == nullptr)
        return 0;

    WM_HOOK_NOTIFY = RegisterWindowMessage(L"WM_QUICKLOOK_HOOK_NOTIFY_MSG");

    WNDCLASS wc = {};
    wc.lpfnWndProc = WndProc;
    wc.lpszClassName = MSG_WINDOW_CLASS;
    if (!RegisterClass(&wc))
        return 0;

    hMsgWindow = CreateWindow(MSG_WINDOW_CLASS, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    if (hMsgWindow == nullptr)
        return 0;

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return msg.wParam;
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (msg == WM_HOOK_NOTIFY)
    {
        GetCurrentSelection();
        return 0;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

void GetCurrentSelection()
{
    if (pGCS == nullptr)
        return;

    // This function runs inside the target process. Some of them may already support Long Path.
    // Therefore, we must assume all of them support Long Path to avoid buffer overflow.
    WCHAR dllBuffer[MAX_PATH_EX] = {'\0'};
    pGCS(dllBuffer);

    auto hMapFile = OpenFileMapping(FILE_MAP_ALL_ACCESS, false, SHARED_MEM_NAME);
    if (hMapFile == nullptr)
        return;

    auto buffer = static_cast<PWCHAR>(MapViewOfFile(hMapFile, FILE_MAP_WRITE, 0, 0, 0));
    if (buffer == nullptr)
    {
        CloseHandle(hMapFile);
        return;
    }

    wcscpy_s(buffer, MAX_PATH_EX, dllBuffer);

    UnmapViewOfFile(buffer);
    CloseHandle(hMapFile);
}
