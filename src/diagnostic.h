// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Benco
// Temporary diagnostic of the icon picker, added in version 1.0.16: on one Windows 11 PC the hosted
// file dialog stays a window of its own. Each step is written to "TileinStart-diagnostic.log" at
// the root of the Documents folder. Remove this module and its calls once the cause is known.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace tis {
// One line: time, thread, text. Never throws; does nothing when the log cannot be opened.
void diag(_In_z_ _Printf_format_string_ const wchar_t* format,...) noexcept;
// Class, title, process, thread, styles, parent, owner, root and rectangle of a window.
void diagWindow(const wchar_t* label,HWND window) noexcept;
// Visible top-level windows of this process, visible dialogs of other processes, modules from outside Windows.
void diagSnapshot(const wchar_t* label) noexcept;
// The callers of the current function, as module+offset.
void diagStack(const wchar_t* label) noexcept;
}
