// coop/mod_data/place_import.cpp -- see coop/mod_data/place_import.h. The home folder's mark says `taking` from the first
// file to the last and `here` after it: a copy that died is known by it, and no start uses it.

#include "import_steps.h"
#include "place_copy.h"

#include "coop/mod_data/this_pc.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cwchar>

namespace coop::place_import {
namespace {

namespace dp  = coop::data_place;
namespace mv  = coop::place_move;
namespace pm  = coop::place_mark;
namespace rec = coop::place_record;

using coop::place_rules::Canonical;
using coop::place_rules::ForLog;

constexpr const wchar_t* kOff = L".old";  // r2modman's and the Thunderstore Mod Manager's
constexpr uint64_t kRoomToSpare = 16ull * 1024 * 1024;

bool IsName(const std::wstring& a, const std::wstring& b) { return ::_wcsicmp(a.c_str(), b.c_str()) == 0; }

bool Under(const std::wstring& rel, const wchar_t* tree) {
    const size_t n = std::wcslen(tree);
    return rel.size() > n && rel[n] == L'\\' && ::_wcsnicmp(rel.c_str(), tree, n) == 0;
}

std::wstring Source(const Found& found, const mv::File& f) { return mv::Join(found.folder, f.rel) + found.tail; }

// The files of one folder, and when the newest of them was written. False when there are none, or they do not list.
bool Holds(const dp::Env& env, const std::wstring& folder, const std::wstring& tail, Found& found, uint64_t& newest) {
    const mv::Listing list = mv::List(folder, env.user, env.anothers, tail);
    if (!list.ok) {
        UE_LOGW("data_place: the files in %s cannot be brought over: %s does not open (error %lu)", ForLog(folder).c_str(),
                ForLog(list.failed).c_str(), list.error);
        return false;
    }
    found = {folder, tail};
    newest = 0;
    const std::wstring account = coop::this_pc::AccountKeyFileName(env.user.data(), env.user.size());
    for (const mv::File& f : list.files) {
        ++found.files;
        found.key = found.key || (f.key && (IsName(f.rel, mv::kKeyFile) || (!account.empty() && IsName(f.rel, account))));
        found.settings = found.settings || IsName(f.rel, L"multivoid.ini");
        found.servers = found.servers || Under(f.rel, L"multivoid_servers");
        found.guests = found.guests || Under(f.rel, L"coop_players");
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!::GetFileAttributesExW(Source(found, f).c_str(), GetFileExInfoStandard, &data)) continue;
        const uint64_t at = (static_cast<uint64_t>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
        if (at > newest) newest = at;
    }
    return found.files != 0;
}

// The mark of a switched off mod's folder, under the name the manager left it.
pm::Mark MarkIn(const std::wstring& folder) {
    for (const std::wstring tail : {std::wstring(kOff), std::wstring()}) {
        std::string bytes;
        unsigned long error = 0;
        if (mv::ReadWhole(pm::PathIn(folder) + tail, bytes, error)) return pm::Parse(bytes);
    }
    return {};
}

}  // namespace

std::optional<Found> Look(const dp::Env& env, const std::vector<std::wstring>& switchedOff) {
    if (env.home.empty() || env.modDir.empty() || switchedOff.empty()) return {};
    const rec::Reading record = rec::Read(env.at);
    if (record.status == rec::Status::BadRecord || record.status == rec::Status::BadRow) return {};
    if (record.row && (!record.row->personal.empty() || record.row->personalChange)) return {};
    const mv::Look home = mv::LookAt(env.home, env.user, env.anothers);
    const bool half = home.mark == pm::Says::Taking;
    if (!home.ok || (home.files && !half) || mv::LookAt(env.modDir, env.user, env.anothers).files) return {};

    std::optional<Found> best;
    uint64_t bestAt = 0;
    for (const std::wstring& folder : switchedOff) {
        const pm::Mark mark = MarkIn(folder);
        const bool away = mark.says == pm::Says::Moved &&
                          coop::place_rules::CheckForm(mark.folder) == coop::place_rules::Refusal::None;
        Found found;
        uint64_t at = 0;
        if (!(away && Holds(env, mark.folder, {}, found, at)) && !Holds(env, folder, kOff, found, at) &&
            !Holds(env, folder, {}, found, at))
            continue;
        if (!best || at > bestAt) {
            best = found;
            bestAt = at;
        }
    }
    if (!half) return best;
    pm::Mark ours;
    if (!best || !pm::Peek(env.home, ours) || Canonical(ours.folder) != Canonical(best->folder)) return {};
    best->half = true;
    return best;
}

bool Bring(const dp::Env& env, const Found& found, std::wstring& failed) {
    failed = env.home;
    const rec::Mutex mutex(env.mutex.c_str(), env.orderWaitMs);
    if (!mutex.held()) return false;

    int writes = 0;
    bool died = false;
    const auto may = [&] {
        died = died || (env.stopAfter >= 0 && writes >= env.stopAfter);
        ++writes;
        return !died;
    };
    std::vector<std::wstring> made;
    std::vector<dp::Placed> placed;
    if (!may()) return false;
    if (!mv::IsFolder(env.home) && !mv::MakeFolders(env.home, &made)) {
        dp::Complain(env.home, "could not be made");
        return false;
    }
    const bool hadMark = ::GetFileAttributesW(pm::PathIn(env.home).c_str()) != INVALID_FILE_ATTRIBUTES;
    pm::Lock lock;
    std::string before;
    const bool held = lock.Take(env.home, pm::Hold::Alone, true) == pm::Got::Held && lock.ReadBytes(before);
    const auto undo = [&] {
        if (died) return false;
        bool gone = true;
        for (auto it = placed.rbegin(); it != placed.rend(); ++it) gone = dp::TakeBack(*it) && gone;
        if (held && gone && hadMark) lock.WriteBytes(before, env.flush);
        lock.Release();
        if (held && gone && !hadMark) dp::Remove(pm::PathIn(env.home));
        for (auto it = made.rbegin(); it != made.rend(); ++it) ::RemoveDirectoryW(it->c_str());  // only an empty one goes
        return false;
    };
    if (!held) return undo();

    // What stands there is ours only as the leftover of a copy from this very folder.
    const mv::Listing there = mv::List(env.home, env.user, env.anothers);
    const pm::Mark stood = pm::Parse(before);
    const bool leftover = stood.says == pm::Says::Taking && Canonical(stood.folder) == Canonical(found.folder);
    if (!there.ok || (!there.files.empty() && !leftover)) return undo();
    const std::wstring aside = mv::AsideFolder(env.home);
    for (const mv::File& f : there.files) {
        const std::wstring from = mv::Join(env.home, f.rel), to = mv::Join(aside, f.rel);
        if (may() && mv::MakeFolders(to.substr(0, to.find_last_of(L'\\')), nullptr) &&
            ::MoveFileExW(from.c_str(), to.c_str(), 0))
            continue;
        failed = from;
        return undo();
    }

    const mv::Listing source = mv::List(found.folder, env.user, env.anothers, found.tail);
    if (!source.ok || source.files.empty()) {
        failed = source.ok ? found.folder : source.failed;
        return undo();
    }
    uint64_t need = kRoomToSpare;
    for (const mv::File& f : source.files) need += f.bytes;
    if (mv::FreeBytes(env.home) < need) return undo();
    if (!may() || !lock.Write(pm::Mark{pm::Says::Taking, found.folder}, env.flush)) return undo();
    for (const mv::File& f : source.files) {
        const std::wstring target = mv::Join(env.home, f.rel);
        failed = target;
        if (!may() || !mv::MakeFolders(target.substr(0, target.find_last_of(L'\\')), &made) ||
            !dp::Copy(Source(found, f), target, f.key, env.flush, false, placed))
            return undo();
    }
    failed = pm::PathIn(env.home);
    if (!may() || !lock.Write(pm::Mark{pm::Says::Here, {}}, env.flush)) return undo();
    failed.clear();
    UE_LOGI("data_place: %u file(s) of %s were copied to %s", static_cast<unsigned>(source.files.size()),
            ForLog(found.folder).c_str(), ForLog(env.home).c_str());
    return true;
}

}  // namespace coop::place_import
