#include "download.h"
#include "update.h"
#include <wininet.h>
#include <wil/resource.h>
#include <array>

namespace tis::download {
namespace {
// An HTTPS request whose answer is read piece by piece. It goes through the proxy settings of
// the user. It is asynchronous only to be given up at once: cancelling closes it, and the
// buffers live until its last callback.
class Request {
public:
    explicit Request(HANDLE stop) : cancelled(stop) {}
    Request(const Request&)=delete;
    Request& operator=(const Request&)=delete;
    ~Request() {
        if (!request) return;
        request.reset();
        if (watched) WaitForSingleObject(closed.get(),INFINITE);
    }
    DWORD open(const wstring& address) {
        if (FAILED(completed.create(wil::EventOptions::ManualReset)) || FAILED(closed.create(wil::EventOptions::ManualReset))) return GetLastError();
        session.reset(InternetOpenW((L"TileinStart/"+update::text(update::current())).c_str(),INTERNET_OPEN_TYPE_PRECONFIG,nullptr,nullptr,INTERNET_FLAG_ASYNC));
        if (!session) return GetLastError();
        DWORD timeout=15000;
        for (const DWORD option:{INTERNET_OPTION_CONNECT_TIMEOUT,INTERNET_OPTION_SEND_TIMEOUT,INTERNET_OPTION_RECEIVE_TIMEOUT})
            InternetSetOptionW(session.get(),option,&timeout,sizeof(timeout));
        URL_COMPONENTSW parts{sizeof(parts)};
        parts.dwHostNameLength=parts.dwUrlPathLength=static_cast<DWORD>(-1);
        if (!InternetCrackUrlW(address.c_str(),0,0,&parts)) return GetLastError();
        connection.reset(InternetConnectW(session.get(),wstring(parts.lpszHostName,parts.dwHostNameLength).c_str(),parts.nPort,
                                          nullptr,nullptr,INTERNET_SERVICE_HTTP,0,0));
        if (!connection) return GetLastError();
        request.reset(HttpOpenRequestW(connection.get(),nullptr,wstring(parts.lpszUrlPath,parts.dwUrlPathLength).c_str(),nullptr,nullptr,nullptr,
            INTERNET_FLAG_SECURE|INTERNET_FLAG_NO_CACHE_WRITE|INTERNET_FLAG_NO_COOKIES|INTERNET_FLAG_RELOAD|INTERNET_FLAG_NO_UI,
            reinterpret_cast<DWORD_PTR>(this)));
        if (!request) return GetLastError();
        if (InternetSetStatusCallbackW(request.get(),status)==INTERNET_INVALID_STATUS_CALLBACK) return GetLastError();
        watched=true;
        if (const DWORD error=finished(HttpSendRequestW(request.get(),nullptr,0,nullptr,0))) return error;
        DWORD answer=0,size=sizeof(answer);
        if (!HttpQueryInfoW(request.get(),HTTP_QUERY_STATUS_CODE|HTTP_QUERY_FLAG_NUMBER,&answer,&size,nullptr)) return GetLastError();
        return answer==HTTP_STATUS_OK?ERROR_SUCCESS:answer==HTTP_STATUS_NOT_FOUND?ERROR_FILE_NOT_FOUND:ERROR_HTTP_INVALID_SERVER_RESPONSE;
    }
    // Adds the next piece. Adds nothing at the end of the answer.
    DWORD read(std::string& all) {
        completed.ResetEvent();
        received=0;
        const DWORD error=finished(InternetReadFile(request.get(),piece.data(),static_cast<DWORD>(piece.size()),&received));
        if (!error) all.append(piece.data(),received);
        return error;
    }
private:
    static void CALLBACK status(HINTERNET,DWORD_PTR context,DWORD what,void* information,DWORD) {
        const auto self=reinterpret_cast<Request*>(context);
        if (what==INTERNET_STATUS_REQUEST_COMPLETE) {
            self->result=static_cast<const INTERNET_ASYNC_RESULT*>(information)->dwError;
            self->completed.SetEvent();
        } else if (what==INTERNET_STATUS_HANDLE_CLOSING) self->closed.SetEvent(); // The last one.
    }
    DWORD finished(BOOL done) const {
        if (done) return ERROR_SUCCESS;
        if (const DWORD error=GetLastError();error!=ERROR_IO_PENDING) return error;
        const HANDLE events[]={completed.get(),cancelled};
        switch (WaitForMultipleObjects(ARRAYSIZE(events),events,FALSE,INFINITE)) {
        case WAIT_OBJECT_0: return result;
        case WAIT_OBJECT_0+1: return ERROR_CANCELLED;
        default: return GetLastError();
        }
    }
    HANDLE cancelled;
    wil::unique_event_nothrow completed,closed;
    wil::unique_hinternet session,connection,request;
    bool watched=false;
    DWORD result=ERROR_SUCCESS,received=0;
    std::array<char,65536> piece{};
};
}
DWORD fetch(HANDLE cancelled,const wstring& address,std::uint64_t limit,std::string& answer,const std::function<void(std::uint64_t)>& progress) {
    const auto request=std::make_unique<Request>(cancelled);
    if (const DWORD error=request->open(address)) return error;
    for (;;) {
        if (WaitForSingleObject(cancelled,0)==WAIT_OBJECT_0) return ERROR_CANCELLED;
        const auto before=answer.size();
        if (const DWORD error=request->read(answer)) return error;
        if (answer.size()==before) return ERROR_SUCCESS;
        if (answer.size()>limit) return ERROR_INVALID_DATA;
        if (progress) progress(answer.size());
    }
}
}
