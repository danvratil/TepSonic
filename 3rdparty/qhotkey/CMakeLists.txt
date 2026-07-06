add_library(qhotkey STATIC
    qhotkey.cpp
)

# QHotkey uses emit; the app defines QT_NO_KEYWORDS globally.
target_compile_options(qhotkey PRIVATE -UQT_NO_KEYWORDS)

target_link_libraries(qhotkey PUBLIC Qt6::Core Qt6::Gui)

if(APPLE)
    find_library(CARBON_LIBRARY Carbon)
    target_sources(qhotkey PRIVATE qhotkey_mac.cpp)
    target_link_libraries(qhotkey PRIVATE ${CARBON_LIBRARY})
elseif(WIN32)
    target_sources(qhotkey PRIVATE qhotkey_win.cpp)
else()
    find_package(X11 REQUIRED)
    target_link_libraries(qhotkey PRIVATE ${X11_LIBRARIES})
    target_include_directories(qhotkey PRIVATE ${X11_INCLUDE_DIR})
    target_sources(qhotkey PRIVATE qhotkey_x11.cpp)
endif()

target_include_directories(qhotkey PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})