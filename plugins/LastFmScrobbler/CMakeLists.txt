find_package(Qt6 REQUIRED COMPONENTS Xml Network)

add_definitions(-DQT_PLUGIN -DQT_SHARED)

include_directories(
    ${CMAKE_SOURCE_DIR}/core
    ${CMAKE_BINARY_DIR}/core
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
)

set(lastfmscrobbler_SRCS
    src/lastfm.cpp
    src/lastfmscrobblerplugin.cpp
    src/auth.cpp
    src/cache.cpp
    src/scrobbler.cpp
    src/track.cpp
    ui/lastfmscrobblerconfig.ui
)

tepsonic_add_plugin(tepsonic_lastfmscrobbler
                    ${lastfmscrobbler_SRCS}
                    ${lastfmscrobbler_QMOC_SRCS}
)

set_target_properties(tepsonic_lastfmscrobbler PROPERTIES
    AUTOUIC ON
    AUTOUIC_SEARCH_PATHS "${CMAKE_CURRENT_SOURCE_DIR}/ui"
)

target_link_libraries(tepsonic_lastfmscrobbler
                      tepsonic_core
                      Qt6::Core
                      Qt6::Gui
                      Qt6::Network
                      Qt6::Xml
)

set(lastfmscrobbler_TSS cs)
tepsonic_add_translations(tepsonic_lastfmscrobbler ${lastfmscrobbler_TSS})

install(TARGETS tepsonic_lastfmscrobbler
        DESTINATION ${LIB_INSTALL_DIR}/qt6/plugins/tepsonic/
)