// ue_wrap/core/wine_mp3_decoder.h -- under Wine, an MP3 can be started or moved partway through.
//
// The game's radio plays an MP3 through Media Foundation, and Wine's MP3 decoder (mp3dmod.dll) has two faults there, seen
// with Proton Experimental 11.0 at every start at a position. Wine's media session throws away what was decoded before
// the position and asks again with no sample to fill; the decoder writes to it all the same, and the game ends with an
// access violation at address 0. And the decoder counts its time from 0 after each move instead of from its data's, so
// the session throws away as much again and plays from twice the position, or nothing past the middle of the track.
// Under Wine only, four of the decoder's methods are replaced by ours: one given no sample gets a new one, and what
// comes out carries the time of the data that went in.
#pragma once

namespace ue_wrap::wine_mp3_decoder {

// Loads Wine's MP3 decoder and takes the four methods, for the process's life. Once, on the boot thread, past the last
// stand-down; nothing outside Wine, and nothing where the decoder is not the one described above.
void Install();

}  // namespace ue_wrap::wine_mp3_decoder
