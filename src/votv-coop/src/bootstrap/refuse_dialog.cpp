// bootstrap/refuse_dialog.cpp -- see bootstrap/refuse_dialog.h.

#include "bootstrap/refuse_dialog.h"

#include "ue_wrap/core/log.h"

#include <windows.h>

#include <string>
#include <utility>

namespace bootstrap {
namespace {

struct DialogRequest {
    std::wstring title;
    std::wstring body;
    unsigned     buttons = MB_OK;
    std::wstring okLabel;
    HANDLE       up = nullptr;  // AskDialog's alone: set once the thread runs, and the request is then the asker's
    int          answer = 0;
};

// How long a thread may take to run at all. Without it a loader that holds its lock over our call would hang the game.
constexpr DWORD kUpWaitMs = 15000;

thread_local const std::wstring* t_okLabel = nullptr;

LRESULT CALLBACK NameTheButton(int code, WPARAM window, LPARAM detail) {
    if (code == HCBT_ACTIVATE && t_okLabel) ::SetDlgItemTextW(reinterpret_cast<HWND>(window), IDOK, t_okLabel->c_str());
    return ::CallNextHookEx(nullptr, code, window, detail);
}

DWORD WINAPI RefuseDialogThread(LPVOID raw) {
    DialogRequest* req = static_cast<DialogRequest*>(raw);
    const bool asked = req->up != nullptr;
    if (asked) ::SetEvent(req->up);
    // The up/dismissed lines are the headless drills' evidence that the dialog
    // REALLY showed (a window-probe from outside proved unreliable; the log is
    // authoritative and kill-safe because both lines flush). The up line carries the
    // text the player reads, its line breaks folded, so a log attached to a report says
    // which builds the dialog named.
    std::wstring shown = req->body;
    for (wchar_t& c : shown)
        if (c == L'\n') c = L' ';
    UE_LOGI("refuse dialog up (tid=%lu): %ls -- %ls", ::GetCurrentThreadId(), req->title.c_str(), shown.c_str());
    ue_wrap::log::Flush();
    HHOOK hook = nullptr;
    if (!req->okLabel.empty()) {
        t_okLabel = &req->okLabel;
        hook = ::SetWindowsHookExW(WH_CBT, &NameTheButton, nullptr, ::GetCurrentThreadId());
    }
    const int answer = ::MessageBoxW(nullptr, req->body.c_str(), req->title.c_str(),
                                     req->buttons | (asked && req->buttons != MB_OK ? MB_ICONQUESTION : MB_ICONWARNING) |
                                         MB_TOPMOST | MB_SETFOREGROUND);
    req->answer = answer > 0 ? answer : 0;  // Wine answers -1 where it has no screen to show it on
    if (hook) ::UnhookWindowsHookEx(hook);
    UE_LOGI("refuse dialog dismissed (answer %d)", req->answer);
    ue_wrap::log::Flush();
    if (!asked) delete req;
    return 0;
}

}  // namespace

void ShowRefuseDialog(const std::wstring& title, const std::wstring& body) {
    auto* req = new DialogRequest{title, body};
    if (HANDLE t = ::CreateThread(nullptr, 0, RefuseDialogThread, req, 0, nullptr)) {
        ::CloseHandle(t);
    } else {
        // No thread, no modal -- but the reason must not vanish with it. This is
        // the only path where the user gets nothing on screen, so the log is the
        // whole record and it flushes.
        UE_LOGE("refuse dialog could NOT be shown (CreateThread failed, gle=%lu) -- "
                "reason follows: %ls", ::GetLastError(), req->body.c_str());
        ue_wrap::log::Flush();
        delete req;
    }
}

int AskDialog(const std::wstring& title, const std::wstring& body, unsigned buttons, const std::wstring& okLabel) {
    auto* req = new DialogRequest{title, body, buttons, okLabel};
    req->up = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const HANDLE thread = req->up ? ::CreateThread(nullptr, 0, RefuseDialogThread, req, 0, nullptr) : nullptr;
    int answer = 0;
    if (thread && ::WaitForSingleObject(req->up, kUpWaitMs) == WAIT_OBJECT_0) {
        ::WaitForSingleObject(thread, INFINITE);
        answer = req->answer;
    } else if (thread) {
        ::CloseHandle(thread);
        UE_LOGE("dialog '%ls' did not come up in %lu ms -- going on without an answer", title.c_str(), kUpWaitMs);
        ue_wrap::log::Flush();
        return 0;  // the thread may still run: the request and its event are left to it
    }
    if (!answer) UE_LOGE("dialog could NOT be shown (gle=%lu): %ls", ::GetLastError(), body.c_str());
    if (thread) ::CloseHandle(thread);
    if (req->up) ::CloseHandle(req->up);
    delete req;
    return answer;
}

}  // namespace bootstrap
