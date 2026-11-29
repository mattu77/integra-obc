# --- obcserver: the command ports 6100 / 6999 / 6998 (specs/output/protocol-6100.md,
# specs/native/split/gui-channel.md) ---
# Framing, sockets on an I/O thread, round-robin dispatch on the control
# thread through a CommandExecutor. Qt Core + Network only: no rendering, no
# scene model (the executor gives the commands their meaning).
add_library(obcserver STATIC
    Framing.cpp         Framing.h
    CommandServer.cpp   CommandServer.h
    BinaryServer.cpp    BinaryServer.h
    ShmServer.cpp       ShmServer.h
)
target_include_directories(obcserver PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcserver PUBLIC Qt6::Core Qt6::Network)
target_compile_options(obcserver PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
