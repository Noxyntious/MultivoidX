# Radios and TVs

A placed radio or TV, and the ATV's radio, play the host's track on every peer. The identity, birth and drop of the props
themselves are on [props.md](props.md).

## How it works

A placed radio or TV (`coop/world/media_device_sync`) plays through each peer's own media player and picks its own
next track, so the host's state stands: a client's copy is moved to its track, time and play state, and a client with
the device's interface open sends what its player changed. A track crosses as a hash of its catalog link and opens only
from the peer's own catalog. A TV also carries its channel, volume, brightness and squeeze, and its track waits for its
cord. The ATV's radio is one of them, a child actor named by the ATV's key (`atv:<key>`). Run on two peers
(`harness/autotest/autotest_media.cpp`, the `media_device_drill` row: radio, tv, atv and join).

`[V]` Run on two peers (the same row's `missing` arm). An edit naming a track the host cannot open is answered to that
client alone with the host's own state, marked by the payload's `refused` field: the client's copy goes back, to the host's
track or to none, and its player reads "The host does not have that track." A copy closes what it plays when the host's
device has no track, or one this peer cannot open. A copy silent for the second reason says why to a player within 12 m
who lacks the track. On a silent copy a change of the mode names the host's track and play state, so the host's device
keeps playing what it played.

`[?]` Built, not yet run. A marked state that answers no edit of this client is taken as a state and says nothing. An edit
that does not stand (its track has not opened on the host within about six seconds, or another client's edit came after it)
is answered with the host's state unmarked, and no line. The silent copy's line is also said with the device's window open,
and its other reason is that Custom Content is off in this game; it is said once while the copy stays silent, and again
after the copy has played or when the reason changes. A silent TV's channel and picture are changed as its mode is.

`[?]` A TV set to a security camera shows it on every peer, and a player who joins is told it. The camera crosses as the
key the camera lane has for it ([laptop-cameras.md](laptop-cameras.md)), and each peer binds its own camera of that key
by the interface's own two calls, once: again only when the host's camera or this TV's own binding changes. A key that
names no camera here leaves the screen as it is, the rest of the TV's state is applied, and the camera is tried again at
the next poll. A player's change that is not of the screen carries the camera this player last asked for while the answer
is awaited, and the host's after that. A bound camera that has no key is sent as the camera last sent for that TV. The
host moves its screen for a player's change only when the camera in it is not the one it last sent, so a change of the
volume neither puts out a camera that has no key nor brings back an earlier one; a player whose pick the host cannot show
is sent the host's state. A camera picked while the TV is opening a track is asked of the host too.

### The host's songs on a guest's radio

`[?]` The host names the `.mp3` files that lie in the `radio` folder of its game's assets (`coop/radio_songs`), each by its
SHA-256, its track and its name, and names them again when the folder changes, which it looks at every ten seconds. A
guest whose own folder holds the same file plays that one. Any other song is downloaded as custom content is, under the
guest's own choice for it, as the kind "Radio songs": the song a radio is to play first, the others one at a time while
nothing else is moving, up to 128 MB of them. A song is checked to be an MP3, written under its hash in the mod's own
folder and opened from there; the player's own `radio` folder is never written, and the radio's list shows only the
player's own songs. Where the guest has another song of the same name, the host's is played. While a song is on its way
the copy is silent and says nothing, and then joins at the host's time.

`[?]` Under Wine and Proton the system's MP3 decoder crashed the game whenever a song was started anywhere but at its
beginning, which is what a guest's radio does, and then played from the wrong place. `ue_wrap/core/wine_mp3_decoder`
repairs both in the running game: a missing output buffer is given one, and the sound is stamped with the time it was
asked for. On Windows it does nothing.

## Wire messages

| Kind | Direction | Carries |
|---|---|---|
| `MediaDeviceState` | the host to all; a client to the host | a placed radio's or TV's track hash, time, play state and mode, a TV's channel, picture and the key of the camera on its screen (empty for none); what a client's interface changed; `refused`, set by the host alone on its answer to a refused edit |
| `RadioSongRow` | the host to all, and to a joiner | a song of the host's radio folder: its SHA-256, its track hash, its length and its name, or that it is gone |

## Known limits

| Limit | Evidence |
|---|---|
| A TV plays only on a peer whose own catalog holds the track and whose Custom Content rule is on, and is silent elsewhere; a radio too, but for the host's songs | `[V]` `coop/world/media_device_sync`: a track is a hash, so no peer can make another open an address |
| A song over 16 MB, one past the first 256 by name, one in a folder below `radio` and a web address of `online.txt` are not given to guests | `[?]` `coop/radio_songs`, `kSongMaxBytes`, `kSongsMax` |
| A guest downloads at most 1 GB of songs in one connection | `[?]` `coop/radio_songs`, `kDownloadBound` |
| Only the host's songs are given out: a guest cannot put a song of its own on for the others | `[?]` `coop/radio_songs` |
| Under Wine a 22 kHz mono MP3 stops after its first moment, with the repair or without | `[?]` Wine's own player |
| The game binds a TV to a camera by its name, so a peer with two cameras of one name may show the other one; the mod's log says it | `[?]` `coop/world/media_device_sync`, `MoveScreen` |
| A camera draws into one picture: a TV set to the camera the laptop shows takes the picture from the laptop until the next pick there, as in the game, now also when another player sets the TV | `[?]` the game's own `bindCamera` and `setCam` |
| A camera that never gets a key, picked on the host's TV, shows there alone: the other players' TV keeps the camera before it | `[?]` `coop/world/media_device_sync`, `PollHost` |
| A player who puts camera after camera on a TV, more than eight at once or four a second, comes back to the camera the host's TV shows | `[?]` `coop/world/media_device_sync`, `kCameraBudget` |
| A file track is matched by its file name under `radio/` or `tv/`, not by its content: two different files of one name count as one track | `[V]` `ue_wrap/world/media_device`, `TrackId` |

## Code map

| Concept | Files |
|---|---|
| a placed radio or TV | `coop/world/media_device_sync`, `ue_wrap/world/media_device` |
| the host's songs for a guest's radio | `coop/radio_songs` |
| Wine's MP3 decoder repaired | `ue_wrap/core/wine_mp3_decoder` |

The red arm of the camera on a TV is the row `tv_camera_off`, the host's; the drill `laptop_camera_drill`
([laptop-cameras.md](laptop-cameras.md)) runs it `[?]`.
