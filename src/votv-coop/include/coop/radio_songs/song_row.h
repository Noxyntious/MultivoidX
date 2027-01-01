// coop/radio_songs/song_row.h -- the RadioSongRow message: the judgment of a row at a guest's receive edge and the two the
// host writes; and whether a file is an MP3. Pure: bytes in, a verdict out, no engine and no session, so the handler and
// the boot selftest read one rule.

#pragma once

#include "coop/content_fetch/fetch_types.h"
#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace coop::radio_songs {

using coop::content_fetch::Id;

// The largest song that crosses: the File stream's own ceiling (coop/net/bulk/file_type), about 11 minutes at 192 kbps.
inline constexpr uint32_t kSongMaxBytes = 16u << 20;

struct Row {
    Id          id{};
    uint64_t    track = 0;
    uint32_t    bytes = 0;  // 0 with gone
    bool        gone = false;
    std::string name;       // UTF-8, as the host wrote it; empty with gone
};

// A RadioSongRow as a guest takes it: see coop/net/protocol.h. Nothing of the payload is used when it answers false.
bool AcceptRow(bool isClient, int senderSlot, const void* payload, size_t len, Row& out);

// The row of a song the host gives out; `name` is cut at kRadioSongNameBytes on a character boundary.
coop::net::RadioSongRowPayload RowPayload(const Id& id, uint64_t track, uint32_t bytes, const std::string& name);
// The row of `track` taken back.
coop::net::RadioSongRowPayload GonePayload(const Id& id, uint64_t track);

// Null when the bytes are an MP3: past an ID3v2 tag, if one leads, MPEG Layer III frames that follow one another, three at
// the least. Else the rule they broke, a static string.
const char* NotMp3(const uint8_t* bytes, size_t len);

}  // namespace coop::radio_songs
