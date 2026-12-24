// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Benco
// The icon picker comes from IconicFolders. Its texts go through the catalogs of Tile in Start.
#pragma once
#include "language.h"
#include <string>
namespace iconic {
inline std::wstring tr(PCWSTR text) { return tis::tr(text); }
}
