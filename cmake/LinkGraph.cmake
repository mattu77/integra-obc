# The link-rule check of the editor/renderer split (specs/native/split/
# migration.md SM§1, acceptance SA24): obc_write_link_closure(<target> <file>)
# walks a target's LINK_LIBRARIES recursively (every library that ends up in
# the link, private dependencies of static libraries included) and writes the
# target names it reaches, one per line. cmake/CheckLinks.cmake checks such a
# file against a forbidden list; the build (target obc_check_editor_links) and
# ctest (obc_editor_links) run it.
function(_obc_link_walk target visitedVar)
    set(visited ${${visitedVar}})
    foreach(prop LINK_LIBRARIES INTERFACE_LINK_LIBRARIES)
        get_target_property(type ${target} TYPE)
        if(prop STREQUAL "LINK_LIBRARIES" AND type STREQUAL "INTERFACE_LIBRARY")
            continue()
        endif()
        get_target_property(libs ${target} ${prop})
        if(NOT libs)
            continue()
        endif()
        foreach(lib IN LISTS libs)
            # $<LINK_ONLY:x> (private deps of static libraries) and plain names; other genexes are skipped.
            string(REGEX REPLACE "^\\$<LINK_ONLY:(.*)>$" "\\1" lib "${lib}")
            if(lib MATCHES "^\\$<" OR lib MATCHES "^::@")
                continue()
            endif()
            if(TARGET ${lib})
                get_target_property(aliased ${lib} ALIASED_TARGET)
                if(aliased)
                    set(lib ${aliased})
                endif()
                if(NOT lib IN_LIST visited)
                    list(APPEND visited ${lib})
                    _obc_link_walk(${lib} visited)
                endif()
            endif()
        endforeach()
    endforeach()
    set(${visitedVar} ${visited} PARENT_SCOPE)
endfunction()

function(obc_write_link_closure target file)
    set(visited "")
    _obc_link_walk(${target} visited)
    list(SORT visited)
    list(JOIN visited "\n" text)
    file(WRITE ${file} "${text}\n")
endfunction()

# SA24: what obc-editor must never link (SM§1), plus the in-process harness and the
# renderer-side view and plugin host (no rendering code in the editor but presenting).
set(OBC_EDITOR_FORBIDDEN_LINKS
    obcnative obcnativetesting obcnativeview obcscript obcrender obcviewservice obcprogram obcoutput obcserver
    obcpluginhost obcrendererapp obcconsole Qt6::ShaderTools Qt6ShaderTools)
