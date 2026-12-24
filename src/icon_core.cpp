// SPDX-License-Identifier: GPL-3.0-only
// Copyright (C) 2026 Benco
// From IconicFolders (core.cpp): the read-only part needed to load an icon.
#include "icon_core.h"
#include <wil/resource.h>
#include <wil/result.h>
#include <algorithm>
#include <cwctype>

namespace iconic {
namespace {
std::wstring trim(std::wstring s) {
    auto first = s.find_first_not_of(L" \t\r");
    if (first == s.npos) return {};
    return s.substr(first, s.find_last_not_of(L" \t\r") - first + 1);
}
bool equal(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), static_cast<int>(a.size()), b.c_str(), static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}
struct Line { std::wstring body, end; bool shell = false, section = false; std::wstring key; size_t value = 0; };
std::vector<Line> lines(const std::wstring& text) {
    std::vector<Line> out; bool shell = false;
    for (size_t p = 0; p < text.size();) {
        size_t e = text.find_first_of(L"\r\n", p); if (e == text.npos) e = text.size();
        Line line; line.body = text.substr(p, e-p);
        size_t next = e;
        if (next < text.size()) { ++next; if (text[e] == L'\r' && next < text.size() && text[next] == L'\n') ++next; }
        line.end = text.substr(e, next-e); p = next;
        auto t = trim(line.body);
        if (!t.empty() && t.front() == L'[' && t.back() == L']') { line.section = true; shell = equal(trim(t.substr(1,t.size()-2)), L".ShellClassInfo"); }
        line.shell = shell;
        size_t eq = line.body.find(L'=');
        if (shell && !line.section && !t.empty() && t[0] != L';' && t[0] != L'#' && eq != t.npos) {
            line.key = trim(line.body.substr(0,eq)); line.value = eq+1;
            while (line.value < line.body.size() && (line.body[line.value] == L' ' || line.body[line.value] == L'\t')) ++line.value;
        }
        out.push_back(std::move(line));
    }
    return out;
}
bool prefixed(const std::wstring& text, const wchar_t* prefix) { return text.rfind(prefix,0)==0; }
fs::path ioPath(const fs::path& input) {
    auto path=fs::absolute(input).lexically_normal().native();
    if(path.size()<MAX_PATH||prefixed(path,L"\\\\?\\"))return path;
    return prefixed(path,L"\\\\")?L"\\\\?\\UNC\\"+path.substr(2):L"\\\\?\\"+path;
}
DWORD attrs(const fs::path& path) {
    auto native=ioPath(path);DWORD a = GetFileAttributesW(native.c_str());
    if (a == INVALID_FILE_ATTRIBUTES) { DWORD e = GetLastError(); if (e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND) THROW_WIN32(e); }
    return a;
}
void regular(const fs::path& path) {
    DWORD a = attrs(path); THROW_WIN32_IF(ERROR_FILE_NOT_FOUND, a == INVALID_FILE_ATTRIBUTES);
    THROW_WIN32_IF(ERROR_REPARSE_TAG_INVALID, (a & FILE_ATTRIBUTE_REPARSE_POINT)!=0);
    THROW_WIN32_IF(ERROR_DIRECTORY, (a & FILE_ATTRIBUTE_DIRECTORY)!=0);
}
IconInfo infoFrom(const fs::path& folder, const Ini& ini) {
    IconInfo info; info.resource=ini.icon(); auto value=trim(info.resource);
    if (value.empty()) return info;
    size_t comma=value.rfind(L',');
    if (comma!=value.npos) {
        auto number=trim(value.substr(comma+1)); size_t used=0;
        try { info.index=std::stoi(number,&used); } catch(...) { THROW_WIN32(ERROR_INVALID_DATA); }
        THROW_WIN32_IF(ERROR_INVALID_DATA,used!=number.size());
        value=trim(value.substr(0,comma));
    }
    if (value.size()>1 && value.front()==L'"' && value.back()==L'"') value=value.substr(1,value.size()-2);
    wchar_t expanded[32768]; DWORD n=ExpandEnvironmentStringsW(value.c_str(),expanded,32768);
    THROW_WIN32_IF(ERROR_FILENAME_EXCED_RANGE,!n || n>32768);
    info.source=fs::path(expanded); if (info.source.is_relative()) info.source=folder/info.source;
    info.source=ioPath(info.source);
    return info;
}
}

Ini::Ini(const std::vector<unsigned char>& bytes) : encoding_(Encoding::Utf16LE) {
    if (bytes.empty()) return;
    size_t start=0;
    if (bytes.size()>=2 && ((bytes[0]==255&&bytes[1]==254)||(bytes[0]==254&&bytes[1]==255))) {
        encoding_=bytes[0]==255?Encoding::Utf16LE:Encoding::Utf16BE;
        THROW_WIN32_IF(ERROR_NO_UNICODE_TRANSLATION,bytes.size()%2!=0);
        for(size_t i=2;i<bytes.size();i+=2) text_.push_back(static_cast<wchar_t>(encoding_==Encoding::Utf16LE?bytes[i]|(bytes[i+1]<<8):(bytes[i]<<8)|bytes[i+1]));
    } else {
        bool bom=bytes.size()>=3&&bytes[0]==239&&bytes[1]==187&&bytes[2]==191; start=bom?3:0;
        // BOM-less INI files use the Windows ANSI code page, even when their
        // ASCII bytes also happen to be valid UTF-8.
        encoding_=bom?Encoding::Utf8Bom:Encoding::Ansi;
        for(size_t i=start;i<bytes.size();++i) text_.push_back(bytes[i]);
    }
    THROW_WIN32_IF(ERROR_INVALID_DATA,text_.find(L'\0')!=text_.npos);
}
std::wstring Ini::decodeValue(const std::wstring& s) const {
    if (encoding_==Encoding::Utf16LE||encoding_==Encoding::Utf16BE||s.empty()) return s;
    std::string bytes; for(wchar_t c:s) bytes.push_back(static_cast<char>(c));
    UINT cp=encoding_==Encoding::Ansi?CP_ACP:CP_UTF8;
    int n=MultiByteToWideChar(cp,0,bytes.data(),static_cast<int>(bytes.size()),nullptr,0); THROW_LAST_ERROR_IF(!n);
    std::wstring out(n,0); MultiByteToWideChar(cp,0,bytes.data(),static_cast<int>(bytes.size()),out.data(),n); return out;
}
std::wstring Ini::icon() const {
    std::wstring legacy,index=L"0";
    for(const auto& line:lines(text_)) {
        if(equal(line.key,L"IconResource")) return decodeValue(trim(line.body.substr(line.value)));
        if(equal(line.key,L"IconFile")) legacy=decodeValue(trim(line.body.substr(line.value)));
        if(equal(line.key,L"IconIndex")) index=decodeValue(trim(line.body.substr(line.value)));
    }
    return legacy.empty()?L"":legacy+L","+index;
}
std::vector<unsigned char> readFile(const fs::path& p,size_t limit) {
    auto native=ioPath(p);wil::unique_handle h(CreateFileW(native.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,nullptr)); THROW_LAST_ERROR_IF(!h);
    LARGE_INTEGER size; THROW_IF_WIN32_BOOL_FALSE(GetFileSizeEx(h.get(),&size)); THROW_WIN32_IF(ERROR_FILE_TOO_LARGE,size.QuadPart<0||static_cast<unsigned long long>(size.QuadPart)>limit);
    std::vector<unsigned char> bytes(static_cast<size_t>(size.QuadPart)); DWORD got=0;
    if(!bytes.empty()) { THROW_IF_WIN32_BOOL_FALSE(ReadFile(h.get(),bytes.data(),static_cast<DWORD>(bytes.size()),&got,nullptr)); THROW_WIN32_IF(ERROR_READ_FAULT,got!=bytes.size()); } return bytes;
}
void validateIconBytes(const std::vector<unsigned char>& b) {
    auto u16=[&](size_t i)->unsigned { return b[i]|(b[i+1]<<8); };
    auto u32=[&](size_t i)->unsigned { return b[i]|(b[i+1]<<8)|(b[i+2]<<16)|(static_cast<unsigned>(b[i+3])<<24); };
    THROW_WIN32_IF(ERROR_INVALID_DATA,b.size()<6 || u16(0)!=0 || u16(2)!=1 || !u16(4));
    unsigned count=u16(4); THROW_WIN32_IF(ERROR_INVALID_DATA,count>(b.size()-6)/16);
    for(unsigned i=0;i<count;++i) { size_t p0=6+i*16; size_t len=u32(p0+8),offset=u32(p0+12);
        THROW_WIN32_IF(ERROR_INVALID_DATA,!len || offset<6+count*16 || offset>b.size() || len>b.size()-offset);
        wil::unique_hicon icon(CreateIconFromResourceEx(const_cast<PBYTE>(b.data()+offset),static_cast<DWORD>(len),TRUE,0x30000,b[p0]?b[p0]:256,b[p0+1]?b[p0+1]:256,LR_DEFAULTCOLOR)); THROW_WIN32_IF(ERROR_INVALID_DATA,!icon);
    }
}
IconInfo inspect(const fs::path& folder) { auto p=folder/L"desktop.ini"; if(attrs(p)==INVALID_FILE_ATTRIBUTES)return {}; regular(p); return infoFrom(folder,Ini(readFile(p))); }
}
