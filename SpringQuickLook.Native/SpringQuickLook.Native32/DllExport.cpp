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
#include "WoW64HookHelper.h"
#include "DOpus.h"
#include "MultiCommander.h"
#include "IDMan.h"
#include "DeskBox.h"

#define EXPORT extern "C" __declspec(dllexport)

EXPORT void Init()
{
#ifdef WIN64
    WoW64HookHelper::Launch();
#endif
    DOpus::PrepareMessageWindow();
    MultiCommander::PrepareMessageWindow();
}

EXPORT Shell32::FocusedWindowType GetFocusedWindowType()
{
    try
    {
        return Shell32::GetFocusedWindowType();
    }
    catch (...)
    {
        return Shell32::INVALID;
    }
}

EXPORT void GetCurrentSelection(PWCHAR buffer)
{
    if (buffer == nullptr)
        return;

    buffer[0] = L'\0';
    try
    {
        Shell32::GetCurrentSelection(buffer);
    }
    catch (...)
    {
        buffer[0] = L'\0';
    }
}
