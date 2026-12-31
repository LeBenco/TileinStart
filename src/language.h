#pragma once
#include "platform.h"

// Marks a text that is translated later, when it is displayed.
#define N_(text) text

namespace tis {
// Source texts are in English and serve as keys, as in gettext. A text without
// a translation is returned unchanged. Results stay valid until the program ends.
PCWSTR tr(PCWSTR text);
wstring tr(PCWSTR text,const wstring& value); // {0} receives the value.
// Default group names are stored in English and translated for display only. Empty without a title.
wstring groupTitle(const wstring& name);

namespace language {
using Catalog=std::map<wstring,wstring,std::less<>>;
Catalog parse(const std::string& file);
struct Choice {
    wstring tag,name;
};
// Reads the built-in catalogs, then the .po files of each folder. Later texts win.
void load(const vector<fs::path>& folders);
vector<Choice> choices();
// An empty or unavailable tag follows Windows.
void select(const wstring& tag);
// True when Windows itself is displayed in the current language.
bool native();
}
}
