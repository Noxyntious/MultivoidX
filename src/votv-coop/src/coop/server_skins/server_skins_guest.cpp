// coop/server_skins/server_skins_guest.cpp -- the rows that stand (see coop/server_skins/server_skins.h), the files
// behind them and what the body code is answered about them: a guest's by the host's word, a host's by its guests' files.
//
// The file is judged by the reader both sides share (coop/skin_file/skin_file), so nothing a host sent reaches the engine
// unchecked, and a file that says its body is an adult one is refused here whatever the row said.

#include "server_skins_detail.h"

#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/policy.h"
#include "coop/dev/server_skin_red.h"  // [dev] what the drill breaks
#include "coop/player/skin_registry.h"
#include "coop/player/slot_count.h"  // kMaxPeers
#include "coop/skin_file/skin_file.h"
#include "coop/skin_file/skin_maker.h"
#include "coop/text/name_filter.h"
#include "coop/text/utf8_codec.h"
#include "ue_wrap/core/log.h"

#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace coop::server_skins::detail::guest {
namespace {

namespace CF  = coop::content_fetch;
namespace CP  = coop::content_policy;
namespace FS  = coop::file_skins;
namespace Red = coop::dev::server_skin_red;
namespace SF  = coop::skin_file;

// A row that stands.
struct Standing {
    uint32_t bytes = 0;
    std::shared_ptr<const SF::Skin> skin;  // the file, once it landed
};

// One file a player at the most, so a host that names more is cut short.
constexpr size_t kRowsMax = coop::players::kMaxPeers;
std::unordered_map<Id, Standing, CF::IdHash> g_rows;
std::mutex g_titleMu;  // the title and the name it goes by are read on any thread
std::map<std::string, std::string> g_titles;  // by the name a row goes by
std::string g_ownName, g_ownTitle;            // this player's own file, when it is given out
coop::net::RefusalTally g_tally{"server_skins"};  // what is only counted
std::string g_denied;       // [dev] why the last denied ask was denied
constexpr const char* kAdultRule = "the file says it is an adult one";
std::string g_refused;      // [dev] why the last refused file was refused
constexpr uint32_t kRowLines = 4;  // the line about a new row is said this often a connection, then counted
uint32_t g_rowLines = 0;

// The host's title as a name may be shown.
std::string Shown(const std::string& title) {
    std::wstring wide;
    if (!coop::text::FromUtf8Strict(title.data(), title.size(), &wide)) return {};
    return coop::text::ToUtf8(coop::text::ComposeNfc(coop::text::FilterNameChars(wide)));
}

// A row stands, or the one of its id is told again.
void Put(const Id& id, uint32_t bytes, std::shared_ptr<const SF::Skin> skin, const std::string& title) {
    g_rows[id] = Standing{bytes, std::move(skin)};
    std::lock_guard<std::mutex> lk(g_titleMu);
    g_titles[coop::skins::HostSkinName(id)] = Shown(title);
}

// A row goes: nobody wants its file, and what was built of it is asked for no more. `tell`: the screens hear it.
void Drop(const Id& id, bool tell) {
    if (g_rows.erase(id) == 0) return;
    CF::Forget(kKind, id);
    SF::maker::ForgetServer(coop::skins::FileSkinName(id));
    {
        std::lock_guard<std::mutex> lk(g_titleMu);
        g_titles.erase(coop::skins::HostSkinName(id));
    }
    if (tell) FS::ServerSkinChanged(FS::ServerChange::Gone);
}

// Names a row's file to the fetch: wanted, or here already when it landed or is the one this player wears.
void Name(const Id& id, const Standing& row) {
    if (row.skin || host::Wears(id)) CF::Named(kKind, id, row.bytes);
    else if (!Red::Is(Red::Arm::UnnamedRow)) CF::Announced(kKind, id, row.bytes);
}

void Take(const Row& row) {
    if (row.gone) {
        Drop(row.id, true);
        return;
    }
    if (const auto it = g_rows.find(row.id); it != g_rows.end()) {  // the same row again, as after a join
        Name(row.id, it->second);
        return;
    }
    if (g_rows.size() >= kRowsMax) {
        g_tally.Note(0, "a skin row past the most a host gives out", coop::net::RefusalTally::Clock::now());
        return;
    }
    Put(row.id, row.bytes, nullptr, row.title);
    // At once: the row comes before the host's word that its list is whole, and the window lists what was announced.
    Name(row.id, g_rows[row.id]);
    if (g_rowLines < kRowLines) {
        ++g_rowLines;
        UE_LOGI("server_skins: the host gives out a skin file of %u bytes", row.bytes);
    } else {
        g_tally.Note(coop::net::RefusalTally::kNoSender, "the host gave out another skin file -- only counted now",
                     coop::net::RefusalTally::Clock::now());
    }
    FS::ServerSkinChanged(FS::ServerChange::Row);
}

Id IdFrom(std::span<const uint8_t> bytes) {
    Id id{};
    if (bytes.size() == id.size()) std::memcpy(id.data(), bytes.data(), id.size());
    return id;
}

}  // namespace

void OnRow(const Row& row) { Take(row); }

void HostPut(const Id& id, std::shared_ptr<const SF::Skin> skin) {
    const std::string title = skin->title;
    Put(id, 0, std::move(skin), title);
    FS::ServerSkinChanged(FS::ServerChange::Landed);
}

void HostDrop(const Id& id) { Drop(id, true); }

void OwnChanged(const Id& id, const std::string& title) {
    {
        std::lock_guard<std::mutex> lk(g_titleMu);
        g_ownName = title.empty() ? std::string() : coop::skins::HostSkinName(id);
        g_ownTitle = Shown(title);
    }
    if (!host::Hosting())
        for (const auto& [row, standing] : g_rows) Name(row, standing);  // one that was this player's own is wanted now
    FS::ServerSkinChanged(FS::ServerChange::Row);
}

void WorldReplaced() {
    if (host::Hosting()) return;  // a host's rows are the files it holds
    while (!g_rows.empty()) Drop(g_rows.begin()->first, false);
}

void Clear() {
    while (!g_rows.empty()) Drop(g_rows.begin()->first, false);
    g_denied.clear();
    g_refused.clear();
    g_rowLines = 0;
}

std::string RowTitle(const std::string& name) {
    std::lock_guard<std::mutex> lk(g_titleMu);
    if (const auto it = g_titles.find(name); it != g_titles.end()) return it->second;
    return !name.empty() && name == g_ownName ? g_ownTitle : std::string();
}

bool RowStands(std::span<const uint8_t> id) { return g_rows.count(IdFrom(id)) != 0 || host::Wears(IdFrom(id)); }

bool Shows() { return host::Hosting() || CP::MayShow(CP::Kind::Skins); }

FS::Answer Ask(const std::string& name) {
    if (!Shows()) return {FS::Wearable::No};
    for (const auto& [id, row] : g_rows) {
        if (coop::skins::HostSkinName(id) != name) continue;
        if (row.skin) return SF::maker::AskServer(row.skin);
        if (host::Wears(id)) break;
        return {CF::Refused(kKind, id) ? FS::Wearable::No : FS::Wearable::Making};  // on its way
    }
    // Another player in the very file this one wears: it lies in the own folder.
    const Id own = host::OwnId();
    if (host::Wears(own) && coop::skins::HostSkinName(own) == name) return FS::Ask(coop::skins::FileSkinName(own));
    return {FS::Wearable::No};
}

CF::Checked Check(const Id&, const uint8_t* bytes, size_t len) {
    auto skin = std::make_shared<SF::Skin>();
    const SF::Refusal why = SF::Check(bytes, len, *skin);
    if (why != SF::Refusal::None) return {nullptr, SF::RefusalName(why)};
    // Refused here, an adult file is neither kept on this PC nor landed, whether it came or was kept.
    if (skin->adult && !Red::Is(Red::Arm::SkipMark)) return {nullptr, kAdultRule};
    return {std::move(skin), nullptr};
}

CF::Landed Land(const Id& id, void* product) {
    if (!product) return CF::Landed::Refuse;
    SF::Skin& skin = *static_cast<SF::Skin*>(product);
    const auto it = g_rows.find(id);
    if (it == g_rows.end() || it->second.skin) return CF::Landed::Kept;  // no row waits for it: dropped
    it->second.skin = std::make_shared<const SF::Skin>(std::move(skin));
    FS::ServerSkinChanged(FS::ServerChange::Landed);
    return CF::Landed::Kept;
}

void Told(CF::Told what, const Id& id, const char* rule) {
    if (what == CF::Told::Denied) g_denied = rule ? rule : "";
    if (what != CF::Told::Refused) return;
    g_refused = rule ? rule : "";
    UE_LOGW("server_skins: a skin file of the host's is refused for this connection (%s)", rule);
    if (g_rows.count(id)) FS::ServerSkinChanged(FS::ServerChange::Failed);
}

bool Holds(const Id& id) {
    const auto it = g_rows.find(id);
    return (it != g_rows.end() && it->second.skin) || host::Wears(id);
}

bool StandingRow(Id& id, bool& held) {
    if (g_rows.empty()) return false;
    id = g_rows.begin()->first;
    held = g_rows.begin()->second.skin != nullptr;
    return true;
}

coop::net::RefusalTally& Tally() { return g_tally; }
std::string DeniedRule() { return g_denied; }
std::string RefusedRule() { return g_refused; }
bool RefusedAsAdult() { return g_refused == kAdultRule; }

}  // namespace coop::server_skins::detail::guest
