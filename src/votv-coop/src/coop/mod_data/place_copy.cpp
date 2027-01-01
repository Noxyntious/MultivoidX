// coop/mod_data/place_copy.cpp -- see place_copy.h.

#include "place_copy.h"

#include "coop/atomic_file/atomic_file.h"
#include "coop/atomic_file/private_acl.h"
#include "coop/mod_data/place_move.h"
#include "coop/mod_data/place_rules.h"
#include "coop/mod_data/this_pc.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <utility>

namespace coop::data_place {

namespace mv = coop::place_move;

using coop::place_rules::ForLog;

namespace {

void Wipe(std::string& s) {
    if (!s.empty()) ::SecureZeroMemory(&s[0], s.size());
}

}  // namespace

void Complain(const std::wstring& path, const char* what) {
    const DWORD error = ::GetLastError();
    UE_LOGW("data_place: %s %s (error %lu)", ForLog(path).c_str(), what, error);
}

bool Remove(const std::wstring& file) {
    if (::DeleteFileW(file.c_str())) return true;
    Complain(file, "was not removed");
    return false;
}

bool TakeBack(const Placed& p) {
    if (::GetFileAttributesW(p.file.c_str()) == INVALID_FILE_ATTRIBUTES && ::GetLastError() == ERROR_FILE_NOT_FOUND)
        return true;
    std::string bytes;
    unsigned long error = 0;
    std::array<uint8_t, 32> sha{};
    const bool ours = mv::ReadWhole(p.file, bytes, error) && coop::this_pc::Sha256(bytes.data(), bytes.size(), sha.data()) &&
                      sha == p.sha;
    Wipe(bytes);
    return ours && Remove(p.file);
}

bool Copy(const std::wstring& from, const std::wstring& to, bool key, bool flush, bool spoil,
          std::vector<Placed>& placed) {
    const _SECURITY_ATTRIBUTES* security = key ? coop::private_acl::KeySecurity() : nullptr;
    if (key && !security) {
        UE_LOGW("data_place: %s is not copied: no private access list could be built for it", ForLog(from).c_str());
        return false;
    }
    std::string bytes;
    unsigned long error = 0;
    Placed wrote{to, {}};
    if (!mv::ReadWhole(from, bytes, error) || !coop::this_pc::Sha256(bytes.data(), bytes.size(), wrote.sha.data())) {
        UE_LOGW("data_place: %s did not read (error %lu)", ForLog(from).c_str(), error);
        Wipe(bytes);
        return false;
    }
    const atomic_file::Result r = atomic_file::Write(
        to, bytes, atomic_file::Mode::CreateOnly, flush ? atomic_file::Sync::ToDisk : atomic_file::Sync::Cached,
        security);
    if (r.ok()) placed.push_back(std::move(wrote));
    std::string back;
    const bool same = r.ok() && !spoil && mv::ReadWhole(to, back, error) && back == bytes;
    if (!same) {
        UE_LOGW("data_place: %s was not written: %s", ForLog(to).c_str(),
                r.ok() ? "it does not read back as written" : atomic_file::Describe(r).c_str());
    }
    Wipe(bytes);
    Wipe(back);
    return same;
}

}  // namespace coop::data_place
