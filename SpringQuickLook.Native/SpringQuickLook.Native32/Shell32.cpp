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

#include "stdafx.h"

#include "Shell32.h"
#include "HelperMethods.h"
#include "DialogHook.h"
#include "Everything.h"
#include "DOpus.h"
#include "MultiCommander.h"
#include "IDMan.h"
#include "FilePilot.h"
#include "DeskBox.h"

using namespace std;

namespace
{
    class ComInitialization
    {
    public:
        ComInitialization() : result_(CoInitialize(nullptr))
        {
        }

        ~ComInitialization()
        {
            if (SUCCEEDED(result_))
                CoUninitialize();
        }

        bool IsReady() const
        {
            return SUCCEEDED(result_) || result_ == RPC_E_CHANGED_MODE;
        }

    private:
        HRESULT result_;
    };
}

Shell32::FocusedWindowType Shell32::GetFocusedWindowType()
{
    auto hwndfg = GetForegroundWindow();

    if (HelperMethods::IsCursorActivated(hwndfg))
        return INVALID;

    WCHAR classBuffer[MAX_PATH] = { '\0' };
    if (GetClassName(hwndfg, classBuffer, MAX_PATH) == 0)
        return INVALID;

    if (wcscmp(classBuffer, MULTICMD_CLASS) == 0)
    {
        return MULTICOMMANDER;
    }
    if (wcscmp(classBuffer, L"dopus.lister") == 0)
    {
        return DOPUS;
    }
     if (Everything::MatchClass(classBuffer))
    {
        return EVERYTHING;
    }
    if (FilePilot::MatchWindow(hwndfg))
    {
        return FILEPILOT;
    }
    if (wcscmp(classBuffer, L"WorkerW") == 0 || wcscmp(classBuffer, L"Progman") == 0)
    {
        if (FindWindowEx(hwndfg, nullptr, L"SHELLDLL_DefView", nullptr) != nullptr)
        {
            return DESKTOP;
        }
    }
    if (wcscmp(classBuffer, L"ExploreWClass") == 0 || wcscmp(classBuffer, L"CabinetWClass") == 0)
    {
        if (!HelperMethods::IsExplorerSearchBoxFocused())
        {
            return EXPLORER;
        }
    }
    if (wcscmp(classBuffer, L"#32770") == 0)
    {
        WCHAR titleBuffer[512] = { L'\0' };
        GetWindowText(hwndfg, titleBuffer, 512);
        if (wcsncmp(titleBuffer, L"Internet Download Manager", 25) == 0)
        {
            return IDM;
        }

        if (FindWindowEx(hwndfg, nullptr, L"DUIViewWndClassName", nullptr) != nullptr)
        {
            if (!HelperMethods::IsExplorerSearchBoxFocused())
            {
                return DIALOG;
            }
        }
    }
    if (DeskBox::MatchWindow(hwndfg))
    {
        return DESKBOX;
    }

    return INVALID;
}

void Shell32::GetCurrentSelection(PWCHAR buffer)
{
    if (buffer == nullptr)
        return;

    buffer[0] = L'\0';

    switch (GetFocusedWindowType())
    {
    case DESKTOP:
         getSelectedFromDesktop(buffer);
        break;
    case EXPLORER:
        getSelectedFromExplorer(buffer);
        break;
    case DIALOG:
        DialogHook::GetSelected(buffer);
        break;
    case EVERYTHING:
        Everything::GetSelected(buffer);
        break;
    case DOPUS:
        DOpus::GetSelected(buffer);
        break;
    case MULTICOMMANDER:
        MultiCommander::GetSelected(buffer);
        break;
    case IDM:
        IDMan::GetSelected(buffer);
        break;
    case FILEPILOT:
        FilePilot::GetSelected(buffer);
        break;
    case DESKBOX:
        DeskBox::GetSelected(buffer);
        break;
    default:
        break;
    }
}

void Shell32::getSelectedFromExplorer(PWCHAR buffer)
{
    ComInitialization comInitialization;
    if (!comInitialization.IsReady())
        return;

    ComPtr<IShellWindows> psw;
    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&psw))))
        return;

    auto hwndfgw = GetForegroundWindow();

    long count = 0;
    if (FAILED(psw->get_Count(&count)))
        return;

    for (auto i = 0; i < count; i++)
    {
        VARIANT vi;
        VariantInit(&vi);
        V_VT(&vi) = VT_I4;
        V_I4(&vi) = i;

        ComPtr<IDispatch> pdisp;
        if (S_OK != psw->Item(vi, &pdisp))
            continue;

        ComPtr<IServiceProvider> psp;
        if (FAILED(pdisp.As(&psp)))
            continue;

        ComPtr<IShellBrowser> psb;
        if (FAILED(psp->QueryService(IID_IShellBrowser, IID_PPV_ARGS(&psb))))
            continue;

        HWND phwnd;
        if (FAILED(psb->GetWindow(&phwnd)))
            continue;

        // Only accept the actual foreground Explorer window. Normalize both
        // sides to their top-level frame: with tabbed Explorer (Win11) the
        // shell browser may report the ShellTabWindowClass tab child instead
        // of the CabinetWClass frame, and the old ShellTabWindowClass guard
        // degenerated when that child was absent, letting the first
        // enumerated window (usually the Desktop) hijack the selection.
        if (GetAncestor(phwnd, GA_ROOT) != GetAncestor(hwndfgw, GA_ROOT))
            continue;

        if (HelperMethods::IsCursorActivated(hwndfgw))
            continue;

        HelperMethods::GetSelectedInternal(psb, buffer);
        return;
    }
}

void Shell32::getSelectedFromDesktop(PWCHAR buffer)
{
    ComInitialization comInitialization;
    if (!comInitialization.IsReady())
        return;

    ComPtr<IShellWindows> psw;
    ComPtr<IWebBrowserApp> pwba;

    if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&psw))))
        return;

    VARIANT pvarLoc;
    VariantInit(&pvarLoc);
    ComPtr<IDispatch> pdisp;
    long phwnd;
    const auto findResult = psw->FindWindowSW(&pvarLoc, &pvarLoc, SWC_DESKTOP, &phwnd, SWFO_NEEDDISPATCH, &pdisp);
    VariantClear(&pvarLoc);
    if (FAILED(findResult))
        return;

    if (FAILED(pdisp.As(&pwba)))
        return;

    if (HelperMethods::IsCursorActivated(reinterpret_cast<HWND>(LongToHandle(phwnd))))
        return;

    ComPtr<IServiceProvider> psp;
    if (FAILED(pwba.As(&psp)))
        return;

    ComPtr<IShellBrowser> psb;
    if (FAILED(psp->QueryService(IID_IShellBrowser, IID_PPV_ARGS(&psb))))
        return;

    HelperMethods::GetSelectedInternal(psb, buffer);
}
