find_package(Qt6 REQUIRED COMPONENTS Xml Network)

add_definitions(-DQT_PLUGIN -DQT_SHARED)

include_directories(
    ${CMAKE_SOURCE_DIR}/core
    ${CMAKE_BINARY_DIR}/core
    ${CMAKE_CURRENT_SOURCE_DIR}
)

set(lyricsplugin_HDRS
    src/lyrics.h
    src/lyricsscrollarea.h
)

set(lyricsplugin_SRCS
    src/lyrics.cpp
    src/lyricsscrollarea.cpp
)

tepsonic_add_plugin(tepsonic_lyricsplugin
                    ${lyricsplugin_SRCS}
                    ${lyricsplugin_QMOC_SRCS}
)

target_link_libraries(tepsonic_lyricsplugin
                      tepsonic_core
                      Qt6::Core
                      Qt6::Network
                      Qt6::Xml
)

install(TARGETS tepsonic_lyricsplugin
        DESTINATION ${LIB_INSTALL_DIR}/qt6/plugins/tepsonic/
)