# cmake -DCLOSURE=<file written by obc_write_link_closure> "-DFORBIDDEN=a;b;c" [-DNAME=<target>] -P CheckLinks.cmake
# Fails when the closure names any forbidden target (SA24).
file(STRINGS "${CLOSURE}" linked)
set(bad "")
foreach(f IN LISTS FORBIDDEN)
    if(f IN_LIST linked)
        list(APPEND bad ${f})
    endif()
endforeach()
if(bad)
    message(FATAL_ERROR "${NAME} links forbidden libraries (SA24): ${bad}")
endif()
list(JOIN linked " " all)
message(STATUS "${NAME} links only: ${all}")
