// coop/radio_songs/radio_songs.cpp -- see coop/radio_songs/radio_songs.h: the registration and the lifecycle.
//
// The file work runs on the printer models' worker (coop/printer_model/model_worker), whose results that module's lane hands
// back to the game thread each tick of a running session.

#include "coop/radio_songs/radio_songs.h"

#include "radio_songs_detail.h"

#include "coop/content_fetch/content_fetch.h"
#include "coop/content_policy/content_lanes.h"
#include "coop/content_policy/host_list.h"
#include "coop/content_policy/host_offer.h"
#include "coop/content_policy/policy.h"
#include "coop/net/session.h"
#include "ue_wrap/devices/asset_folder_scope.h"
#include "ue_wrap/engine/world_identity.h"
#include "ue_wrap/world/media_device.h"
#include "ue_wrap/world/world_singleton.h"

#include <climits>

namespace coop::radio_songs {
namespace {

namespace CF = coop::content_fetch;
namespace CP = coop::content_policy;

bool g_worldListening = false;  // game thread: taken on the first ticks, not at boot

// A guest's rows go with its world: a join sends them again. A host's songs stand.
void OnWorldReplaced() noexcept { detail::guest::WorldReplaced(); }

void OnPolicyChange(CP::Kind kind) {
    if (kind == CP::Kind::Music) detail::guest::OnPolicyChange();
}

// ---- the kind's lane (coop/content_policy/content_lanes) ----

void LaneTick(coop::net::Session& session) {
    if (!g_worldListening) g_worldListening = ue_wrap::world_identity::AddWorldChangeListener(&OnWorldReplaced);
    if (session.role() == coop::net::Role::Host) detail::host::Tick(session);
    else detail::guest::Tick(session);
    detail::guest::Tally().Flush(coop::net::RefusalTally::Clock::now());
}

// The session ended, on either side.
void LaneSessionEnd() {
    detail::host::Clear();
    detail::guest::Clear();
    detail::guest::Tally().Clear();
}

// RadioSongRow as it arrived, judged here before any use.
void LaneRow(coop::net::ReliableKind, int senderSlot, bool isClient, const void* payload, size_t len) {
    Row row;
    if (!AcceptRow(isClient, senderSlot, payload, len, row)) {
        detail::guest::Tally().Note(static_cast<uint8_t>(senderSlot >= 0 && senderSlot <= UINT8_MAX ? senderSlot : 0),
                                    "a radio song's row the wrong way, of the wrong length or out of bounds",
                                    coop::net::RefusalTally::Clock::now());
        return;
    }
    detail::guest::OnRow(row);
}

}  // namespace

std::filesystem::path detail::RadioFolder() {
    std::wstring folder;
    void* const gamemode = ue_wrap::world_singleton::Gamemode();
    if (!gamemode || !ue_wrap::asset_folder_scope::Ask(gamemode, folder) || folder.empty()) return {};
    return std::filesystem::path(folder) / L"radio";
}

void Install() {
    CF::KindRow row;
    row.number = detail::kKind;
    row.largest = kSongMaxBytes;
    row.ownBound = detail::kDownloadBound;
    row.check = &detail::guest::Check;
    row.land = &detail::guest::Land;
    row.told = &detail::guest::Told;
    row.sizeOf = &detail::host::SizeOf;
    row.bytesOf = &detail::host::BytesOf;
    row.holds = &detail::guest::Holds;
    row.readyOf = &detail::host::ReadyOf;
    CF::Register(row);
    CP::host_offer::RegisterHostOffer(CP::Kind::Music, &detail::host::HasOffer);
    CP::host_list::Register(CP::Kind::Music, &detail::host::AllAnnounced);
    CP::OnChange(&OnPolicyChange);
    CP::content_lanes::Lane lane;
    lane.tick = &LaneTick;
    lane.sendJoin = &detail::host::SendJoin;
    lane.onSessionEnd = &LaneSessionEnd;
    lane.onLastPeerLeft = &detail::host::OnLastPeerLeft;  // bytes read for a guest go; the songs stay named
    lane.rowKind = coop::net::ReliableKind::RadioSongRow;
    lane.onRow = &LaneRow;
    CP::content_lanes::Register(CP::Kind::Music, lane);
    ue_wrap::media_device::SetLender({&detail::guest::Find, &detail::guest::TrackOf});
    detail::guest::Sweep();
}

void Ask(uint64_t track) { detail::guest::Ask(track); }
bool OnItsWay(uint64_t track) { return detail::guest::OnItsWay(track); }

}  // namespace coop::radio_songs
