# SKT A2: obc/plugin.h and obc/plugin_gpu.h include nothing but <stdint.h> and
# <stddef.h> (and plugin_gpu.h its own plugin.h), and name no Qt, STL or
# platform type.
foreach(h plugin.h plugin_gpu.h)
    file(STRINGS "${INCLUDE}/obc/${h}" lines)
    foreach(l IN LISTS lines)
        if(l MATCHES "^[ \t]*#[ \t]*include[ \t]*([<\"][^>\"]+[>\"])")
            set(inc "${CMAKE_MATCH_1}")
            if(NOT inc MATCHES "^(<stdint.h>|<stddef.h>|\"plugin.h\")$")
                message(FATAL_ERROR "${h} includes ${inc}")
            endif()
        endif()
        # Code only: comments may name other APIs.
        string(REGEX REPLACE "/\\*.*\\*/" "" l "${l}")
        string(REGEX REPLACE "//.*$" "" l "${l}")
        if(l MATCHES "^[ \t]*(\\*|/\\*)")
            continue()
        endif()
        if(l MATCHES "(^|[^A-Za-z_])(Q[A-Z][A-Za-z]+|std::|HWND|HANDLE|GLuint|Vk[A-Z][A-Za-z]+|MTL[A-Z][A-Za-z]+|wchar_t|long double)([^A-Za-z_]|$)")
            message(FATAL_ERROR "${h} names a forbidden type: ${l}")
        endif()
    endforeach()
endforeach()
message(STATUS "header hygiene: ok")
