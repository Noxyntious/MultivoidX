// coop/radio_songs/song_folder.h (the src tree, private) -- what lies in a radio folder: the .mp3 files the game's radio
// lists, and one read whole with its hash. Files only, no engine and no session: the module's worker runs it.

#pragma once

#include "coop/radio_songs/song_row.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace coop::radio_songs {

// A file of the folder as its listing says it.
struct Listed {
    std::wstring file;       // its name alone
    uint64_t     track = 0;  // as the radio's state names it
    uint64_t     bytes = 0;
    int64_t      written = 0;
};

// The .mp3 files of `folder` itself, by name; the game's own listing enters no folder below it. Empty when it is not there.
std::vector<Listed> ListSongs(const std::filesystem::path& folder);

// The file whole, when it has `bytes` bytes, and its SHA-256. False on any other size and any error.
bool ReadSong(const std::filesystem::path& file, uint64_t bytes, std::vector<uint8_t>& out, Id& id);

}  // namespace coop::radio_songs
