include_directories(${CMAKE_CURRENT_SOURCE_DIR}
                    ${CMAKE_CURRENT_BINARY_DIR}
)

set(core_SRCS
    abstractplugin.cpp
    actionmanager.cpp
    collectionmodel.cpp
    databasemanager.cpp
    m3u.cpp
    metadata.cpp
    player.cpp
    playlist.cpp
    pluginsmanager.cpp
    settings.cpp
    supportedformats.cpp
    utils.cpp
)

set(core_HDRS
    abstractplugin.h
    actionmanager.h
    collectionmodel.h
    databasemanager.h
    m3u.h
    metadata.h
    player.h
    playlist.h
    pluginsmanager.h
    settings.h
    supportedformats.h
    ${CMAKE_CURRENT_BINARY_DIR}/tepsonic-core-export.h
    utils.h
)

add_library(tepsonic_core SHARED
            ${core_SRCS}
)

set_target_properties(tepsonic_core
    PROPERTIES VERSION ${TEPSONIC_VERSION}
    SOVERSION ${TEPSONIC_VERSION_MAJOR}
)

target_include_directories(tepsonic_core PRIVATE ${TAGLIB_INCLUDES})

target_link_libraries(tepsonic_core
                      Qt6::Core
                      Qt6::Gui
                      Qt6::Sql
                      Qt6::Widgets
                      Qt6::Concurrent
                      Phonon::phonon4qt6
                      ${TAGLIB_LIBRARIES}
)

generate_export_header(tepsonic_core EXPORT_FILE_NAME ${CMAKE_CURRENT_BINARY_DIR}/tepsonic-core-export.h)

install(TARGETS tepsonic_core
        EXPORT TepSonicLibraryTargets
        ${INSTALL_TARGETS_DEFAULT_ARGS}
)

install(FILES ${core_HDRS}
        DESTINATION ${INCLUDE_INSTALL_DIR}/tepsonic/core/
)

configure_file(${CMAKE_CURRENT_SOURCE_DIR}/TepSonicConfig.cmake.in
               ${CMAKE_CURRENT_BINARY_DIR}/TepSonicConfig.cmake @ONLY
)

macro_write_basic_cmake_version_file(${CMAKE_CURRENT_BINARY_DIR}/TepSonicConfigVersion.cmake
                                     ${TEPSONIC_VERSION_MAJOR} ${TEPSONIC_VERSION_MINOR} ${TEPSONIC_VERSION_PATCH}
)

install(FILES ${CMAKE_CURRENT_BINARY_DIR}/TepSonicConfig.cmake
              ${CMAKE_CURRENT_BINARY_DIR}/TepSonicConfigVersion.cmake
        DESTINATION ${LIB_INSTALL_DIR}/cmake/TepSonic
)

install(EXPORT TepSonicLibraryTargets
        DESTINATION ${LIB_INSTALL_DIR}/cmake/TepSonic
        FILE TepSonicCoreTargetsWithPrefix.cmake
)