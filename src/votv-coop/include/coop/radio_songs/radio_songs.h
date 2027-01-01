// coop/radio_songs/radio_songs.h -- the songs of the host's radio folder, given to its guests, so that a placed radio or an
// ATV's plays on every peer what the host's plays.
//
// The host names each .mp3 of <asset folder>/radio by its SHA-256, its track and its name (RadioSongRow), and hands the
// bytes out through coop/content_fetch as any custom content, under the guest's own choice (coop/content_policy). A guest
// asks for the song a radio is to play, and for the others one at a time while nothing else moves. What it received is
// written under the mod's own folder by its hash, never by a name the host sent, and never into the player's radio folder;
// ue_wrap/world/media_device opens it from there (Lender). coop/world/media_device_sync keeps the time, as for any track.
//
// Game thread.

#pragma once

#include <cstdint>

namespace coop::radio_songs {

// Once, at boot: the kind is registered with the content modules, its lane with coop/content_policy/content_lanes, and the
// radios' wrapper is told who holds the files. What dead processes left of them goes.
void Install();

// The pure parts' checks, at boot. Runs once; true when every check passed.
bool RunSelftest();

// Guest: a radio here is to play `track`. Free to repeat, for any track: nothing is done for one the host did not name, or
// that this peer has.
void Ask(uint64_t track);

// Guest: the host's song of `track` is being fetched or read, so a radio silent for it will play.
bool OnItsWay(uint64_t track);

}  // namespace coop::radio_songs
