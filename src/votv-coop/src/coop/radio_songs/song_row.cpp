// coop/radio_songs/song_row.cpp -- see coop/radio_songs/song_row.h.

#include "coop/radio_songs/song_row.h"

#include "coop/net/bulk/file_type.h"
#include "coop/text/utf8_codec.h"

#include <cstring>

namespace coop::radio_songs {

static_assert(kSongMaxBytes <= coop::net::bulk::kFileMaxBytes, "a song must fit a File stream");

namespace {

// The length in bytes of the Layer III frame whose four header bytes stand at `h`, 0 when they are none.
size_t FrameBytes(const uint8_t* h) {
    static constexpr uint16_t kRates1[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
    static constexpr uint16_t kRates2[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};
    static constexpr uint32_t kHz[4] = {44100, 48000, 32000, 0};
    if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0) return 0;
    const unsigned version = (h[1] >> 3) & 3u, layer = (h[1] >> 1) & 3u;  // 3: MPEG 1, 2: 2, 0: 2.5; layer 1: III
    if (version == 1 || layer != 1) return 0;
    const bool first = version == 3;
    const uint32_t kbps = (first ? kRates1 : kRates2)[h[2] >> 4];
    const uint32_t hz = kHz[(h[2] >> 2) & 3u] >> (first ? 0 : version == 2 ? 1 : 2);
    if (kbps == 0 || hz == 0) return 0;
    return (first ? 144000u : 72000u) * kbps / hz + ((h[2] >> 1) & 1u);
}

}  // namespace

bool AcceptRow(bool isClient, int senderSlot, const void* payload, size_t len, Row& out) {
    coop::net::RadioSongRowPayload p;
    if (!isClient || senderSlot != 0 || !payload || len != sizeof(p)) return false;
    std::memcpy(&p, payload, sizeof(p));
    if ((p.flags & static_cast<uint8_t>(~coop::net::kRadioSongGone)) != 0 || p.track == 0) return false;
    const bool gone = (p.flags & coop::net::kRadioSongGone) != 0;
    if (gone ? (p.bytes != 0 || p.nameLen != 0)
             : (p.bytes < 1 || p.bytes > kSongMaxBytes || p.nameLen < 1 || p.nameLen > coop::net::kRadioSongNameBytes))
        return false;
    for (size_t i = p.nameLen; i < coop::net::kRadioSongNameBytes; ++i)
        if (p.name[i] != 0) return false;
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(p.name, p.nameLen, &wide)) return false;
    Row row;
    std::memcpy(row.id.data(), p.id, row.id.size());
    row.track = p.track;
    row.bytes = p.bytes;
    row.gone = gone;
    row.name.assign(p.name, p.nameLen);
    out = std::move(row);
    return true;
}

coop::net::RadioSongRowPayload RowPayload(const Id& id, uint64_t track, uint32_t bytes, const std::string& name) {
    coop::net::RadioSongRowPayload p = GonePayload(id, track);
    p.flags = 0;
    p.bytes = bytes;
    const std::string cut = coop::text::CapUtf8Bytes(name, coop::net::kRadioSongNameBytes);
    p.nameLen = static_cast<uint8_t>(cut.size());
    std::memcpy(p.name, cut.data(), cut.size());
    return p;
}

coop::net::RadioSongRowPayload GonePayload(const Id& id, uint64_t track) {
    coop::net::RadioSongRowPayload p{};
    std::memcpy(p.id, id.data(), id.size());
    p.track = track;
    p.flags = coop::net::kRadioSongGone;
    return p;
}

const char* NotMp3(const uint8_t* bytes, size_t len) {
    constexpr size_t kPadding = 64u << 10;  // what may lie between the tag and the first frame
    constexpr int kFrames = 3;
    size_t at = 0;
    if (len >= 10 && std::memcmp(bytes, "ID3", 3) == 0) {
        size_t tag = 0;
        for (int i = 6; i < 10; ++i) {
            if (bytes[i] & 0x80) return "its ID3 tag has no length";
            tag = (tag << 7) | bytes[i];
        }
        at = 10 + tag + ((bytes[5] & 0x10) ? 10 : 0);
        if (at >= len) return "its ID3 tag is longer than the file";
    }
    for (const size_t end = at + kPadding; at < end && at + 4 <= len; ++at) {
        size_t next = at;
        int frames = 0;
        while (frames < kFrames && next + 4 <= len) {
            const size_t bytesOfFrame = FrameBytes(bytes + next);
            if (bytesOfFrame == 0) break;
            next += bytesOfFrame;
            ++frames;
        }
        if (frames == kFrames && next <= len) return nullptr;
    }
    return "no three MP3 frames follow one another";
}

}  // namespace coop::radio_songs
