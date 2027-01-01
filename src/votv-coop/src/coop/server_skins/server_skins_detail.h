// coop/server_skins/server_skins_detail.h (the src tree, private) -- what the module's files share: server_skins (the
// registration and the lifecycle), server_skins_host (this player's own file, given out by either side), server_skins_uploads
// (the host's: its guests' files) and server_skins_guest (the rows that stand and the files behind them). Nothing outside coop/server_skins includes it.

#pragma once

#include "coop/content_fetch/fetch_types.h"
#include "coop/content_policy/content_kind.h"
#include "coop/net/refusal_tally.h"
#include "coop/player/file_skin_source.h"
#include "coop/server_skins/skin_row.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::skin_file {
struct Skin;
}  // namespace coop::skin_file

namespace coop::server_skins::detail {

inline constexpr uint8_t kKind = static_cast<uint8_t>(coop::content_policy::Kind::Skins);

namespace host {
void Tick(coop::net::Session& session);
void SendJoin(int slot);
void OnLastPeerLeft();
// Guest: the host's list is whole, so its world is up for this player's offer; and its answer to that offer.
void OnListEnd();
void OnAnswer(const Id& id, bool take);
void WorldReplaced();
// This player is the host of a session.
bool Hosting();
// The file of this id is the one this player wears and gives out.
bool Wears(const Id& id);
const Id& OwnId();
// The row of `id` taken back: a host's to all, a guest's offer to the host.
void SendGone(const Id& id);
void Clear();
// coop/player/local_body's two calls about a pick, and the library's about a walk that ended.
void OnPicked(const std::string& name);
void OnAnnounced();
void OnWalkEnd();
// The seam's answers about this player's own file.
std::string SharedId(const std::string& name);
bool OnlyMine(const std::string& name);
// The content modules' answers.
uint32_t SizeOf(const Id& id);
coop::content_fetch::Ready ReadyOf(const Id& id);
coop::net::bulk::BytesPtr BytesOf(const Id& id);
bool HasOffer();
bool AllAnnounced();
// [dev]
bool Entry(Id& id);
uint32_t SaidShared();
uint32_t SaidAdult();
}  // namespace host

// The host's side of its guests' files.
namespace uploads {
void Install();
void OnOffer(int slot, const Row& row);
void Tick(coop::net::Session& session);
void SendJoin(int slot);
void Clear();
bool Has(const Id& id);
bool Any();
bool AllSent();
coop::net::bulk::BytesPtr BytesOf(const Id& id);
}  // namespace uploads

namespace guest {
void OnRow(const Row& row);
// Host: a guest's file came, or is given out no more.
void HostPut(const Id& id, std::shared_ptr<const coop::skin_file::Skin> skin);
void HostDrop(const Id& id);
// What this player wears and gives out changed; `title` is empty with none.
void OwnChanged(const Id& id, const std::string& title);
void WorldReplaced();
void Clear();
// The seam's answers about the server's skin.
std::string RowTitle(const std::string& name);  // any thread
bool RowStands(std::span<const uint8_t> id);
bool Shows();
coop::file_skins::Answer Ask(const std::string& name);
// The content modules' answers.
coop::content_fetch::Checked Check(const Id& id, const uint8_t* bytes, size_t len);  // a worker or the store's thread
coop::content_fetch::Landed Land(const Id& id, void* product);
void Told(coop::content_fetch::Told what, const Id& id, const char* rule);
bool Holds(const Id& id);
// [dev]
bool StandingRow(Id& id, bool& held);
coop::net::RefusalTally& Tally();  // the module's tally of what is only counted; game thread
std::string DeniedRule();
std::string RefusedRule();
bool RefusedAsAdult();
}  // namespace guest

}  // namespace coop::server_skins::detail
