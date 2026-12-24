// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Benco
#pragma once
#include "icons.h"
namespace iconic {
// An image or icon file, or an icon inside an EXE or DLL (index as in IconResource).
struct IconChoice { fs::path source; int index=0; };
bool pickIcon(HWND owner,const std::wstring& caption,const IconChoice& current,IconChoice& result);
}
namespace tis {
// Modal for the owner. False when cancelled or when the picker could not open.
bool chooseIcon(HWND owner,const std::wstring& caption,std::wstring& image,int& index) noexcept;
}
