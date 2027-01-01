# votv-coop/sources_radio_songs.cmake -- the songs of the host's radio folder, given to its guests (src/coop/radio_songs/),
# one per line.
#
# sources.cmake includes this and appends VOTVCOOP_RADIO_SONGS_SOURCES to VOTVCOOP_SOURCES.

set(VOTVCOOP_RADIO_SONGS_SOURCES
    src/coop/radio_songs/radio_songs.cpp
    src/coop/radio_songs/radio_songs_guest.cpp
    src/coop/radio_songs/radio_songs_host.cpp
    src/coop/radio_songs/radio_songs_selftest.cpp
    src/coop/radio_songs/song_folder.cpp
    src/coop/radio_songs/song_row.cpp
)
