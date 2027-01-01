// coop/mod_data/place_copy.h -- one file of the player's copied into another folder, and taken back. Private to
// coop/mod_data. Win32 only, no state; any thread.

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::data_place {

// A file a change wrote into the new place, and the SHA-256 of what it wrote.
struct Placed {
    std::wstring            file;
    std::array<uint8_t, 32> sha{};
};

// A folder or a delete that failed: its path and the system's answer. A write of a file says so itself.
void Complain(const std::wstring& path, const char* what);

bool Remove(const std::wstring& file);

// Takes back a file this run wrote: it goes when it still holds what was written. False while it stays.
bool TakeBack(const Placed& p);

// Writes `from`'s bytes as `to`, never over a file there, and reads them back. A key is private from its first
// byte; with no list to give it, it is not written. A file that was written is added to `placed`, whatever the
// read back says. `spoil` is the selftest's: the read back fails.
bool Copy(const std::wstring& from, const std::wstring& to, bool key, bool flush, bool spoil,
          std::vector<Placed>& placed);

}  // namespace coop::data_place
