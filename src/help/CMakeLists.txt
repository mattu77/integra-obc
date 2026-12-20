# --- The user manual in the programs (docs/manual, cmake/Manual.cmake) -----------------
# obcmanual (Qt Core): where the installed manual is, and the context-help ids the programs
# use (HelpIds), each one an anchor of the generated HTML (tests/tst_manual checks them).
# obchelp (Qt Widgets): the help viewer (contents, search, back / forward), the Help menu
# entries and the F1 key.
add_library(obcmanual STATIC
    ManualLocator.cpp ManualLocator.h
    HelpIds.cpp       HelpIds.h
    ManualIndex.cpp   ManualIndex.h
)
target_include_directories(obcmanual PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcmanual PUBLIC Qt6::Core)
target_compile_options(obcmanual PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)

add_library(obchelp STATIC
    HelpViewer.cpp    HelpViewer.h
    HelpMenu.cpp      HelpMenu.h
)
target_include_directories(obchelp PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obchelp PUBLIC obcmanual Qt6::Widgets)
target_compile_options(obchelp PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
