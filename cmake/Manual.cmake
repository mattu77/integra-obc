# The user manual (docs/manual): HTML pages made by pandoc at build time, for the programs'
# help viewer (src/help) and OBC Database's /manual/ pages.
#
#   OBC_BUILD_MANUAL  AUTO (default): build the manual when pandoc is found; ON: pandoc is
#                     required (the release packaging sets it); OFF: no manual.
#   OBC_MANUAL_PDF    a PDF made by tools/manual/build-pdf.sh, installed next to the pages as
#                     integra-obc-manual.pdf (optional; the PDF is not part of the build).
#
# Output: <build>/manual/ (index.html, one page per chapter of chapters.txt, manual.css,
# chapters.txt, images/). Installed into share/obc/manual with the component obc-renderer,
# which every package installs (with the README and the licence).
set(OBC_BUILD_MANUAL AUTO CACHE STRING "Build the HTML user manual with pandoc: AUTO, ON or OFF")
set_property(CACHE OBC_BUILD_MANUAL PROPERTY STRINGS AUTO ON OFF)
set(OBC_MANUAL_PDF "" CACHE FILEPATH "A PDF manual (tools/manual/build-pdf.sh) to install with the HTML manual")

set(OBC_MANUAL_BUILT OFF)
string(TOUPPER "${OBC_BUILD_MANUAL}" _obc_manual_mode)
if(NOT _obc_manual_mode STREQUAL "OFF")
    find_program(OBC_PANDOC pandoc)
    if(OBC_PANDOC)
        set(OBC_MANUAL_BUILT ON)
    elseif(_obc_manual_mode STREQUAL "ON")
        message(FATAL_ERROR "OBC_BUILD_MANUAL is ON but pandoc was not found (install pandoc, or set OBC_PANDOC)")
    else()
        message(STATUS "Manual: pandoc not found, the HTML manual is not built (OBC_BUILD_MANUAL=AUTO)")
    endif()
endif()

set(OBC_MANUAL_SOURCE_DIR ${PROJECT_SOURCE_DIR}/docs/manual)
set(OBC_MANUAL_BUILD_DIR ${CMAKE_BINARY_DIR}/manual)

if(OBC_MANUAL_BUILT)
    set(_src ${OBC_MANUAL_SOURCE_DIR})
    set(_out ${OBC_MANUAL_BUILD_DIR})
    set(_tools ${PROJECT_SOURCE_DIR}/tools/manual)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_src}/chapters.txt)
    file(STRINGS ${_src}/chapters.txt _lines)
    set(_chapters "")
    foreach(_l IN LISTS _lines)
        string(STRIP "${_l}" _l)
        if(_l STREQUAL "" OR _l MATCHES "^#")
            continue()
        endif()
        list(APPEND _chapters ${_l})
    endforeach()
    set(_mds "")
    set(_html_names "")
    foreach(_c IN LISTS _chapters)
        list(APPEND _mds ${_src}/${_c})
        string(REGEX REPLACE "\\.md$" ".html" _h ${_c})
        list(APPEND _html_names ${_h})
    endforeach()
    # The chapter list of the pages (read by src/help/ManualIndex).
    list(JOIN _html_names "\n" _list_text)
    file(MAKE_DIRECTORY ${_out} ${_out}/images)
    file(CONFIGURE OUTPUT ${_out}/chapters.txt CONTENT "${_list_text}\n")

    execute_process(COMMAND ${OBC_PANDOC} --version OUTPUT_VARIABLE _pv ERROR_QUIET)
    string(REGEX MATCH "[0-9]+\\.[0-9.]+" _pv "${_pv}")
    message(STATUS "Manual: HTML with pandoc ${_pv} (${OBC_PANDOC}) into ${OBC_MANUAL_BUILD_DIR}")

    set(_deps ${_mds} ${_src}/chapters.txt ${_src}/index.md ${_tools}/manual.lua ${_tools}/template.html)
    set(_common --from=markdown --to=html5 --standalone --template=${_tools}/template.html
                --lua-filter=${_tools}/manual.lua -M manual-dir=${_src} -M version=${PROJECT_VERSION}
                --resource-path=${_src} --wrap=preserve)
    set(_outputs ${_out}/index.html ${_out}/manual.css)
    add_custom_command(OUTPUT ${_out}/index.html
        COMMAND ${OBC_PANDOC} ${_src}/index.md ${_common} -M manual-mode=index -o ${_out}/index.html
        DEPENDS ${_deps}
        COMMENT "Manual: contents"
        VERBATIM)
    set(_i 0)
    foreach(_c IN LISTS _chapters)
        string(REGEX REPLACE "\\.md$" ".html" _h ${_c})
        add_custom_command(OUTPUT ${_out}/${_h}
            COMMAND ${OBC_PANDOC} ${_src}/${_c} ${_common} -M manual-mode=html --number-sections --number-offset=${_i}
                    -o ${_out}/${_h}
            DEPENDS ${_deps}
            COMMENT "Manual: ${_h}"
            VERBATIM)
        list(APPEND _outputs ${_out}/${_h})
        math(EXPR _i "${_i} + 1")
    endforeach()
    add_custom_command(OUTPUT ${_out}/manual.css
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_tools}/manual.css ${_out}/manual.css
        DEPENDS ${_tools}/manual.css VERBATIM)
    file(GLOB _images CONFIGURE_DEPENDS ${_src}/images/*.png ${_src}/images/*.svg ${_src}/images/*.jpg)
    set(_image_outputs "")
    foreach(_img IN LISTS _images)
        get_filename_component(_n ${_img} NAME)
        add_custom_command(OUTPUT ${_out}/images/${_n}
            COMMAND ${CMAKE_COMMAND} -E copy_if_different ${_img} ${_out}/images/${_n}
            DEPENDS ${_img} VERBATIM)
        list(APPEND _image_outputs ${_out}/images/${_n})
    endforeach()
    add_custom_target(obc_manual ALL DEPENDS ${_outputs} ${_image_outputs})

    list(TRANSFORM _html_names PREPEND ${_out}/ OUTPUT_VARIABLE _html_files)
    install(FILES ${_out}/index.html ${_out}/manual.css ${_out}/chapters.txt ${_html_files}
            DESTINATION share/obc/manual COMPONENT obc-renderer)
    if(_image_outputs)
        install(FILES ${_image_outputs} DESTINATION share/obc/manual/images COMPONENT obc-renderer)
    endif()
endif()

if(OBC_MANUAL_PDF)
    if(NOT EXISTS "${OBC_MANUAL_PDF}")
        message(FATAL_ERROR "OBC_MANUAL_PDF: ${OBC_MANUAL_PDF} does not exist")
    endif()
    install(FILES ${OBC_MANUAL_PDF} DESTINATION share/obc/manual RENAME integra-obc-manual.pdf COMPONENT obc-renderer)
endif()
