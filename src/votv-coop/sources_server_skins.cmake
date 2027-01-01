# votv-coop/sources_server_skins.cmake -- the skin files the players wear, given to each other (src/coop/server_skins/) and
# its drill's switches, one per line.
#
# sources.cmake includes this and appends VOTVCOOP_SERVER_SKINS_SOURCES to VOTVCOOP_SOURCES.

set(VOTVCOOP_SERVER_SKINS_SOURCES
    src/coop/dev/server_skin_red.cpp
    src/coop/server_skins/server_skins.cpp
    src/coop/server_skins/server_skins_guest.cpp
    src/coop/server_skins/server_skins_host.cpp
    src/coop/server_skins/server_skins_uploads.cpp
    src/coop/server_skins/skin_row.cpp
    src/coop/server_skins/skin_row_selftest.cpp
)
