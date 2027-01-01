#pragma once
#include "platform.h"
#include <string>

namespace tis {
// A vector picture in the SVG format, which GDI+ cannot read. Direct2D draws it on a transparent
// square, with the elements it knows. Nothing when the file is not one.
Picture drawing(const std::string& file);
}
