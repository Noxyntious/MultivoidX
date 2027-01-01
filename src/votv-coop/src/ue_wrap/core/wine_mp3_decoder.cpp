// ue_wrap/core/wine_mp3_decoder.cpp -- see ue_wrap/core/wine_mp3_decoder.h.

#include "ue_wrap/core/wine_mp3_decoder.h"

#include "ue_wrap/core/log.h"
#include "ue_wrap/core/wine_cpp_error.h"

#include <windows.h>

#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>

#include <atomic>
#include <mutex>
#include <unordered_map>

namespace ue_wrap::wine_mp3_decoder {
namespace {

// "MP3 Decoder MFT", the class Wine serves from mp3dmod.dll.
constexpr CLSID kMp3Decoder{0xbbeea841, 0x0a63, 0x4f52, {0xa7, 0xab, 0xa9, 0xb3, 0xa8, 0x4e, 0xd3, 0x8a}};
// Places in IMFTransform's table: 3 methods of IUnknown, then its own in mftransform.h's order.
constexpr size_t kSetInputType = 15, kProcessMessage = 23, kProcessInput = 24, kProcessOutput = 25;

using SetInputTypeFn = HRESULT(STDMETHODCALLTYPE*)(IMFTransform*, DWORD, IMFMediaType*, DWORD);
using ProcessMessageFn = HRESULT(STDMETHODCALLTYPE*)(IMFTransform*, MFT_MESSAGE_TYPE, ULONG_PTR);
using ProcessInputFn = HRESULT(STDMETHODCALLTYPE*)(IMFTransform*, DWORD, IMFSample*, DWORD);
using ProcessOutputFn = HRESULT(STDMETHODCALLTYPE*)(IMFTransform*, DWORD, DWORD, MFT_OUTPUT_DATA_BUFFER*, DWORD*);
SetInputTypeFn g_setInputType = nullptr;
ProcessMessageFn g_processMessage = nullptr;
ProcessInputFn g_processInput = nullptr;
ProcessOutputFn g_processOutput = nullptr;
decltype(&::MFCreateSample) g_createSample = nullptr;
decltype(&::MFCreateMemoryBuffer) g_createBuffer = nullptr;
std::atomic<bool> g_said{false};

// The time of each decoder's next output, in 100 ns: that of the first data it took since it was last emptied, and what
// it gave since. A decoder is told its input type before its first data, so one made where another lay starts anew.
std::mutex g_mutex;  // the media session's worker threads
std::unordered_map<IMFTransform*, LONGLONG> g_next;

void Forget(IMFTransform* self) {
    std::lock_guard<std::mutex> lk(g_mutex);
    g_next.erase(self);
}

// What came out of `self`, stamped with its own time. A sample with no length is left as the decoder made it.
void Stamp(IMFTransform* self, IMFSample* sample) {
    LONGLONG length = 0;
    if (FAILED(sample->GetSampleDuration(&length))) return;
    std::lock_guard<std::mutex> lk(g_mutex);
    const auto it = g_next.find(self);
    if (it == g_next.end()) return;
    sample->SetSampleTime(it->second);
    it->second += length;
}

// A sample with room for what `decoder` writes at once, or the error that kept it from being made.
HRESULT NewSample(IMFTransform* decoder, IMFSample** out) {
    MFT_OUTPUT_STREAM_INFO info{};
    HRESULT hr = decoder->GetOutputStreamInfo(0, &info);
    if (FAILED(hr)) return hr;
    IMFMediaBuffer* buffer = nullptr;
    hr = g_createBuffer(info.cbSize, &buffer);
    if (FAILED(hr)) return hr;
    IMFSample* sample = nullptr;
    hr = g_createSample(&sample);
    if (SUCCEEDED(hr)) hr = sample->AddBuffer(buffer);
    buffer->Release();  // the sample holds it
    if (FAILED(hr)) {
        if (sample) sample->Release();
        return hr;
    }
    *out = sample;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE SetInputType(IMFTransform* self, DWORD stream, IMFMediaType* type, DWORD flags) {
    Forget(self);
    return g_setInputType(self, stream, type, flags);
}

HRESULT STDMETHODCALLTYPE ProcessMessage(IMFTransform* self, MFT_MESSAGE_TYPE message, ULONG_PTR param) {
    if (message == MFT_MESSAGE_COMMAND_FLUSH) Forget(self);
    return g_processMessage(self, message, param);
}

HRESULT STDMETHODCALLTYPE ProcessInput(IMFTransform* self, DWORD stream, IMFSample* sample, DWORD flags) {
    const HRESULT hr = g_processInput(self, stream, sample, flags);
    LONGLONG at = 0;
    if (SUCCEEDED(hr) && sample && SUCCEEDED(sample->GetSampleTime(&at))) {
        std::lock_guard<std::mutex> lk(g_mutex);
        g_next.try_emplace(self, at);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE ProcessOutput(IMFTransform* self, DWORD flags, DWORD count, MFT_OUTPUT_DATA_BUFFER* out,
                                        DWORD* status) {
    if (count != 1 || !out) return g_processOutput(self, flags, count, out, status);
    if (out->pSample) {
        const HRESULT hr = g_processOutput(self, flags, count, out, status);
        if (SUCCEEDED(hr)) Stamp(self, out->pSample);
        return hr;
    }
    IMFSample* sample = nullptr;
    HRESULT hr = NewSample(self, &sample);
    if (FAILED(hr)) return hr;
    // The caller left the mark of the sample it threw away, which would have this one taken for none.
    const DWORD was = out->dwStatus;
    out->dwStatus = 0;
    out->pSample = sample;
    hr = g_processOutput(self, flags, count, out, status);
    if (SUCCEEDED(hr)) {
        Stamp(self, sample);
    } else {  // nothing was decoded: the caller gets its buffer back as it gave it
        out->pSample = nullptr;
        out->dwStatus = was;
        sample->Release();
    }
    if (!g_said.exchange(true, std::memory_order_relaxed))
        UE_LOGI("wine_mp3_decoder: an MP3 was started partway and the decoder was given the sample it was asked without");
    return hr;
}

// The decoder's one table of methods, from an instance made without COM's registry or an apartment on this thread.
void** TableOf(HMODULE mod) {
    using GetClassObjectFn = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
    const auto getClass = reinterpret_cast<GetClassObjectFn>(::GetProcAddress(mod, "DllGetClassObject"));
    IClassFactory* factory = nullptr;
    if (!getClass || FAILED(getClass(kMp3Decoder, __uuidof(IClassFactory), reinterpret_cast<void**>(&factory)))) return nullptr;
    IMFTransform* decoder = nullptr;
    const HRESULT hr = factory->CreateInstance(nullptr, __uuidof(IMFTransform), reinterpret_cast<void**>(&decoder));
    factory->Release();
    if (FAILED(hr) || !decoder) return nullptr;
    void** const table = *reinterpret_cast<void***>(decoder);
    decoder->Release();
    return table;  // it lies in the module, which stays loaded
}

bool InModule(const void* at, HMODULE mod) {
    HMODULE owner = nullptr;
    return ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                static_cast<LPCWSTR>(at), &owner) &&
           owner == mod;
}

// The table's method at `at` becomes `ours`, and `original` what it was.
template <typename Fn>
void Swap(void** table, size_t at, Fn ours, Fn& original) {
    original = reinterpret_cast<Fn>(table[at]);
    ::InterlockedExchangePointer(&table[at], reinterpret_cast<void*>(ours));
}

// Null when the methods are ours, else what kept them out.
const char* Take() {
    const HMODULE mfplat = ::LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    const HMODULE mod = ::LoadLibraryExW(L"mp3dmod.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);  // never let go
    if (!mfplat || !mod) return "mfplat.dll or mp3dmod.dll is not there";
    g_createSample = reinterpret_cast<decltype(g_createSample)>(::GetProcAddress(mfplat, "MFCreateSample"));
    g_createBuffer = reinterpret_cast<decltype(g_createBuffer)>(::GetProcAddress(mfplat, "MFCreateMemoryBuffer"));
    if (!g_createSample || !g_createBuffer) return "mfplat.dll makes no samples";
    void** const table = TableOf(mod);
    if (!table) return "mp3dmod.dll gives no decoder";
    if (!InModule(table, mod)) return "the decoder's methods are not mp3dmod.dll's own";
    for (const size_t at : {kSetInputType, kProcessMessage, kProcessInput, kProcessOutput})
        if (!InModule(table[at], mod)) return "the decoder's methods are not mp3dmod.dll's own";
    constexpr size_t kBytes = (kProcessOutput + 1) * sizeof(void*);
    DWORD old = 0;
    if (!::VirtualProtect(table, kBytes, PAGE_READWRITE, &old)) return "its table of methods cannot be written";
    Swap(table, kSetInputType, &SetInputType, g_setInputType);
    Swap(table, kProcessMessage, &ProcessMessage, g_processMessage);
    Swap(table, kProcessInput, &ProcessInput, g_processInput);
    Swap(table, kProcessOutput, &ProcessOutput, g_processOutput);
    DWORD tmp = 0;
    ::VirtualProtect(table, kBytes, old, &tmp);
    return nullptr;
}

}  // namespace

void Install() {
    if (!ue_wrap::wine_cpp_error::OnWine() || g_processOutput) return;
    if (const char* const why = Take())
        UE_LOGW("wine_mp3_decoder: left as it is (%s) -- an MP3 started partway can end the game under Wine", why);
    else
        UE_LOGI("wine_mp3_decoder: under Wine -- an MP3 can be started partway");
}

}  // namespace ue_wrap::wine_mp3_decoder
