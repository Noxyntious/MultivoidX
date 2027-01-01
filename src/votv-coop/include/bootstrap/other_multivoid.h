// bootstrap/other_multivoid.h -- another Multivoid in the same mods folder, settled before this one starts.
//
// Switched on, the two cannot run in one game: the player is told which one it is, and the one button closes the game.
// Switched off, it may still hold his key, his settings and his guests' items: he is offered a copy of them, once, at the
// first start of MultivoidX. Both are asked on the loader's call with nothing of ours running, no folder settled and no key
// made, so the answer holds from this very start.

#pragma once

namespace bootstrap::other_multivoid {

// False when this mod must not start. Blocks while the player reads; does not return when the game is closed.
bool MayStart();

}  // namespace bootstrap::other_multivoid
