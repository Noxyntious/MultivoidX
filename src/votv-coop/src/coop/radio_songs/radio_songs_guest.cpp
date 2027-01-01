// coop/radio_songs/radio_songs_guest.cpp -- the guest's side (see coop/radio_songs/radio_songs.h): the rows that stand, the
// files received for them, and what the radios' wrapper is answered.
//
// A row is first held against this player's own radio folder: a file there of the same track, size and hash is the host's
// song, and nothing is fetched. A received song is judged on a worker (Check) and written there under its hash; it stays for
// the process, which the next start sweeps, and the oldest goes past kFilesMax. coop/content_store keeps its bytes longer.

#include "radio_songs_detail.h"
#include "song_folder.h"

#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/policy.h"
#include "coop/content_store/content_store.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/printer_model/model_tree.h"
#include "coop/printer_model/model_worker.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"
#include "ue_wrap/core/paths.h"

#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace coop::radio_songs::detail::guest {
namespace {

namespace CF = coop::content_fetch;
namespace CP = coop::content_policy;
namespace PM = coop::printer_model;  // its work area's folder and its worker
namespace W  = coop::printer_model::worker;
using Bytes = std::vector<uint8_t>;

constexpr uint64_t kAheadEveryMs = 1000;         // between two looks for a song to fetch before it is played
constexpr uint64_t kAheadPatienceMs = 300'000;   // one that does not come is waited for this long
constexpr uint64_t kAheadMost = 128ull << 20;    // fetched so in one connection; what a radio plays is not counted
constexpr uint64_t kFilesMax = 512ull << 20;     // written and kept for the process
constexpr uint64_t kInUseMs = 60'000;            // a file a radio asked for this lately is not let go

enum class Own : uint8_t { Unknown, Looking, No, Yes };  // whether this player's radio folder has the song

struct Standing {
    Id id{};
    uint32_t bytes = 0;
    std::wstring name;
    Own own = Own::Unknown;
    std::wstring ownLink;
    bool reopen = false;  // the player's choice moved: an ask that was denied is opened again
    bool failed = false;  // it could not be written here
    bool ahead = false;   // asked for before it was played
};
std::unordered_map<uint64_t, Standing> g_rows;  // by track

// A song written here.
struct File {
    std::wstring link;
    uint32_t bytes = 0;
    bool ready = false;  // false while the worker writes it
    uint64_t used = 0;
};
std::unordered_map<Id, File, CF::IdHash> g_files;
std::unordered_map<std::wstring, Id> g_links;

coop::net::RefusalTally g_tally{"radio_songs"};
uint64_t g_nextAheadMs = 0;
uint64_t g_aheadBytes = 0;
uint64_t g_ahead = 0;  // the track fetched ahead now, 0 for none
uint64_t g_aheadSinceMs = 0;
bool g_connected = false;

PM::Tree& Tree() {
    // Never destroyed: the worker may still use it as the process ends, and the lock goes with the process.
    static PM::Tree* const tree = new PM::Tree;
    return *tree;
}

// <mod data>/radio_songs, "" with no data folder.
std::filesystem::path Root() {
    const std::wstring& data = ue_wrap::paths::ModDataDir();
    return data.empty() ? std::filesystem::path() : std::filesystem::path(data) / L"radio_songs";
}

std::wstring FileName(const Id& id) { return PM::HexName(id.data(), id.size()) + L".mp3"; }

// The host's name of a song as a name may be shown.
std::wstring Shown(const std::string& name) {
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(name.data(), name.size(), &wide)) return {};
    return coop::text::ComposeNfc(coop::text::FilterNameChars(wide));
}

Standing* RowOf(uint64_t track) {
    const auto it = g_rows.find(track);
    return it == g_rows.end() ? nullptr : &it->second;
}

bool AnyRowOf(const Id& id) {
    for (const auto& [track, row] : g_rows)
        if (row.id == id) return true;
    return false;
}

// The rows not yet held against the player's own folder, in one job: the folder is listed once, and only a file of the same
// track and size is read.
void LookAtOwn() {
    struct Ask {
        uint64_t track;
        Id id;
        uint32_t bytes;
        std::wstring own;
    };
    auto asks = std::make_shared<std::vector<Ask>>();
    for (const auto& [track, row] : g_rows)
        if (row.own == Own::Unknown) asks->push_back(Ask{track, row.id, row.bytes, {}});
    if (asks->empty()) return;
    const std::filesystem::path folder = RadioFolder();
    if (folder.empty()) return;  // no world yet: asked again at the next tick
    for (const Ask& ask : *asks) g_rows[ask.track].own = Own::Looking;
    W::Post([asks, folder] {
        W::Guarded([&] {
            const std::vector<Listed> files = ListSongs(folder);
            Bytes bytes;
            Id id{};
            for (Ask& ask : *asks)
                for (const Listed& file : files)
                    if (file.track == ask.track && file.bytes == ask.bytes && ReadSong(folder / file.file, file.bytes, bytes, id) &&
                        id == ask.id)
                        ask.own = (folder / file.file).generic_wstring();
        });
        W::PostDone([asks] {
            for (const Ask& ask : *asks) {
                Standing* const row = RowOf(ask.track);
                if (!row || row->id != ask.id || row->own != Own::Looking) continue;
                row->own = ask.own.empty() ? Own::No : Own::Yes;
                row->ownLink = ask.own;
            }
        });
    });
}

bool Lacks(const Standing& row) {
    return row.own == Own::No && !row.failed && !g_files.count(row.id) && !CF::Refused(kKind, row.id);
}

// The oldest files nobody listens to go until `bytes` more fit.
void MakeRoom(uint32_t bytes) {
    const uint64_t now = coop::net::NowMs();
    for (;;) {
        uint64_t held = bytes;
        auto oldest = g_files.end();
        for (auto it = g_files.begin(); it != g_files.end(); ++it) {
            held += it->second.bytes;
            if (!it->second.ready || now - it->second.used < kInUseMs) continue;
            if (oldest == g_files.end() || it->second.used < oldest->second.used) oldest = it;
        }
        if (held <= kFilesMax || oldest == g_files.end()) return;
        W::Post([name = FileName(oldest->first)] { Tree().Remove(name); });
        g_links.erase(oldest->second.link);
        g_files.erase(oldest);
    }
}

void OnWritten(const Id& id, const std::wstring& link) {
    const auto it = g_files.find(id);
    if (it == g_files.end()) return;
    if (!link.empty()) {
        it->second.ready = true;
        it->second.link = link;
        g_links[link] = id;
        return;
    }
    g_files.erase(it);
    UE_LOGW("radio_songs: a song of the host's could not be written here -- a radio that plays it stays silent");
    for (auto& [track, row] : g_rows)
        if (row.id == id) row.failed = true;
}

// One song more before it is played, while nothing else moves and no radio waits for one.
void FetchAhead(uint64_t now) {
    if (now < g_nextAheadMs) return;
    g_nextAheadMs = now + kAheadEveryMs;
    if (!CP::MayShow(CP::Kind::Music) || CP::DownloadsOf(CP::Kind::Music) == CP::Downloads::None || !CF::Quiet()) return;
    if (g_ahead) {
        const Standing* const row = RowOf(g_ahead);
        if (row && Lacks(*row) && now - g_aheadSinceMs < kAheadPatienceMs) return;
        g_ahead = 0;
    }
    for (auto& [track, row] : g_rows) {
        if (row.ahead || !Lacks(row) || g_aheadBytes + row.bytes > kAheadMost ||
            coop::content_store::Has(row.id, row.bytes))  // on this PC already: read when a radio plays it
            continue;
        row.ahead = true;
        g_ahead = track;
        g_aheadSinceMs = now;
        g_aheadBytes += row.bytes;
        CF::Need(kKind, row.id, row.bytes);
        return;
    }
}

void DropRow(uint64_t track) {
    const auto it = g_rows.find(track);
    if (it == g_rows.end()) return;
    const Id id = it->second.id;
    g_rows.erase(it);
    if (!AnyRowOf(id)) CF::Forget(kKind, id);
}

}  // namespace

void Sweep() {
    if (const std::filesystem::path root = Root(); !root.empty()) W::Post([root] { PM::Tree::Sweep(root); });
}

void Tick(coop::net::Session& session) {
    g_connected = session.connected();
    if (!g_connected || g_rows.empty()) return;
    LookAtOwn();
    FetchAhead(coop::net::NowMs());
}

void OnRow(const Row& row) {
    if (row.gone) {
        DropRow(row.track);
        return;
    }
    Standing* const old = RowOf(row.track);
    if (old && old->id == row.id) {  // the same row again, as after a join
        CF::Named(kKind, row.id, row.bytes);
        return;
    }
    if (!old && g_rows.size() >= kSongsMax) {
        g_tally.Note(0, "a radio song's row past the most a host gives out", coop::net::RefusalTally::Clock::now());
        return;
    }
    if (old) DropRow(row.track);
    Standing& standing = g_rows[row.track];
    standing.id = row.id;
    standing.bytes = row.bytes;
    standing.name = Shown(row.name);
    // At once: the row comes before the host's word that its list is whole, and the window lists what was named.
    CF::Named(kKind, row.id, row.bytes);
}

void OnPolicyChange() {
    for (auto& [track, row] : g_rows) row.reopen = true;
    g_ahead = 0;
}

void WorldReplaced() {
    while (!g_rows.empty()) DropRow(g_rows.begin()->first);
    g_ahead = 0;
}

void Clear() {
    WorldReplaced();
    g_aheadBytes = 0;
    g_nextAheadMs = 0;
    g_connected = false;
}

void Ask(uint64_t track) {
    Standing* const row = RowOf(track);
    if (!row) return;
    if (const auto it = g_files.find(row->id); it != g_files.end()) it->second.used = coop::net::NowMs();
    if (!Lacks(*row)) return;
    if (std::exchange(row->reopen, false)) CF::Announced(kKind, row->id, row->bytes);
    else CF::Need(kKind, row->id, row->bytes);
}

bool OnItsWay(uint64_t track) {
    const Standing* const row = RowOf(track);
    if (!row || row->failed || CF::Refused(kKind, row->id)) return false;
    if (row->own != Own::No) return row->own != Own::Yes;
    if (!CP::MayShow(CP::Kind::Music)) return false;
    return g_files.count(row->id) != 0 || coop::content_store::Has(row->id, row->bytes) ||
           CP::DownloadsOf(CP::Kind::Music) != CP::Downloads::None;
}

bool Find(uint64_t track, ue_wrap::media_device::Lent& out) {
    const Standing* const row = g_connected ? RowOf(track) : nullptr;
    if (!row) return false;
    if (row->own == Own::Yes) {
        out = {row->name, row->ownLink, true};
        return true;
    }
    const auto it = g_files.find(row->id);
    if (it == g_files.end() || !it->second.ready || !CP::MayShow(CP::Kind::Music)) return false;
    out = {row->name, it->second.link, false};
    return true;
}

uint64_t TrackOf(const std::wstring& link) {
    const auto it = g_links.find(link);
    if (it == g_links.end()) return 0;
    for (const auto& [track, row] : g_rows)
        if (row.id == it->second) return track;
    return 0;
}

CF::Checked Check(const Id&, const uint8_t* bytes, size_t len) {
    if (const char* const why = NotMp3(bytes, len)) return {nullptr, why};
    return {std::make_shared<Bytes>(bytes, bytes + len), nullptr};
}

CF::Landed Land(const Id& id, void* product) {
    if (!product) return CF::Landed::Refuse;
    if (!AnyRowOf(id) || g_files.count(id)) return CF::Landed::Kept;  // no row waits for it: dropped
    auto bytes = std::make_shared<Bytes>(std::move(*static_cast<Bytes*>(product)));
    MakeRoom(static_cast<uint32_t>(bytes->size()));
    g_files[id] = File{{}, static_cast<uint32_t>(bytes->size()), false, coop::net::NowMs()};
    W::Post([id, bytes, root = Root()] {
        std::wstring link;
        W::Guarded([&] {
            const std::wstring name = FileName(id);
            if (!root.empty() && Tree().Open(root) && Tree().Write(name, *bytes)) link = (Tree().Folder() / name).generic_wstring();
        });
        W::PostDone([id, link] { OnWritten(id, link); });
    });
    return CF::Landed::Kept;
}

void Told(CF::Told what, const Id&, const char* rule) {
    if (what == CF::Told::Refused) UE_LOGW("radio_songs: a song of the host's is refused for this connection (%s)", rule);
}

bool Holds(const Id& id) {
    if (g_files.count(id)) return true;
    for (const auto& [track, row] : g_rows)
        if (row.id == id && row.own == Own::Yes) return true;
    return false;
}

coop::net::RefusalTally& Tally() { return g_tally; }

}  // namespace coop::radio_songs::detail::guest
