# obchost.exe: Win32 helper run under Wine (Linux only).
# Built with the mingw-w64 cross compiler as a custom target; skipped if absent.
if(NOT (UNIX AND NOT APPLE))
    return()
endif()

find_program(OBC_MINGW_CC NAMES x86_64-w64-mingw32-gcc)
if(NOT OBC_MINGW_CC)
    message(STATUS "x86_64-w64-mingw32-gcc not found: obchost.exe will not be built "
                   "(the app then needs OBC_OBCHOST pointing to a prebuilt obchost.exe)")
    return()
endif()

set(_out "${CMAKE_BINARY_DIR}/obchost.exe")
add_custom_command(
    OUTPUT "${_out}"
    COMMAND "${OBC_MINGW_CC}" -O2 -Wall -static-libgcc
            -o "${_out}" "${CMAKE_CURRENT_SOURCE_DIR}/obchost.c" -luser32 -lgdi32
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/obchost.c"
    COMMENT "Building obchost.exe with ${OBC_MINGW_CC}"
    VERBATIM)
add_custom_target(obchost ALL DEPENDS "${_out}")
install(PROGRAMS "${_out}" DESTINATION libexec/obc-editor COMPONENT obc-editor)
message(STATUS "obchost.exe will be built with ${OBC_MINGW_CC}")
