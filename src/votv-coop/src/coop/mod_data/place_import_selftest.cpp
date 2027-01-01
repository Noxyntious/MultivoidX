// coop/mod_data/place_import_selftest.cpp -- what is found in the folder of a switched off Multivoid, and the copy of it
// into the home folder, by itself and with the start that follows.

#include "import_steps.h"
#include "selftest_world.h"

#include "coop/atomic_file/scratch_tree.h"

#include <chrono>
#include <system_error>

namespace coop::data_place::selftest {
namespace {

namespace fs = std::filesystem;
namespace pi = coop::place_import;
namespace pm = coop::place_mark;
namespace rec = coop::place_record;

struct Install {
    const World&       w;
    const std::wstring other = (w.root / L"Team-Multivoid").native();
    const std::wstring second = (w.root / L"multivoid").native();

    Env Of() const {
        Env env = w.Of();
        env.home = w.chosen;
        return env;
    }
    std::optional<pi::Found> Look() const { return pi::Look(Of(), {second, other}); }
    // The copy of what is found; false when nothing is.
    bool Bring(int lives = -1) const {
        Env env = Of();
        env.stopAfter = lives;
        std::wstring failed;
        const std::optional<pi::Found> found = Look();
        return found && pi::Bring(env, *found, failed);
    }
    // The mod's first start after it: in the home folder, with the whole set.
    bool Starts(const std::string& set) const {
        const State s = Start(Of()).state;
        return s.personal == w.chosen && s.trouble == Trouble::None && Complete(w.chosen) &&
               Live(w.chosen)[L"multivoid.ini"] == set + ":multivoid.ini";
    }
};

void Brings(Checks& check, const Install& at) {
    const World& w = at.w;
    for (const bool off : {true, false}) {
        w.Clear();
        Seed(at.other, "mine");
        SeedOthers(at.other);
        if (off) SwitchOff(at.other);
        const auto before = Live(at.other);
        const std::optional<pi::Found> found = at.Look();
        check(found && found->folder == at.other && found->key && found->settings && found->servers && found->guests &&
                  found->files == 9 && !found->half,
              "the files of a switched off Multivoid are not found");
        check(at.Bring() && Live(at.other) == before, "the files are not copied, or the other mod's own are touched");
        check(at.Starts("mine") && !at.Look(), "the start after the copy is not at home with every file, or it is offered twice");
    }

    w.Clear();
    Seed(w.third, "mine");  // its player had chosen a folder for them
    SetMark(w.third, pm::Says::Here);
    SetMark(at.other, pm::Says::Moved, w.third);
    SwitchOff(at.other);
    const std::optional<pi::Found> away = at.Look();
    check(away && away->folder == w.third && at.Bring() && at.Starts("mine") && Complete(w.third),
          "the folder the other mod's player chose is not followed");

    w.Clear();
    Seed(at.other, "late");
    Seed(at.second, "early");
    std::error_code ec;
    for (fs::recursive_directory_iterator it(at.second, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file()) fs::last_write_time(it->path(), fs::file_time_type::clock::now() - std::chrono::hours(48));
    const std::optional<pi::Found> newest = at.Look();
    check(newest && newest->folder == at.other, "of two switched off mods the one used last is not taken");
}

void Passes(Checks& check, const Install& at) {
    const World& w = at.w;
    const auto seeded = [&](const std::wstring& own) {
        w.Clear();
        Seed(at.other, "mine");
        SwitchOff(at.other);
        if (!own.empty()) Seed(own, "new");
    };
    seeded(w.chosen);
    check(!at.Look(), "files are offered over those at home");
    seeded(w.mod);
    check(!at.Look(), "files are offered over those in the mod folder");
    seeded({});
    rec::Row row;
    row.personal = w.third;
    PutRow(at.Of(), row);
    check(!at.Look(), "files are offered to a player who chose a folder");
    seeded({});
    SetMark(w.chosen, pm::Says::Taking, w.third);
    check(!at.Look(), "files are offered over another install's half made change");
    w.Clear();
    check(!at.Look(), "files are found where there are none");

    seeded({});
    fs::create_directories(fs::path(w.chosen) / L"multivoid.ini");  // stands where a file must go
    check(!at.Bring() && Live(w.chosen).empty(), "a copy that fails leaves a part of it");
}

// The copy dies after every write in turn; the next run finishes it unasked, or asks as if for the first time.
void Deaths(Checks& check, const Install& at) {
    const World& w = at.w;
    bool whole = true, unused = true;
    int halves = 0, k = 0;
    for (; k < 64; ++k) {
        w.Clear();
        Seed(at.other, "mine");
        SwitchOff(at.other);
        const auto before = Live(at.other);
        if (at.Bring(k)) break;
        // A start that comes without the copy's end does not take the half for the whole.
        if (MarkOf(w.chosen) == pm::Says::Taking) {
            ++halves;
            const std::optional<pi::Found> again = at.Look();
            unused = unused && again && again->half && !pi::Look(at.Of(), {at.second});
        }
        whole = whole && at.Bring() && at.Starts("mine") && Live(at.other) == before;
    }
    check(whole && k < 64 && k > 9, "a death in the copy loses a file, or the copy cannot be made again");
    check(unused && halves > 8, "a half made copy is not known for one");
}

}  // namespace

void RunImportCases(Checks& check, const fs::path& scratch) {
    const World w(scratch / L"import");
    const Install at{w};
    Brings(check, at);
    Passes(check, at);
    Deaths(check, at);
    w.Clear();
    check(!w.stuck, "a case of the copies left its scratch world held");
}

}  // namespace coop::data_place::selftest
