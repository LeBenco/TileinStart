#include "language.h"
#include "menu.h"
#include <atomic>
#include <fstream>
#include <iterator>

namespace tis {
namespace {
// Filled once at startup. Worker threads can then read a catalog without locking.
std::map<wstring,language::Catalog,Insensitive> catalogs;
std::atomic<const language::Catalog*> current{};
std::atomic<bool> matchesWindows{true};

wstring decode(const std::string& bytes) {
    const auto size=static_cast<int>(bytes.size());
    wstring text(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),size,nullptr,0),0);
    MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),size,text.data(),static_cast<int>(text.size()));
    return text;
}
bool starts(const wstring& line,PCWSTR prefix) {return line.rfind(prefix,0)==0;}
// Reads the quoted part of a line.
wstring unquote(const wstring& line) {
    const auto first=line.find(L'"'),last=line.rfind(L'"');
    wstring text;
    if (first==last) return text;
    for (auto i=first+1;i<last;++i) {
        auto c=line[i];
        if (c==L'\\' && i+1<last) {
            c=line[++i];
            if (c==L'n') c=L'\n';
            else if (c==L't') c=L'\t';
            else if (c==L'r') c=L'\r';
        }
        text+=c;
    }
    return text;
}
struct Entry {
    wstring id,text;
    bool complete=false,ignored=false;
};
wstring primary(const wstring& tag) {return tag.substr(0,tag.find(L'-'));}
// Prefers the exact region, then the language alone, then another region.
wstring closest(const wstring& tag) {
    if (catalogs.count(tag)) return tag;
    if (catalogs.count(primary(tag))) return primary(tag);
    for (const auto& entry:catalogs) if (same(primary(entry.first),primary(tag))) return entry.first;
    return {};
}
vector<wstring> windowsLanguages() {
    ULONG count=0,size=0;
    if (!GetUserPreferredUILanguages(MUI_LANGUAGE_NAME,&count,nullptr,&size)) return {};
    wstring buffer(size,0);
    if (!GetUserPreferredUILanguages(MUI_LANGUAGE_NAME,&count,buffer.data(),&size)) return {};
    vector<wstring> tags;
    for (auto tag=buffer.c_str();*tag;tag+=wcslen(tag)+1) tags.emplace_back(tag);
    return tags;
}
void merge(const wstring& tag,const std::string& file) {
    auto& catalog=catalogs[tag];
    for (const auto& entry:language::parse(file)) catalog[entry.first]=entry.second;
}
}
PCWSTR tr(PCWSTR text) {
    const auto* catalog=current.load();
    if (!catalog) return text;
    const auto found=catalog->find(text);
    return found==catalog->end()?text:found->second.c_str();
}
wstring tr(PCWSTR text,const wstring& value) {
    wstring result=tr(text);
    if (const auto at=result.find(L"{0}");at!=wstring::npos) result.replace(at,3,value);
    return result;
}
wstring groupTitle(const wstring& name) {
    if (untitled(name)) return {};
    for (auto known:{N_(L"Pinned"),N_(L"New")}) if (name==known) return tr(known);
    constexpr auto created=N_(L"New group");
    if (!starts(name,created)) return name;
    const auto number=name.substr(wcslen(created));
    const bool numbered=number.size()>1 && number[0]==L' ' &&
                        number.find_first_not_of(L"0123456789",1)==wstring::npos;
    return number.empty() || numbered?tr(created)+number:name;
}
namespace language {
// The subset of the PO format needed here: no contexts and no plural forms.
Catalog parse(const std::string& file) {
    Catalog catalog;
    const auto content=decode(file);
    Entry entry;
    auto* target=&entry.id;
    const auto finish=[&] {
        if (!entry.complete) return;
        if (!entry.ignored && !entry.id.empty() && !entry.text.empty()) catalog[entry.id]=entry.text;
        entry={};
    };
    for (size_t start=0;start<content.size();) {
        const auto end=std::min(content.find(L'\n',start),content.size());
        auto line=content.substr(start,end-start);
        start=end+1;
        line.erase(0,line.find_first_not_of(L" \t\r\xfeff"));
        if (line.empty()) continue;
        if (line[0]==L'#') {
            finish();
            // Tools mark a doubtful translation as fuzzy. Gettext skips it too.
            if (starts(line,L"#,") && line.find(L"fuzzy")!=wstring::npos) entry.ignored=true;
            continue;
        }
        if (starts(line,L"msgctxt") || starts(line,L"msgid_plural")) {
            finish();
            entry.ignored=true;
            target=&entry.text;
        } else if (starts(line,L"msgid")) {
            finish();
            entry.text.clear();
            target=&entry.id;
        } else if (starts(line,L"msgstr")) {
            entry.complete=true;
            target=&entry.text;
        } else if (line[0]!=L'"') continue;
        *target+=unquote(line);
    }
    finish();
    return catalog;
}
void load(const vector<fs::path>& folders) {
    // English is the language of the source texts: its catalog stays empty.
    catalogs[L"en"];
    const auto module=GetModuleHandleW(nullptr);
    if (const auto found=FindResourceW(module,MAKEINTRESOURCEW(ID_FRENCH),RT_RCDATA)) {
        if (const auto* data=static_cast<const char*>(LockResource(LoadResource(module,found))))
            merge(L"fr",{data,SizeofResource(module,found)});
    }
    for (const auto& folder:folders) {
        std::error_code error;
        for (fs::directory_iterator it(folder,error),end;!error && it!=end;it.increment(error)) {
            auto tag=it->path().stem().wstring();
            std::replace(tag.begin(),tag.end(),L'_',L'-');
            if (!same(it->path().extension().wstring(),L".po") || !IsValidLocaleName(tag.c_str())) continue;
            std::ifstream file(it->path(),std::ios::binary);
            merge(tag,{std::istreambuf_iterator<char>(file),{}});
        }
    }
}
vector<Choice> choices() {
    vector<Choice> result;
    for (const auto& entry:catalogs) {
        wchar_t name[128]{};
        if (!GetLocaleInfoEx(entry.first.c_str(),LOCALE_SNATIVEDISPLAYNAME,name,ARRAYSIZE(name)))
            wcsncpy_s(name,entry.first.c_str(),_TRUNCATE);
        CharUpperBuffW(name,1);
        result.push_back({entry.first,name});
    }
    return result;
}
void select(const wstring& tag) {
    const auto system=windowsLanguages();
    auto chosen=closest(tag);
    for (auto it=system.begin();chosen.empty() && it!=system.end();++it) chosen=closest(*it);
    // English is the most widely readable choice for any other Windows language.
    if (chosen.empty()) chosen=closest(L"en");
    const auto found=catalogs.find(chosen);
    current=found==catalogs.end()?nullptr:&found->second;
    matchesWindows=!system.empty() && same(primary(system.front()),primary(chosen));
}
bool native() {return matchesWindows;}
}
}
