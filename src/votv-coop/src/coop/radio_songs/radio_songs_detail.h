// coop/radio_songs/radio_songs_detail.h (the src tree, private) -- what the module's files share: radio_songs (the
// registration and the lifecycle), radio_songs_host (the songs given out) and radio_songs_guest (the rows that stand and
// the files received). Nothing outside coop/radio_songs includes it.

#pragma once

#include "coop/content_fetch/fetch_types.h"
#include "coop/content_policy/content_kind.h"
#include "coop/net/refusal_tally.h"
#include "coop/radio_songs/song_row.h"
#include "ue_wrap/world/media_device.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

namespace coop::net {
class Session;
}  // namespace coop::net

namespace coop::radio_songs::detail {

inline constexpr uint8_t kKind = static_cast<uint8_t>(coop::content_policy::Kind::Music);
// The songs of one folder that are named, in the order of their names: the book of named files holds 1024 over all kinds.
inline constexpr size_t kSongsMax = 256;
// What a guest downloads of songs in one connection, apart from what the other kinds may (content_fetch, ownBound).
inline constexpr uint64_t kDownloadBound = 1ull << 30;

// This player's radio folder, "" when the game does not say. Game thread, in a world.
std::filesystem::path RadioFolder();

namespace host {
void Tick(coop::net::Session& session);
void SendJoin(int slot);
void OnLastPeerLeft();
void Clear();
uint32_t SizeOf(const Id& id);
coop::content_fetch::Ready ReadyOf(const Id& id);
coop::net::bulk::BytesPtr BytesOf(const Id& id);
bool HasOffer();
bool AllAnnounced();
}  // namespace host

namespace guest {
void Tick(coop::net::Session& session);
void OnRow(const Row& row);
void OnPolicyChange();
void WorldReplaced();
void Clear();
void Ask(uint64_t track);
bool OnItsWay(uint64_t track);
// What dead processes left of the songs goes. Boot.
void Sweep();
// The radios' wrapper's two questions (ue_wrap/world/media_device, Lender).
bool Find(uint64_t track, ue_wrap::media_device::Lent& out);
uint64_t TrackOf(const std::wstring& link);
// The content modules' answers.
coop::content_fetch::Checked Check(const Id& id, const uint8_t* bytes, size_t len);  // a worker or the store's thread
coop::content_fetch::Landed Land(const Id& id, void* product);
void Told(coop::content_fetch::Told what, const Id& id, const char* rule);
bool Holds(const Id& id);
coop::net::RefusalTally& Tally();
}  // namespace guest

}  // namespace coop::radio_songs::detail
