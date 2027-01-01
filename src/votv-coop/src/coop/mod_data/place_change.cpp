// coop/mod_data/place_change.cpp -- step 4 of places.h: the ordered change of the player's folder. `bring`
// copies his files over, `use` takes what a folder holds, `start` goes back to the mod's folder as it is.
// The new folder's mark, the old one's and the record's row are written in that order around the row, which is
// the commit: before it the old folder is in force, after it the new one, wherever a death falls.

#include "place_copy.h"
#include "places.h"

#include "coop/mod_data/place_move.h"
#include "coop/mod_data/this_pc.h"
#include "ue_wrap/core/log.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <utility>

namespace coop::data_place {

namespace pm = coop::place_mark;
namespace mv = coop::place_move;
namespace rec = coop::place_record;

namespace {

using coop::place_rules::ForLog;

constexpr uint64_t kRoomToSpare = 16ull * 1024 * 1024;

bool IsName(const std::wstring& a, const std::wstring& b) { return ::_wcsicmp(a.c_str(), b.c_str()) == 0; }

}  // namespace

void Places::Change() {
    const rec::Change change = *row_.personalChange;
    if (change.how == rec::How::Start) return UseModFolder();
    const std::wstring from = state_.personal;  // "" when step 2 gave no folder
    const std::wstring to = Resolve(change.to);
    if (from.empty() && change.how == rec::How::Bring) {
        state_.waits = true;  // there is nothing to bring from
        return;
    }
    if (!from.empty() && Same(from, to)) return DropChange();
    standing_.Release();  // Alone is refused while this process holds the mark itself
    if (change.how == rec::How::Bring) Bring(from, to);
    else Use(from, to);
}

void Places::Bring(const std::wstring& from, const std::wstring& to) {
    pm::Lock a, t;
    std::string aBefore, tBefore;
    std::vector<std::wstring> made;  // folders made in or for the new place
    std::vector<Placed> placed;
    bool tHadMark = true;

    const pm::Got gotA = a.Take(from, pm::Hold::Alone, false);
    if (gotA == pm::Got::Sharing) {
        state_.waits = true;
        return;
    }
    if (gotA != pm::Got::Held || !a.ReadBytes(aBefore)) {
        a.Release();
        Voided(row_, Unmark(from, to), from, to);
        return Failed(1, from);
    }

    // Everything this run put into the new place goes, and both marks say again what they said. While a file
    // it wrote stays, the new place's mark stays `taking`: the next run then knows it for a leftover.
    const auto undo = [&] {
        bool gone = true;
        for (auto it = placed.rbegin(); it != placed.rend(); ++it) gone = May() && TakeBack(*it) && gone;
        if (gone && t.Held()) {
            std::string now;
            if (tHadMark) {
                if (t.ReadBytes(now) && now != tBefore) PutBytes(t, tBefore);
            } else {
                t.Release();
                if (May()) Remove(pm::PathIn(to));
            }
        }
        Voided(row_, Unmark(a, from, to, aBefore), from, to);
        for (auto it = made.rbegin(); it != made.rend(); ++it)
            if (May()) ::RemoveDirectoryW(it->c_str());  // only an empty one goes
    };
    const auto fail = [&](int step, const std::wstring& path) {
        undo();
        Failed(step, path);
    };
    // The new place cannot be had yet: the order stays for a later start, the old folder is in force.
    const auto wait = [&] {
        undo();
        state_.waits = true;
    };

    if (mv::SameFolder(from, to)) return fail(1, to);  // one folder under two names cannot be held twice
    // Inside one another's trees, the old files' way out would take the new ones along.
    if (mv::InTrees(to, from) || mv::InTrees(from, to)) return fail(1, to);
    if (!mv::DriveThere(to)) return wait();
    if (!mv::IsFolder(to)) {
        if (!May()) return fail(1, to);
        if (!mv::MakeFolders(to, &made)) {
            Complain(to, "could not be made");
            return fail(1, to);
        }
    }
    tHadMark = ::GetFileAttributesW(pm::PathIn(to).c_str()) != INVALID_FILE_ATTRIBUTES;
    const pm::Got gotT = t.Take(to, pm::Hold::Alone, true);
    if (gotT == pm::Got::Sharing) return wait();
    if (gotT != pm::Got::Held || !t.ReadBytes(tBefore)) return fail(1, to);

    // 1: the new place holds nothing of the player's, or what it holds is a leftover its mark tells of.
    const mv::Listing source = List(from);
    if (!source.ok) return fail(1, source.failed);
    const mv::Listing there = List(to);
    if (!there.ok) return fail(1, there.failed);
    if (!there.files.empty()) {
        const pm::Says says = pm::Parse(tBefore).says;
        std::wstring failed = to;
        if (says != pm::Says::Moved && says != pm::Says::Taking) return fail(1, to);
        if (!MoveAside(to, there.files, failed)) return fail(1, failed);
    }
    uint64_t need = kRoomToSpare;
    for (const mv::File& f : source.files) need += f.bytes;
    if (mv::FreeBytes(to) < need) return fail(1, to);
    if (!Put(t, pm::Mark{pm::Says::Taking, from})) return fail(1, pm::PathIn(to));
    // 2
    if (!Put(a, pm::Mark{pm::Says::Moved, to})) return fail(2, pm::PathIn(from));

    // 3: where the new place's key is another account's, ours goes under our account's key name.
    bool anothersKey = false, ownKey = false;
    for (const std::wstring& path : there.anothers) anothersKey = anothersKey || IsName(path, mv::Join(to, mv::kKeyFile));
    for (const mv::File& f : source.files) ownKey = ownKey || IsName(f.rel, mv::kKeyFile);
    const std::wstring account = coop::this_pc::AccountKeyFileName(env_.user.data(), env_.user.size());
    for (const mv::File& f : source.files) {
        std::wstring name = f.rel;
        if (anothersKey && IsName(name, mv::kKeyFile)) {
            if (account.empty()) return fail(3, mv::Join(to, name));
            name = account;
        } else if (anothersKey && ownKey && IsName(name, account)) {
            UE_LOGI("data_place: %ls is not copied: the folder's own key takes its name there", f.rel.c_str());
            continue;
        }
        const std::wstring original = mv::Join(from, f.rel), target = mv::Join(to, name);
        if (!May()) return fail(3, target);
        if (!mv::MakeFolders(target.substr(0, target.find_last_of(L'\\')), &made)) {
            Complain(target, "has no folder to lie in");
            return fail(3, target);
        }
        const bool spoil = ++copies_ == env_.spoilCopy;
        if (!Copy(original, target, f.key, env_.flush, spoil, placed)) return fail(3, target);
    }

    // 4: the commit.
    const rec::Row before = row_;
    row_.personal = Chosen(to);
    row_.leaving = Word(from);
    row_.personalChange.reset();
    Happened(from);
    Happened(to);
    if (!SaveRow()) {
        row_ = before;
        return fail(4, env_.at.file);
    }
    state_.left = from;
    state_.personal = to;
    // 5: until it says `here`, the row's `leaving` is what tells the folder is ours, so step 6 waits.
    if (!Put(t, pm::Mark{pm::Says::Here, {}})) return;
    // 6
    const mv::Listing old = List(from);
    std::wstring failed = old.failed;
    if (old.ok && MoveAside(from, old.files, failed)) {
        row_.leaving.clear();
        SaveRow();
    } else {
        UE_LOGW("data_place: the old files in %s stay for a later start (%s)", ForLog(from).c_str(),
                ForLog(failed).c_str());
    }
}

void Places::Use(const std::wstring& from, const std::wstring& to) {
    pm::Lock a, t;
    std::string aBefore, tBefore;
    bool tHadMark = true;
    const rec::Change change = *row_.personalChange;

    if (!from.empty()) {
        const pm::Got got = a.Take(from, pm::Hold::Alone, false);
        if (got == pm::Got::Sharing) {
            state_.waits = true;
            return;
        }
        if (got != pm::Got::Held || !a.ReadBytes(aBefore)) {
            a.Release();
            Voided(row_, Unmark(from, to), from, to);
            return Failed(1, from);
        }
    }
    const auto undo = [&] {
        if (t.Held()) {
            std::string now;
            if (tHadMark) {
                if (t.ReadBytes(now) && now != tBefore) PutBytes(t, tBefore);
            } else {
                t.Release();
                if (May()) Remove(pm::PathIn(to));
            }
        }
        // With no folder in force, the row's own may hold this change's `moved` from a run that was cut.
        if (from.empty() && !row_.personal.empty()) {
            const std::wstring own = Resolve(row_.personal);
            Voided(row_, Unmark(own, to), own, to);
        } else {
            Voided(row_, Unmark(a, from, to, aBefore), from, to);
        }
    };
    const auto fail = [&](int step, const std::wstring& path) {
        undo();
        Failed(step, path);
    };
    const auto wait = [&] {
        undo();
        state_.waits = true;
    };

    if (a.Held() && (mv::SameFolder(from, to) || mv::InTrees(to, from) || mv::InTrees(from, to))) return fail(1, to);
    if (!mv::DriveThere(to)) return wait();
    if (!mv::IsFolder(to)) return fail(1, to);  // there is nothing to use
    tHadMark = ::GetFileAttributesW(pm::PathIn(to).c_str()) != INVALID_FILE_ATTRIBUTES;
    const pm::Got got = t.Take(to, pm::Hold::Alone, true);
    if (got == pm::Got::Sharing) return wait();
    if (got != pm::Got::Held || !t.ReadBytes(tBefore)) return fail(1, to);

    // 1: what was looked at when the order was given is asked again.
    const mv::Look look = mv::LookAt(to, env_.user, env_.anothers);
    const pm::Mark found = pm::Parse(tBefore);
    // A `moved` the row records as void is this install's own: that folder is used.
    const bool moved = found.says == pm::Says::Moved && !IsUndone(to, found);
    if (!look.ok || !look.files || moved || found.says == pm::Says::Taking || (change.key && !look.key))
        return fail(1, to);
    // 2, 3
    if (a.Held() && !Put(a, pm::Mark{pm::Says::Moved, to})) return fail(2, pm::PathIn(from));
    if (!Put(t, pm::Mark{pm::Says::Here, {}})) return fail(3, pm::PathIn(to));
    // 4: the commit.
    const rec::Row before = row_;
    row_.personal = Chosen(to);
    row_.leaving = from.empty() ? std::wstring() : Word(from);
    row_.personalChange.reset();
    Happened(from);
    Happened(to);
    if (!SaveRow()) {
        row_ = before;
        return fail(4, env_.at.file);
    }
    state_.left = from;
    state_.personal = to;
    state_.trouble = Trouble::None;  // whatever stopped the old folder, this one is in force now
    state_.folder.clear();
    if (from.empty()) return;
    const mv::Listing old = List(from);
    std::wstring failed = old.failed;
    if (old.ok && MoveAside(from, old.files, failed)) {
        row_.leaving.clear();
        SaveRow();
    } else {
        UE_LOGW("data_place: the old files in %s stay for a later start (%s)", ForLog(from).c_str(),
                ForLog(failed).c_str());
    }
}

void Places::UseModFolder() {
    const std::wstring to = env_.modDir;
    standing_.Release();
    pm::Lock t;
    std::string before;
    const bool hadMark = ::GetFileAttributesW(pm::PathIn(to).c_str()) != INVALID_FILE_ATTRIBUTES;
    const pm::Got got = t.Take(to, pm::Hold::Alone, true);
    if (got == pm::Got::Sharing) {
        state_.waits = true;
        return;
    }
    // The old folder is not touched here, so a failure leaves no mark of it to record as void.
    if (got != pm::Got::Held || !t.ReadBytes(before)) return Failed(1, to);
    const auto fail = [&](int step, const std::wstring& path) {
        std::string now;
        if (hadMark) {
            if (t.ReadBytes(now) && now != before) PutBytes(t, before);
        } else {
            t.Release();
            if (May()) Remove(pm::PathIn(to));
        }
        Failed(step, path);
    };
    if (!Put(t, pm::Mark{pm::Says::Here, {}})) return fail(3, pm::PathIn(to));
    const rec::Row old = row_;
    row_.personal = Chosen(to);
    row_.leaving.clear();
    row_.personalChange.reset();
    Happened(to);
    if (!SaveRow()) {
        row_ = old;
        return fail(4, env_.at.file);
    }
    state_.personal = to;
    state_.trouble = Trouble::None;
    state_.folder.clear();
}

}  // namespace coop::data_place
