#pragma once
#include "platform.h"
#include "language.h"

namespace tis::start_actions {

enum class Action : std::uint8_t { None,Pin,Unpin };
constexpr UINT first=1,last=0x6fff,toggle=last+1,edit=last+2,location=last+3,clear=last+4;
inline constexpr auto locationText=N_(L"Open file location");
inline bool isLocation(const wstring& verb,wstring text) {
    if (same(verb,L"opencontaining") || same(verb,L"opencontainingfolder") ||
        same(verb,L"openfilelocation")) return true;
    text.erase(std::remove(text.begin(),text.end(),L'&'),text.end());
    std::replace(text.begin(),text.end(),L'\'',L'’');
    // The caption of Windows in English, then in French. In other languages the verb tells.
    return same(text,locationText) || same(text,L"Ouvrir l’emplacement du fichier");
}

inline Action fromVerb(const wstring& verb) {
    if (same(verb,L"PinToStartScreen") || same(verb,L"startpin") || same(verb,L"PinToStart"))
        return Action::Pin;
    if (same(verb,L"UnpinFromStartScreen") || same(verb,L"startunpin") || same(verb,L"UnpinFromStart"))
        return Action::Unpin;
    return Action::None;
}

inline wstring menuText(HMENU menu,UINT pos) {
    MENUITEMINFOW info{};
    info.cbSize=sizeof(info);
    info.fMask=MIIM_STRING;
    if (!GetMenuItemInfoW(menu,pos,TRUE,&info) || !info.cch) return {};
    wstring text(++info.cch,0);
    info.dwTypeData=text.data();
    if (!GetMenuItemInfoW(menu,pos,TRUE,&info)) return {};
    text.resize(info.cch);
    return text;
}

struct Labels {
    wstring pin,unpin;
    void remember(Action action,const wstring& text) {
        if (action==Action::Pin && !text.empty()) pin=text;
        if (action==Action::Unpin && !text.empty()) unpin=text;
    }
    PCWSTR caption(bool hasTile) const {
        const auto& windows=hasTile?unpin:pin;
        if (!windows.empty() && language::native()) return windows.c_str();
        return hasTile?tr(L"Unpin from Start"):tr(L"Pin to Start");
    }
    // Some handlers supply the display text but no canonical verb.
    bool matches(wstring text) const {
        if (text.empty()) return false;
        if (same(text,pin) || same(text,unpin)) return true;
        text.erase(std::remove(text.begin(),text.end(),L'&'),text.end());
        // The captions of Windows in English, then in French.
        return same(text,L"Pin to Start") || same(text,L"Unpin from Start") ||
               same(text,L"Épingler au menu Démarrer") || same(text,L"Désépingler du menu Démarrer");
    }
};

// Keep the original Shell IDs and offsets for every unrelated command.
template<class Lookup>
bool filter(HMENU menu,Labels& labels,const Lookup& verb) {
    bool hasLocation=false;
    for (int i=GetMenuItemCount(menu)-1;i>=0;--i) {
        if (auto submenu=GetSubMenu(menu,i)) {
            filter(submenu,labels,verb);
            continue;
        }
        const UINT id=GetMenuItemID(menu,i);
        if (id<first || id>last) continue;
        const auto canonical=verb(id-first);
        const auto action=fromVerb(canonical);
        const auto text=menuText(menu,i);
        if (isLocation(canonical,text)) hasLocation=true;
        if (action==Action::None && !labels.matches(text)) continue;
        labels.remember(action,text);
        DeleteMenu(menu,i,MF_BYPOSITION);
    }
    if (hasLocation) DeleteMenu(menu,location,MF_BYCOMMAND);
    bool separator=true;
    for (int i=GetMenuItemCount(menu)-1;i>=0;--i) {
        MENUITEMINFOW info{};
        info.cbSize=sizeof(info);
        info.fMask=MIIM_FTYPE;
        if (!GetMenuItemInfoW(menu,i,TRUE,&info)) continue;
        const bool current=(info.fType&MFT_SEPARATOR)!=0;
        if (current && (separator || i==0)) DeleteMenu(menu,i,MF_BYPOSITION);
        separator=current;
    }
    return hasLocation;
}

inline void insert(HMENU menu,const Labels& labels,MenuTarget target,PCWSTR fallbackLocation=nullptr,bool notifications=false) {
    if (GetMenuItemCount(menu)>0) InsertMenuW(menu,0,MF_BYPOSITION|MF_SEPARATOR,0,nullptr);
    if (target==MenuTarget::Tile) {
        if (fallbackLocation) InsertMenuW(menu,0,MF_BYPOSITION|MF_STRING,location,fallbackLocation);
        if (notifications) InsertMenuW(menu,0,MF_BYPOSITION|MF_STRING,clear,tr(L"Clear notifications"));
        InsertMenuW(menu,0,MF_BYPOSITION|MF_STRING,toggle,tr(L"Remove tile\tDel"));
        InsertMenuW(menu,0,MF_BYPOSITION|MF_STRING,edit,tr(L"Customize\tF2"));
        return;
    }
    const bool hasTile=target==MenuTarget::PinnedApp;
    if (hasTile) InsertMenuW(menu,0,MF_BYPOSITION|MF_STRING,edit,tr(L"Customize tile…"));
    InsertMenuW(menu,0,MF_BYPOSITION|MF_STRING,toggle,labels.caption(hasTile));
}
}
