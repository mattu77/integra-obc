# Third-party dependencies.
#
# Qt Advanced Docking System (LGPL-2.1), pinned to a released tag.
# Set OBC_ADS_SOURCE_DIR to a local checkout to build offline.
include(FetchContent)

set(OBC_ADS_TAG "v5.1.1" CACHE STRING "Qt-Advanced-Docking-System release tag")
set(OBC_ADS_SOURCE_DIR "" CACHE PATH "Use a local Qt-Advanced-Docking-System checkout instead of fetching")

set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_STATIC ON CACHE BOOL "" FORCE)
set(QT_VERSION_MAJOR 6 CACHE STRING "" FORCE)

if(OBC_ADS_SOURCE_DIR)
    FetchContent_Declare(qtads SOURCE_DIR "${OBC_ADS_SOURCE_DIR}")
else()
    FetchContent_Declare(qtads
        GIT_REPOSITORY https://github.com/githubuser0xFFFF/Qt-Advanced-Docking-System.git
        GIT_TAG        ${OBC_ADS_TAG}
        GIT_SHALLOW    TRUE
        EXCLUDE_FROM_ALL
        SYSTEM)
endif()
FetchContent_MakeAvailable(qtads)

# The ADS target name depends on the Qt major version and on static/shared.
if(TARGET qtadvanceddocking-qt6)
    set(OBC_ADS_TARGET qtadvanceddocking-qt6)
elseif(TARGET qt6advanceddocking)
    set(OBC_ADS_TARGET qt6advanceddocking)
elseif(TARGET qtadvanceddocking)
    set(OBC_ADS_TARGET qtadvanceddocking)
else()
    message(FATAL_ERROR "Qt-Advanced-Docking-System target not found")
endif()
message(STATUS "Using ADS target ${OBC_ADS_TARGET} (${OBC_ADS_TAG})")
