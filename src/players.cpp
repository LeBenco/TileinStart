#include "players.h"
#include "waiting.h"
#include <roapi.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.Metadata.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <atomic>
#include <mutex>

namespace tis::players {
namespace {
namespace streams=winrt::Windows::Storage::Streams;
using Manager=winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager;
using Session=winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession;
using Status=winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionPlaybackStatus;
constexpr std::uint64_t largestCover=8ull*1024*1024;
constexpr ULONGLONG lateComers=1000; // Milliseconds.

struct Demand {
    bool open=false,forget=false;
    vector<std::pair<wstring,Button>> presses;
};
std::mutex gate;
Demand demand; // These two are under the gate.
Tracks published;
HWND watcher=nullptr; // These belong to the interface thread.
UINT notice=0;
std::thread worker;
wil::unique_event_nothrow stopping,wake,changed;
std::atomic<bool> listed; // False when players have come or gone since they were listed.

// Waits for the answer of Windows, and throws without one.
template<class Operation> auto answer(const Operation& operation) {
    if (!finished(stopping.get(),operation)) winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
    return operation.GetResults();
}
bool same(const Track& a,const Track& b) {
    return a.player==b.player && a.title==b.title && a.artist==b.artist && a.cover==b.cover &&
           a.playing==b.playing && a.toggles==b.toggles && a.skips==b.skips;
}

// The players, from the opening of the menu until it closes. Windows tells when one comes, goes
// or changes: nothing is looked at in between.
class Follower {
public:
    // False when nothing has changed since the last time, even if the menu has been closed.
    bool read() {
        if (!manager) {
            manager=answer(Manager::RequestAsync());
            coming=manager.SessionsChanged(winrt::auto_revoke,[](const auto&,const auto&) {
                listed=false;
                changed.SetEvent();
            });
            listed=false;
        }
        if (!listed.exchange(true)) list();
        Tracks now;
        for (auto& player:players) {
            // One that cannot be read does not hide the others.
            try {player.track=read(player.session);}
            catch (const winrt::hresult_error& error) {
                player.track.reset();
                trace(L"player-unread\t"+std::to_wstring(error.code()));
            }
            if (player.track) now.push_back(player.track);
        }
        std::stable_partition(now.begin(),now.end(),[](const auto& track) {return track->playing;});
        if (std::equal(now.begin(),now.end(),tracks.begin(),tracks.end(),[](const auto& a,const auto& b) {return same(*a,*b);})) return false;
        tracks=std::move(now);
        return true;
    }
    const Tracks& played() const {return tracks;}
    void press(const wstring& name,Button button) const {
        // The one that the tile shows: the first by that name in the order of the tracks.
        const auto shown=std::find_if(tracks.begin(),tracks.end(),[&](const auto& track) {return track->player==name;});
        if (shown==tracks.end()) return;
        for (const auto& player:players) if (player.track && same(*player.track,**shown)) {
            try {answer(button==Button::Toggle?player.session.TryTogglePlayPauseAsync():player.session.TrySkipNextAsync());}
            catch (const winrt::hresult_error& error) {trace(L"player-refuses\t"+std::to_wstring(error.code()));}
            return;
        }
    }
    void leave() {
        players.clear();
        coming.revoke();
        manager=nullptr;
    }
    void forget() {
        tracks.clear();
        covers.clear();
    }
private:
    struct Player {
        Session session;
        Session::MediaPropertiesChanged_revoker properties;
        Session::PlaybackInfoChanged_revoker playback;
        std::shared_ptr<const Track> track{};
    };
    struct Cover {
        std::string file;
        Picture picture;
    };
    void list() {
        const auto tell=[](const auto&,const auto&) {changed.SetEvent();};
        players.clear();
        for (const auto& session:manager.GetSessions()) {
            // One that has just ended does not hide the others.
            try {players.push_back({session,session.MediaPropertiesChanged(winrt::auto_revoke,tell),session.PlaybackInfoChanged(winrt::auto_revoke,tell)});}
            catch (const winrt::hresult_error& error) {trace(L"player-gone\t"+std::to_wstring(error.code()));}
        }
    }
    // Nothing when the player has stopped, or does not say what it plays.
    std::shared_ptr<const Track> read(const Session& session) {
        const auto playback=session.GetPlaybackInfo();
        const auto status=playback.PlaybackStatus();
        if (status==Status::Closed || status==Status::Stopped) return {};
        const auto properties=answer(session.TryGetMediaPropertiesAsync());
        auto track=std::make_shared<Track>();
        track->title=oneLine(wstring(properties.Title()));
        if (track->title.empty()) return {};
        track->artist=oneLine(wstring(properties.Artist()));
        track->player=session.SourceAppUserModelId();
        track->playing=status==Status::Playing || status==Status::Changing;
        track->toggles=playback.Controls().IsPlayPauseToggleEnabled();
        track->skips=playback.Controls().IsNextEnabled();
        if (const auto source=properties.Thumbnail()) {
            try {track->cover=cover(track->player,source);}
            catch (const winrt::hresult_error& error) {trace(L"player-cover\t"+std::to_wstring(error.code()));}
        }
        return track;
    }
    // The same picture as long as the player gives the same file.
    Picture cover(const wstring& player,const streams::IRandomAccessStreamReference& source) {
        const auto stream=answer(source.OpenReadAsync());
        const auto size=stream.Size();
        if (!size || size>largestCover) return {};
        const streams::Buffer buffer(static_cast<std::uint32_t>(size));
        const auto filled=answer(stream.ReadAsync(buffer,buffer.Capacity(),streams::InputStreamOptions::None));
        const std::string file(reinterpret_cast<const char*>(filled.data()),filled.Length());
        auto& last=covers[player];
        if (file!=last.file) last={file,picture(file)};
        return last.picture;
    }
    Manager manager{nullptr};
    Manager::SessionsChanged_revoker coming;
    vector<Player> players;
    std::map<wstring,Cover> covers;
    Tracks tracks;
};

// Windows 11 tells of the players that come while it is listened to.
bool announces() {
    try {return winrt::Windows::Foundation::Metadata::ApiInformation::IsApiContractPresent(L"Windows.Foundation.UniversalApiContract",14);}
    catch (const winrt::hresult_error&) {return false;}
}
void work() {
    const auto apartment=RoInitialize(RO_INIT_MULTITHREADED);
    {
        Follower follower;
        const HANDLE events[]={stopping.get(),wake.get(),changed.get()};
        // Windows 10 only gives the players that it had when it was asked. Some, such as WACUP, come
        // when their window is no longer the active one: the menu that opens is what brings them.
        // Windows is then asked once more, after they have had the time to do it.
        const bool tells=announces();
        bool open=false;
        ULONGLONG again=0; // When to ask once more, or 0.
        const auto patience=[&] {
            const auto time=GetTickCount64();
            return !again?INFINITE:again>time?static_cast<DWORD>(again-time):0;
        };
        for (;;) {
            const auto which=WaitForMultipleObjects(ARRAYSIZE(events),events,FALSE,patience());
            const bool late=which==WAIT_TIMEOUT;
            if (!late && which!=WAIT_OBJECT_0+1 && which!=WAIT_OBJECT_0+2) break;
            Demand now;
            {
                const std::lock_guard lock(gate);
                now=demand;
                demand.presses.clear();
                demand.forget=false;
                if (now.forget) published.clear();
            }
            if (now.forget) follower.forget();
            // Whatever Windows answers, the program goes on, without players.
            try {
                for (const auto& [player,button]:now.presses) follower.press(player,button);
                const bool opening=now.open && !open;
                open=now.open;
                if (!open || late) {
                    follower.leave();
                    again=0;
                }
                if (opening && !tells) again=GetTickCount64()+lateComers;
                if (!open || !follower.read()) continue;
                {
                    const std::lock_guard lock(gate);
                    published=follower.played();
                }
                PostMessageW(watcher,notice,0,0);
            } catch (const winrt::hresult_error& error) {
                trace(L"players\t"+std::to_wstring(error.code()));
                follower.leave();
            }
        }
    }
    if (SUCCEEDED(apartment)) RoUninitialize();
}
}

void watch(HWND window,UINT message) {
    watcher=window;
    notice=message;
}
void follow() {
    if (!worker.joinable()) {
        if (FAILED(stopping.create(wil::EventOptions::ManualReset)) || FAILED(wake.create()) || FAILED(changed.create())) return;
        worker=std::thread(work);
    }
    {
        const std::lock_guard lock(gate);
        if (std::exchange(demand.open,true)) return;
    }
    wake.SetEvent();
}
void rest(bool forget) {
    if (!worker.joinable()) return;
    {
        const std::lock_guard lock(gate);
        demand.open=false;
        demand.forget=demand.forget || forget;
    }
    wake.SetEvent();
}
void press(const wstring& player,Button button) {
    if (!worker.joinable()) return;
    {
        const std::lock_guard lock(gate);
        demand.presses.emplace_back(player,button);
    }
    wake.SetEvent();
}
Tracks take() {
    const std::lock_guard lock(gate);
    return published;
}
void stop() {
    if (stopping) stopping.SetEvent();
    if (worker.joinable()) worker.join();
    published.clear();
}
}
