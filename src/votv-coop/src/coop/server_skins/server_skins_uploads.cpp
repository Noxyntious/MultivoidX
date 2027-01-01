// coop/server_skins/server_skins_uploads.cpp -- the host's side of its guests' skin files (see
// coop/server_skins/server_skins.h): what each guest offers, the file asked of it once, and the files held to give out.
//
// A file comes as a stream of a type of its own (kTypeGuestSkin), admitted only from the guest that was asked for it, of
// the id and size it offered. It is hashed and judged on the worker by the check a downloaded skin meets, and an adult one
// is refused. The bytes are held in memory while a guest in the session offers that id, and nothing is written.

#include "server_skins_detail.h"

#include "coop/content_policy/host_offer.h"
#include "coop/content_policy/policy.h"
#include "coop/net/bulk/bulk_types.h"
#include "coop/net/net_clock.h"
#include "coop/net/session.h"
#include "coop/net/sha256.h"
#include "coop/player/roster_ledger.h"
#include "coop/skin_file/skin_file.h"
#include "ue_wrap/core/log.h"

#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <utility>

namespace coop::server_skins::detail::uploads {
namespace {

namespace B  = coop::net::bulk;
namespace CF = coop::content_fetch;
namespace CP = coop::content_policy;
namespace N  = coop::net;
namespace SF = coop::skin_file;

constexpr uint64_t kAskEveryMs = 5'000;      // between two asks of one guest
constexpr uint64_t kBeginWithinMs = 30'000;  // an ask whose stream has not begun by then is out no more
constexpr int      kTries = 5;               // asks for one offer that brought no file

// What a slot's guest offers.
struct Offer {
    bool on = false;
    Id id{};
    uint32_t bytes = 0;
    bool refused = false;  // not taken: the guest was told
    bool asked = false;    // an ask is out
    int tries = 0;
    uint64_t nextAskMs = 0;
};

// A guest's file, held to give out.
struct Held {
    std::shared_ptr<const SF::Skin> skin;
    B::BytesPtr bytes;
    bool sent = false;  // every guest whose world is up was told
};

// What a stream brought, from the worker to the game thread.
struct Came {
    std::shared_ptr<const SF::Skin> skin;
    B::BytesPtr bytes;
};

// The ask out to a slot, for the net thread, which admits the stream that answers it.
struct Out {
    bool on = false;
    bool begun = false;
    Id id{};
    uint32_t bytes = 0;
    uint64_t sinceMs = 0;
};

coop::roster_ledger::PerSlotState<Offer> g_offers;  // game thread, as all below but g_out
std::unordered_map<Id, Held, CF::IdHash> g_held;
N::Session* g_session = nullptr;
std::mutex g_outMu;
Out g_out[coop::players::kMaxPeers];

void CloseOut(int slot) {
    std::lock_guard<std::mutex> lk(g_outMu);
    g_out[slot] = {};
}

// What a host takes of its guests follows its own "Custom content" choice: none with `off` or `cached`.
bool Takes() {
    const CP::Mode mode = CP::CurrentMode();
    return mode == CP::Mode::Ask || mode == CP::Mode::All;
}

bool Answer(int slot, const Id& id, bool take) {
    N::SkinAnswerPayload p{};
    std::memcpy(p.id, id.data(), id.size());
    p.take = take ? 1 : 0;
    return g_session && g_session->SendReliableToSlot(slot, N::ReliableKind::SkinAnswer, &p, sizeof(p));
}

void Refuse(int slot, Offer& offer, const char* why) {
    offer.refused = true;
    offer.asked = false;
    CloseOut(slot);
    Answer(slot, offer.id, false);
    UE_LOGI("server_skins: the skin file of slot %d is not taken (%s)", slot, why);
}

bool AskedElsewhere(int slot, const Id& id) {
    for (int other = 1; other < coop::players::kMaxPeers; ++other)
        if (other != slot && g_offers[other].asked && g_offers[other].id == id) return true;
    return false;
}

void AskFor(int slot, uint64_t now) {
    Offer& offer = g_offers[slot];
    if (!offer.on || offer.refused || g_held.count(offer.id) || host::Wears(offer.id)) return;
    if (offer.asked) {
        std::lock_guard<std::mutex> lk(g_outMu);
        Out& out = g_out[slot];
        if (out.on && (out.begun || now - out.sinceMs < kBeginWithinMs)) return;
        out = {};
        offer.asked = false;
    }
    if (now < offer.nextAskMs || AskedElsewhere(slot, offer.id) || !g_session->IsSlotWorldReady(slot)) return;
    if (offer.tries >= kTries) {
        Refuse(slot, offer, "it did not come");
        return;
    }
    {
        std::lock_guard<std::mutex> lk(g_outMu);
        g_out[slot] = Out{true, false, offer.id, offer.bytes, now};
    }
    offer.nextAskMs = now + kAskEveryMs;
    if (!Answer(slot, offer.id, true)) {
        CloseOut(slot);
        return;
    }
    offer.asked = true;
    ++offer.tries;
}

bool Offered(const Id& id) {
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot)
        if (g_offers[slot].on && g_offers[slot].id == id) return true;
    return false;
}

bool SendRow(const Id& id, const Held& held) {
    const N::SkinRowPayload p = RowPayload(id, static_cast<uint32_t>(held.bytes->size()), held.skin->title);
    return g_session->SendReliable(N::ReliableKind::SkinRow, &p, sizeof(p));
}

// The stream's id, when its meta is the one form there is.
bool IdOf(const uint8_t (&meta)[B::kMetaBytes], Id& id) {
    for (size_t i = id.size(); i < B::kMetaBytes; ++i)
        if (meta[i] != 0) return false;
    std::memcpy(id.data(), meta, id.size());
    return true;
}

class GuestSkinSink final : public B::Sink {
public:
    B::Reason AdmitBegin(const B::StreamRef& ref) override {
        Id id{};
        if (ref.slot < 1 || ref.slot >= coop::players::kMaxPeers || !IdOf(ref.meta, id)) return B::Reason::SinkRefused;
        std::lock_guard<std::mutex> lk(g_outMu);
        Out& out = g_out[ref.slot];
        if (!out.on || out.begun || out.id != id || out.bytes != ref.totalBytes) return B::Reason::SinkRefused;
        out.begun = true;
        return B::kAdmitted;
    }

    B::Result Validate(const B::StreamRef& ref, const B::Bytes& raw) override {
        Id id{}, digest{};
        if (!IdOf(ref.meta, id) || !N::Sha256(raw.data(), raw.size(), digest.data()) || digest != id) return {};
        CF::Checked checked = guest::Check(id, raw.data(), raw.size());  // an adult file is refused there
        if (!checked.product) return {};
        auto came = std::make_shared<Came>();
        came->skin = std::static_pointer_cast<const SF::Skin>(checked.product);
        came->bytes = std::make_shared<const B::Bytes>(raw);
        return B::Result{true, std::move(came), false};
    }

    bool Apply(const B::StreamRef& ref, B::Result& result) override {
        const auto came = std::static_pointer_cast<Came>(result.data);
        Id id{};
        if (!came || !IdOf(ref.meta, id)) return false;
        Offer& offer = g_offers[ref.slot];
        if (!offer.on || !offer.asked || offer.id != id) return true;  // it was taken off while the file came
        offer.asked = false;
        CloseOut(ref.slot);
        if (g_held.count(id)) return true;
        UE_LOGI("server_skins: the skin file of slot %d is given out, %zu bytes", ref.slot, came->bytes->size());
        g_held[id] = Held{came->skin, came->bytes, false};
        guest::HostPut(id, came->skin);
        CP::host_offer::NotifyHostOfferChanged();
        return true;
    }

    void Aborted(const B::StreamRef& ref, B::Reason why, B::Result*) override {
        Id id{};
        if (ref.slot < 1 || ref.slot >= coop::players::kMaxPeers || !IdOf(ref.meta, id)) return;
        Offer& offer = g_offers[ref.slot];
        if (!offer.on || !offer.asked || offer.id != id) return;
        if (why == B::Reason::SinkRefused || why == B::Reason::Malformed) {
            Refuse(ref.slot, offer, "the check refused it");
            return;
        }
        offer.asked = false;  // the line failed: asked again
        CloseOut(ref.slot);
    }
};

GuestSkinSink g_sink;

}  // namespace

void Install() {
    B::TypeSpec spec;
    spec.type = B::kTypeGuestSkin;
    spec.maxBytes = static_cast<uint32_t>(SF::kMaxBytes);
    spec.maxRawBytes = static_cast<uint32_t>(SF::kMaxBytes);
    spec.directions = B::kClientToHost;
    spec.priority = 2;  // behind what the world needs
    spec.sink = &g_sink;
    if (!B::RegisterType(spec)) UE_LOGE("server_skins: the guests' skin type did not register -- no guest's skin can come");
}

void OnOffer(int slot, const Row& row) {
    if (slot < 1 || slot >= coop::players::kMaxPeers) return;
    Offer& offer = g_offers[slot];
    if (row.gone) {
        if (!offer.on || offer.id != row.id) return;
        const uint64_t next = offer.nextAskMs;  // the pace is the guest's, not the file's
        offer = {};
        offer.nextAskMs = next;
        CloseOut(slot);
        return;
    }
    if (!offer.on || offer.id != row.id) {
        const uint64_t next = offer.nextAskMs;
        offer = Offer{true, row.id, row.bytes, false, false, 0, next};
        CloseOut(slot);
    }
    if (offer.refused) Answer(slot, offer.id, false);
    else if (!Takes()) Refuse(slot, offer, "this host's custom content is off");
}

void Tick(coop::net::Session& session) {
    g_session = &session;
    const uint64_t now = N::NowMs();
    for (int slot = 1; slot < coop::players::kMaxPeers; ++slot) AskFor(slot, now);
    bool gone = false;
    for (auto it = g_held.begin(); it != g_held.end();) {
        if (Offered(it->first)) {
            ++it;
            continue;
        }
        const Id id = it->first;
        it = g_held.erase(it);
        gone = true;
        guest::HostDrop(id);
        if (!host::Wears(id)) host::SendGone(id);
    }
    if (gone) CP::host_offer::NotifyHostOfferChanged();
    for (auto& [id, held] : g_held)
        if (!held.sent) held.sent = !session.AnyWorldReadyPeer() || SendRow(id, held);
}

void SendJoin(int slot) {
    for (auto& [id, held] : g_held) {
        const N::SkinRowPayload p = RowPayload(id, static_cast<uint32_t>(held.bytes->size()), held.skin->title);
        if (!g_session || !g_session->SendReliableToSlot(slot, N::ReliableKind::SkinRow, &p, sizeof(p))) held.sent = false;
    }
}

void Clear() {
    for (int slot = 0; slot < coop::players::kMaxPeers; ++slot) {
        g_offers[slot] = {};
        CloseOut(slot);
    }
    g_held.clear();
}

bool Has(const Id& id) { return g_held.count(id) != 0; }
bool Any() { return !g_held.empty(); }

bool AllSent() {
    for (const auto& [id, held] : g_held)
        if (!held.sent) return false;
    return true;
}

coop::net::bulk::BytesPtr BytesOf(const Id& id) {
    const auto it = g_held.find(id);
    return it == g_held.end() ? B::BytesPtr{} : it->second.bytes;
}

}  // namespace coop::server_skins::detail::uploads
