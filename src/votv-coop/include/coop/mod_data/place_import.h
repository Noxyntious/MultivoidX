// coop/mod_data/place_import.h -- the player's files that a Multivoid beside this mod still holds, for the first start
// of MultivoidX: a player who switched Multivoid off in his mod manager would otherwise begin as a new player. They
// are copied into the home folder, never moved, so that Multivoid can be switched on again. Win32 only.
//
// Both calls come before anything asks coop/mod_data/data_place for a folder: the start then finds the files at home
// and uses them (Places::TakeHome).

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace coop::place_import {

struct Found {
    std::wstring folder;  // where the files lie: the other mod's folder, or the one its player chose
    std::wstring tail;    // what each file's name carries there (`.old` of a mod a manager switched off)
    bool         key = false, settings = false, servers = false, guests = false;
    uint32_t     files = 0;
    bool         half = false;  // an earlier copy from here died on its way: it is finished without a question
};

// What can be brought over, from `switchedOff`, the folders of the other Multivoids; of several, the one used last.
// Nothing when this install has files of its own or a folder the player chose. Reads files only.
std::optional<Found> Look(const std::vector<std::wstring>& switchedOff);

// Copies what was found into the home folder. All of it or nothing: false leaves the home folder as it was, and
// `failed` names the file or folder that stopped it.
bool Bring(const Found& found, std::wstring& failed);

}  // namespace coop::place_import
