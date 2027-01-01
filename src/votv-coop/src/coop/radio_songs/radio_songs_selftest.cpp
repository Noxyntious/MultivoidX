// coop/radio_songs/radio_songs_selftest.cpp -- the boot selftest of the pure parts, run once per process: each way a row
// or a song's bytes are refused, from a stated input. No engine, no session, no file.

#include "coop/radio_songs/radio_songs.h"

#include "coop/radio_songs/song_row.h"
#include "ue_wrap/core/log.h"

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace coop::radio_songs {
namespace {

using Payload = coop::net::RadioSongRowPayload;

struct Cases {
    int pass = 0, total = 0;
    const char* first = nullptr;
    void operator()(const char* what, bool ok) {
        ++total;
        if (ok) ++pass;
        else if (!first) first = what;
    }
};

// A row as the host writes it, of a song of `bytes` bytes.
Payload GoodRow(uint32_t bytes = 100, const std::string& name = "A song") {
    Id id{};
    id.fill(7);
    return RowPayload(id, 9, bytes, name);
}

void RowCases(Cases& check) {
    const auto takes = [](const Payload& p, bool isClient = true, int sender = 0, size_t len = sizeof(Payload)) {
        Row row;
        return AcceptRow(isClient, sender, &p, len, row);
    };
    Row row;
    const Payload good = GoodRow();
    check("a song", AcceptRow(true, 0, &good, sizeof(good), row) && row.track == 9 && row.bytes == 100 && row.name == "A song");
    check("a song of the largest size", takes(GoodRow(kSongMaxBytes)));
    check("a longer name is cut", takes(GoodRow(100, std::string(200, 'n'))));
    check("taken back", takes(GonePayload({}, 9)));
    check("on a host", !takes(good, false));
    check("from a guest", !takes(good, true, 1));
    check("a byte short", !takes(good, true, 0, sizeof(Payload) - 1));
    check("size 0", !takes(GoodRow(0)));
    check("size past the bound", !takes(GoodRow(kSongMaxBytes + 1)));
    check("no name", !takes(GoodRow(100, "")));
    Payload p = good;
    p.track = 0;
    check("no track", !takes(p));
    p = good;
    p.flags = 2;
    check("an unknown flag", !takes(p));
    p = good;
    p.nameLen = static_cast<uint8_t>(coop::net::kRadioSongNameBytes + 1);
    check("a name past its bound", !takes(p));
    p = good;
    p.name[coop::net::kRadioSongNameBytes - 1] = 'x';
    check("a byte behind the name", !takes(p));
    p = good;
    p.name[0] = static_cast<char>(0xC3);
    check("a name of bad UTF-8", !takes(p));
    p = GonePayload({}, 9);
    p.bytes = 1;
    check("taken back with a size", !takes(p));
    p = GonePayload({}, 9);
    p.nameLen = 1;
    p.name[0] = 'n';
    check("taken back with a name", !takes(p));
}

// `frames` empty frames of MPEG 1 Layer III, 128 kbps at 44.1 kHz: 417 bytes each.
std::vector<uint8_t> Frames(int frames) {
    std::vector<uint8_t> out;
    for (int i = 0; i < frames; ++i) {
        out.insert(out.end(), {0xFF, 0xFB, 0x90, 0x00});
        out.insert(out.end(), 413, 0);
    }
    return out;
}

void SongCases(Cases& check) {
    const auto is = [](const std::vector<uint8_t>& b) { return NotMp3(b.data(), b.size()) == nullptr; };
    const auto behind = [](std::vector<uint8_t> front, const std::vector<uint8_t>& back) {
        front.insert(front.end(), back.begin(), back.end());
        return front;
    };
    const std::vector<uint8_t> song = Frames(3);
    check("three frames", is(song));
    check("two frames", !is(Frames(2)));
    check("frames cut short", !is({song.begin(), song.end() - 1}));
    std::vector<uint8_t> tag = {'I', 'D', '3', 4, 0, 0, 0, 0, 1, 0};  // a tag of 128 bytes
    tag.resize(tag.size() + 128, 0);
    check("frames behind a tag", is(behind(tag, song)));
    check("a tag alone", !is(tag));
    tag[6] = 0x80;
    check("a tag with no length", !is(behind(tag, song)));
    check("frames behind a little padding", is(behind(std::vector<uint8_t>(1000, 0), song)));
    check("frames behind too much", !is(behind(std::vector<uint8_t>(70000, 0), song)));
    check("nothing", !is({}));
    check("a program", !is(behind({'M', 'Z'}, std::vector<uint8_t>(5000, 0x90))));
}

}  // namespace

bool RunSelftest() {
    static std::once_flag once;
    static bool verdict = false;
    std::call_once(once, [] {
        Cases check;
        RowCases(check);
        SongCases(check);
        verdict = check.first == nullptr;
        if (verdict) UE_LOGI("radio_songs selftest: %d/%d PASS", check.pass, check.total);
        else UE_LOGE("radio_songs selftest FAIL: %s (%d of %d passed)", check.first, check.pass, check.total);
    });
    return verdict;
}

}  // namespace coop::radio_songs
