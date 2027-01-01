// coop/mod_data/place_home_selftest.cpp -- starts of an install with a home folder (Env::home): what takes it, what an
// update leaves, and what keeps another folder in force.

#include "selftest_world.h"

#include "coop/atomic_file/scratch_tree.h"

#include <system_error>

namespace coop::data_place::selftest {
namespace {

namespace fs = std::filesystem;
namespace pm = coop::place_mark;
namespace rec = coop::place_record;

// `w.chosen` is the home folder of every case.
Env Homed(const World& w, const wchar_t* record = L"ours") {
    Env env = w.Of(record);
    env.home = w.chosen;
    return env;
}

// What a mod manager's update or reinstall does to the mod's folder.
void Update(const World& w) {
    std::error_code ec;
    fs::remove_all(w.mod, ec);
    fs::create_directories(w.mod, ec);
}

bool AtHome(const State& s, const World& w) {
    return s.personal == w.chosen && s.trouble == Trouble::None && !s.changeFailed && !s.waits;
}

void Takes(Checks& check, const World& w) {
    w.Clear();
    const State fresh = Start(Homed(w)).state;
    check(AtHome(fresh, w) && fresh.downloaded == w.chosen && MarkOf(w.chosen) == pm::Says::Here,
          "a fresh install does not start in the home folder");

    w.Clear();
    Seed(w.mod, "mine");
    SeedOthers(w.mod);
    check(AtHome(Start(Homed(w)).state, w) && Complete(w.chosen) && Kept(fs::path(w.mod), "mine"),
          "the mod folder's files are not brought home, or the old ones are gone");

    Update(w);
    const Run updated = Start(Homed(w));
    check(AtHome(updated.state, w) && Complete(w.chosen) && updated.writes == 0,
          "an update that empties the mod folder loses the files");

    Update(w);
    check(AtHome(Start(Homed(w, L"lost")).state, w) && Complete(w.chosen) && Live(w.mod).count(L"multivoid.ini") == 0,
          "an install with no row does not use the files at home");

    w.Clear();
    Seed(w.chosen, "home");  // put there by hand: no mark
    Seed(w.mod, "new");
    const State both = Start(Homed(w)).state;
    check(AtHome(both, w) && Live(w.chosen)[L"multivoid.ini"] == "home:multivoid.ini" && Complete(w.chosen) &&
              Kept(fs::path(w.mod), "new"),
          "files at home are written over, or the mod folder's are gone");
}

void Keeps(Checks& check, const World& w) {
    for (const rec::How how : {rec::How::Bring, rec::How::Start}) {
        w.Clear();
        Seed(w.mod, "mine");
        Start(Homed(w));
        Order(Homed(w), w.mod, how);
        const State back = Start(Homed(w)).state, again = Start(Homed(w)).state;
        check(back.personal == w.mod && again.personal == w.mod && again.trouble == Trouble::None,
              "the mod folder, chosen by the player, is left for home again");
    }

    w.Clear();
    Seed(w.mod, "mine");
    Order(w.Of(), w.third, rec::How::Bring);
    Start(w.Of());
    std::error_code ec;
    check(Start(Homed(w)).state.personal == w.third && Complete(w.third) && !fs::exists(w.chosen, ec),
          "a folder the player chose is left for home");

    w.Clear();
    Seed(w.mod, "mine");
    Seed(w.chosen, "other");
    SetMark(w.chosen, pm::Says::Taking, w.third);
    const auto half = Live(w.chosen);
    const Run waits = Start(Homed(w));
    check(waits.state.personal == w.mod && waits.state.trouble == Trouble::None && Live(w.chosen) == half &&
              Complete(w.mod),
          "another install's half made change at home is used or moved");

    w.Clear();
    Seed(w.mod, "mine");
    Seed(w.chosen, "home");
    {
        pm::Lock other;
        other.Take(w.chosen, pm::Hold::Own, true);
        const State held = Start(Homed(w)).state;
        check(held.personal == w.mod && held.trouble == Trouble::None && !held.waits && Complete(w.mod),
              "a home folder another game holds is taken, or told as a trouble");
    }
    check(AtHome(Start(Homed(w)).state, w), "the home folder is not taken once the other game is gone");

    w.Clear();
    Seed(w.mod, "mine");
    coop::atomic_file::scratch::Put(fs::path(w.chosen), "a file where the folder would be");
    const State none = Start(Homed(w)).state;
    check(none.personal == w.mod && Complete(w.mod), "with no home folder to be had the mod folder does not serve");
}

// The process dies after every write of the first start in turn; the next start ends at home with every file.
void Deaths(Checks& check, const World& w) {
    for (const bool used : {false, true}) {
        bool whole = true, home = true;
        int k = 0;
        for (; k < 128; ++k) {
            w.Clear();
            Seed(w.mod, "mine");
            if (used) Seed(w.chosen, "home");
            Env dies = Homed(w);
            dies.stopAfter = k;
            const int writes = Start(dies).writes;
            const State next = Start(Homed(w)).state;
            home = home && AtHome(next, w);
            whole = whole && Complete(w.chosen) && Kept(w.root, "mine") && (!used || Kept(fs::path(w.chosen), "home"));
            if (writes < k) break;
        }
        check(home && k > 4 && k < 128, "a death in the first start keeps the next one from home");
        check(whole, "a death in the first start loses a file");
    }
}

}  // namespace

void RunHomeCases(Checks& check, const fs::path& scratch) {
    const World w(scratch / L"home");
    Takes(check, w);
    Keeps(check, w);
    Deaths(check, w);
    w.Clear();
    check(!w.stuck, "a home case left a folder or a mark held");
}

}  // namespace coop::data_place::selftest
