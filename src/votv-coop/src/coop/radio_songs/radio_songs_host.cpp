// coop/radio_songs/radio_songs_host.cpp -- the host's side (see coop/radio_songs/radio_songs.h): the songs of its radio
// folder, the rows guests are told and the bytes they get.
//
// The folder is listed as hosting starts and every kLookEvery after. A file whose size and time have not moved keeps the
// hash it was read with; a new one is read and hashed on the worker, one file a job, so what else waits there goes between.
// The bytes are read and hashed again when a guest asks, so only what the row names leaves this PC.

#include "radio_songs_detail.h"
#include "song_folder.h"

#include "coop/content_policy/host_offer.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/notice/hint_feed.h"
#include "coop/printer_model/model_worker.h"
#include "coop/text/utf8_codec.h"
#include "l10n/l10n.h"
#include "ue_wrap/core/log.h"

#include <algorithm>
#include <map>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::radio_songs::detail::host {
namespace {

namespace CF = coop::content_fetch;
namespace N  = coop::net;
namespace W  = coop::printer_model::worker;
using Bytes = N::bulk::Bytes;
using BytesPtr = N::bulk::BytesPtr;

constexpr uint64_t kLookEvery = 10'000;
constexpr size_t   kHeldFiles = 2;       // read and not yet on their way
constexpr uint64_t kHeldStaleMs = 5000;  // a held file nobody has asked about for this long may make room

// A file as it was read: what it hashed to, or why it does not cross.
struct Known {
    uint64_t bytes = 0;
    int64_t written = 0;
    Id id{};
    bool crosses = false;
};
using KnownMap = std::map<std::wstring, Known>;

// A song given out.
struct Song {
    Id id{};
    uint32_t bytes = 0;
    std::wstring file;
    bool sent = false;  // every guest whose world is up was told
};

// One look at the folder, on the worker from file to file.
struct Look {
    std::filesystem::path folder;
    std::vector<Listed> files;
    size_t at = 0;
    KnownMap known;  // what the last look knew; what stands at the end is this one's
    KnownMap now;
    uint32_t generation = 0;
};

// A file read for a guest's ask, held until its stream takes it.
struct Held {
    Id id{};
    BytesPtr bytes;  // null while the read is out
    uint64_t asked = 0;
};

N::Session* g_session = nullptr;  // of the last tick, null before one
std::unordered_map<uint64_t, Song> g_songs;  // by track
std::vector<std::pair<uint64_t, Id>> g_gone;  // rows still to be taken back
KnownMap g_known;
std::filesystem::path g_folder;  // the one the songs are of
std::vector<Held> g_held;
bool g_looking = false;
bool g_looked = false;           // a look has ended since hosting began, or there is no folder to look at
uint64_t g_nextLookMs = 0;
uint32_t g_generation = 1;       // a look or a read of an ended session is dropped
bool g_saidShared = false;       // once a session

bool HostingNow() { return g_session && g_session->running() && g_session->role() == N::Role::Host; }

const Song* SongOf(const Id& id) {
    for (const auto& [track, song] : g_songs)
        if (song.id == id) return &song;
    return nullptr;
}

Held* FindHeld(const Id& id) {
    for (Held& h : g_held)
        if (h.id == id) return &h;
    return nullptr;
}

void DropHeld(const Id& id) {
    g_held.erase(std::remove_if(g_held.begin(), g_held.end(), [&id](const Held& h) { return h.id == id; }), g_held.end());
}

// A song as the radio's interface names it: the file's name without its end.
std::string NameOf(const std::wstring& file) { return coop::text::ToUtf8(file.substr(0, file.size() - 4)); }

N::RadioSongRowPayload PayloadOf(uint64_t track, const Song& song) { return RowPayload(song.id, track, song.bytes, NameOf(song.file)); }

// To every guest whose world is up. With none there is nothing to send: a joiner gets the rows with its join.
void SendUnsent() {
    const bool anyone = g_session->AnyWorldReadyPeer();
    while (!g_gone.empty()) {
        const N::RadioSongRowPayload p = GonePayload(g_gone.back().second, g_gone.back().first);
        if (anyone && !g_session->SendReliable(N::ReliableKind::RadioSongRow, &p, sizeof(p))) return;
        g_gone.pop_back();
    }
    for (auto& [track, song] : g_songs) {
        if (song.sent) continue;
        const N::RadioSongRowPayload p = PayloadOf(track, song);
        if (anyone && !g_session->SendReliable(N::ReliableKind::RadioSongRow, &p, sizeof(p))) return;
        song.sent = true;
    }
}

void TellOnce() {
    if (g_saidShared || g_songs.empty() || !g_session->AnyWorldReadyPeer()) return;
    g_saidShared = true;
    coop::hint_feed::Say(l10n::T("Guests can download the songs in your radio folder, to hear your radio."),
                         coop::hint_feed::Kind::Notice);
}

// What the folder holds now becomes what is given out: the first kSongsMax that cross, in the order of their names.
void Took(const Look& look) {
    std::unordered_map<uint64_t, Song> songs;
    size_t past = 0;
    for (const Listed& file : look.files) {
        const auto known = look.now.find(file.file);
        if (known == look.now.end() || !known->second.crosses) continue;
        if (songs.size() >= kSongsMax && !songs.count(file.track)) {
            ++past;
            continue;
        }
        songs[file.track] = Song{known->second.id, static_cast<uint32_t>(known->second.bytes), file.file, false};
    }
    const bool had = !g_songs.empty();
    size_t added = 0, gone = 0;
    for (auto& [track, song] : songs) {
        const auto was = g_songs.find(track);
        if (was != g_songs.end() && was->second.id == song.id) song.sent = was->second.sent;
        else ++added;
    }
    for (const auto& [track, song] : g_songs)
        if (!songs.count(track)) {
            g_gone.emplace_back(track, song.id);
            ++gone;
        }
    // A track that came back is named by its new row, behind no word that it is gone.
    g_gone.erase(std::remove_if(g_gone.begin(), g_gone.end(), [&songs](const auto& g) { return songs.count(g.first) != 0; }),
                 g_gone.end());
    g_songs = std::move(songs);
    g_folder = look.folder;
    if (added || gone)
        UE_LOGI("radio_songs: %zu song(s) of the radio folder are given out (%zu new, %zu gone, %zu past the most that are)",
                g_songs.size(), added, gone, past);
    if (had == g_songs.empty()) coop::content_policy::host_offer::NotifyHostOfferChanged();
}

// Worker: one file of the look, then itself again behind what else waits.
void Step(const std::shared_ptr<Look>& look) {
    W::Guarded([&] {
        while (look->at < look->files.size()) {
            const Listed& file = look->files[look->at++];
            const auto was = look->known.find(file.file);
            if (was != look->known.end() && was->second.bytes == file.bytes && was->second.written == file.written) {
                look->now[file.file] = was->second;
                continue;
            }
            Known known{file.bytes, file.written, {}, false};
            const char* why = file.bytes > kSongMaxBytes ? "it is larger than 16 MB" : nullptr;
            Bytes bytes;
            if (!why && !ReadSong(look->folder / file.file, file.bytes, bytes, known.id)) {
                // Still being written, or open elsewhere: the next look reads it again.
                UE_LOGI("radio_songs: '%ls' could not be read now", file.file.c_str());
                return;
            }
            if (!why) why = NotMp3(bytes.data(), bytes.size());
            known.crosses = why == nullptr;
            if (why) UE_LOGW("radio_songs: '%ls' is not given to guests: %s", file.file.c_str(), why);
            look->now[file.file] = known;
            return;
        }
    });
    if (look->at < look->files.size()) {
        W::Post([look] { Step(look); });
        return;
    }
    W::PostDone([look] {
        if (look->generation != g_generation) return;
        g_looking = false;
        g_looked = true;
        g_known = look->now;
        if (HostingNow()) Took(*look);
    });
}

void StartLook() {
    const std::filesystem::path folder = RadioFolder();
    if (folder.empty()) return;  // no world yet: asked again next time
    g_looking = true;
    auto look = std::make_shared<Look>();
    look->folder = folder;
    look->generation = g_generation;
    if (folder == g_folder) look->known = g_known;
    W::Post([look] {
        W::Guarded([&] { look->files = ListSongs(look->folder); });
        Step(look);
    });
}

}  // namespace

void Tick(coop::net::Session& session) {
    g_session = &session;
    if (!HostingNow()) return;
    const uint64_t now = N::NowMs();
    if (!g_looking && now >= g_nextLookMs) {
        g_nextLookMs = now + kLookEvery;
        StartLook();
    }
    SendUnsent();
    TellOnce();
}

void SendJoin(int slot) {
    if (!HostingNow()) return;
    int sent = 0;
    for (auto& [track, song] : g_songs) {
        const N::RadioSongRowPayload p = PayloadOf(track, song);
        if (g_session->SendReliableToSlot(slot, N::ReliableKind::RadioSongRow, &p, sizeof(p))) ++sent;
        else song.sent = false;  // told to all again
    }
    if (sent) UE_LOGI("radio_songs: %d row(s) sent to joiner slot %d", sent, slot);
}

void OnLastPeerLeft() { g_held.clear(); }

void Clear() {
    const bool had = !g_songs.empty();
    ++g_generation;
    g_songs.clear();
    g_gone.clear();
    g_held.clear();
    g_looking = g_looked = g_saidShared = false;
    g_nextLookMs = 0;
    if (had) coop::content_policy::host_offer::NotifyHostOfferChanged();
}

uint32_t SizeOf(const Id& id) {
    if (!HostingNow()) return 0;
    const Song* const song = SongOf(id);
    return song ? song->bytes : 0;
}

CF::Ready ReadyOf(const Id& id) {
    const Song* const song = HostingNow() ? SongOf(id) : nullptr;
    if (!song) return CF::Ready::Gone;
    const uint64_t now = N::NowMs();
    if (Held* const held = FindHeld(id)) {
        held->asked = now;
        return held->bytes ? CF::Ready::Yes : CF::Ready::Reading;
    }
    if (g_held.size() >= kHeldFiles) {
        const auto stale = std::find_if(g_held.begin(), g_held.end(), [now](const Held& h) {
            return h.bytes && now - h.asked > kHeldStaleMs;
        });
        if (stale == g_held.end()) return CF::Ready::Reading;
        g_held.erase(stale);
    }
    g_held.push_back(Held{id, nullptr, now});
    W::Post([id, path = g_folder / song->file, file = song->file, size = song->bytes, generation = g_generation] {
        BytesPtr got;
        W::Guarded([&] {
            auto read = std::make_shared<Bytes>();
            Id as{};
            if (ReadSong(path, size, *read, as) && as == id) got = std::move(read);
        });
        W::PostDone([id, file, generation, bytes = std::move(got)] {
            if (generation != g_generation) return;
            Held* const held = FindHeld(id);
            if (!held) return;
            if (bytes) {
                held->bytes = bytes;
                return;
            }
            UE_LOGW("radio_songs: '%ls' is no longer what its row says -- the folder is read again", file.c_str());
            DropHeld(id);
            g_known.erase(file);
            for (auto it = g_songs.begin(); it != g_songs.end();) {
                if (it->second.id != id) {
                    ++it;
                    continue;
                }
                g_gone.emplace_back(it->first, id);
                it = g_songs.erase(it);
            }
            g_nextLookMs = 0;
        });
    });
    return CF::Ready::Reading;
}

BytesPtr BytesOf(const Id& id) {
    Held* const held = FindHeld(id);
    if (!held || !held->bytes) return {};
    BytesPtr bytes = std::move(held->bytes);
    DropHeld(id);
    return bytes;
}

bool HasOffer() { return !g_songs.empty(); }

bool AllAnnounced() {
    if (!HostingNow()) return true;
    if (!g_looked || !g_gone.empty()) return false;
    for (const auto& [track, song] : g_songs)
        if (!song.sent) return false;
    return true;
}

}  // namespace coop::radio_songs::detail::host
