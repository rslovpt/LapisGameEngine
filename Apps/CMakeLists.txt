# Lapis executables.

# LapisPlayer: the runtime that plays a project (and the exe packaged games use).
add_executable(LapisPlayer Player/Main.cpp)
target_link_libraries(LapisPlayer PRIVATE LapisEngine)
lapis_set_warnings(LapisPlayer)
if(WIN32)
    # Windowed app (no console); keep a standard main(). Use --console for logs.
    set_target_properties(LapisPlayer PROPERTIES WIN32_EXECUTABLE ON)
    if(MSVC)
        target_link_options(LapisPlayer PRIVATE /ENTRY:mainCRTStartup)
    else()
        target_link_options(LapisPlayer PRIVATE -mwindows)
    endif()
endif()

# LapisPackager: validates a project and exports a standalone game folder.
add_executable(LapisPackager Packager/Main.cpp)
target_link_libraries(LapisPackager PRIVATE LapisEngine)
lapis_set_warnings(LapisPackager)
add_dependencies(LapisPackager LapisPlayer)

# LapisDiagnostics: unit tests + GPU/render checks on the target machine.
add_executable(LapisDiagnostics Diagnostics/Main.cpp $<TARGET_OBJECTS:LapisTestCases>)
target_link_libraries(LapisDiagnostics PRIVATE LapisEngine)
target_include_directories(LapisDiagnostics PRIVATE ${CMAKE_SOURCE_DIR}/Tests)
lapis_set_warnings(LapisDiagnostics)

# LapisEditor: the editor (menu bar, templates, play-in-editor, export).
file(GLOB LAPIS_EDITOR_SOURCES CONFIGURE_DEPENDS Editor/*.cpp Editor/*.h)
add_executable(LapisEditor ${LAPIS_EDITOR_SOURCES})
target_link_libraries(LapisEditor PRIVATE LapisEngine)
if(WIN32)
    target_link_libraries(LapisEditor PRIVATE comdlg32 shell32 ole32)
endif()
lapis_set_warnings(LapisEditor)
add_dependencies(LapisEditor LapisPlayer)
if(WIN32)
    set_target_properties(LapisEditor PROPERTIES WIN32_EXECUTABLE ON)
    if(MSVC)
        target_link_options(LapisEditor PRIVATE /ENTRY:mainCRTStartup)
    else()
        target_link_options(LapisEditor PRIVATE -mwindows)
    endif()
    foreach(t LapisPlayer LapisPackager LapisDiagnostics LapisEditor)
        target_link_libraries(${t} PRIVATE shell32)
    endforeach()
endif()
