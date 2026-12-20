# --- obcconsole: the renderer console (specs/native/split/console.md SC) ---------------
# Rings, store, sinks, trace, snapshots and the crash handler (Console.*), the
# console commands and completion (ConsoleCommands.*), the colour tables
# (Theme.*) and the Qt Widgets window (ConsoleWindow.*).
add_library(obcconsole STATIC
    Console.cpp         Console.h
    Theme.cpp           Theme.h
    ConsoleCommands.cpp ConsoleCommands.h
    ConsoleWindow.cpp   ConsoleWindow.h
)
target_include_directories(obcconsole PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcconsole PUBLIC obchelp Qt6::Core Qt6::Gui Qt6::Widgets)
target_compile_options(obcconsole PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
