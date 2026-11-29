# --- obcviewchannel: the view channel shared by obc-renderer and obc-editor ------------
# (specs/native/split/view-transport.md SV§3, §4): the wire format, the Unix
# socket with descriptor passing, the Vulkan sharing helpers and the blit shader.
find_package(Qt6 REQUIRED COMPONENTS Gui GuiPrivate ShaderTools)

add_library(obcviewchannel STATIC
    ViewProtocol.cpp ViewProtocol.h
    ViewSocket.h
    VkShare.cpp      VkShare.h
    Blitter.cpp      Blitter.h
)
if(WIN32)
    # A named pipe and handle duplication in place of the Unix socket (QLocalSocket).
    find_package(Qt6 REQUIRED COMPONENTS Network)
    target_sources(obcviewchannel PRIVATE ViewSocketWin.cpp)
    target_link_libraries(obcviewchannel PUBLIC Qt6::Network ws2_32)
else()
    target_sources(obcviewchannel PRIVATE ViewSocket.cpp)
endif()
target_include_directories(obcviewchannel PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(obcviewchannel PUBLIC Qt6::Core Qt6::Gui PRIVATE Qt6::GuiPrivate)
qt_add_shaders(obcviewchannel "obcviewchannel_shaders"
    PREFIX "/obcviewchannel"
    GLSL "120,150,300es,330"
    HLSL 50
    MSL 12
    FILES
        shaders/blit.vert
        shaders/blit.frag
)
target_compile_options(obcviewchannel PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
