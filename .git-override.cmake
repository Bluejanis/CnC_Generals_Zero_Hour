# GitTag stays the upstream release: the update check and the online server compare it
set(GENERALS_GIT_OVERRIDE_TAG "1.5.0")
# Release name for the menus: the newest fork release tag on this commit
set(_fork_git "${GIT_EXECUTABLE}")
if(NOT _fork_git)
    set(_fork_git git)
endif()
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/.git-release-tags")
    # Written by build-linux-flatpak.sh, because the Flatpak build runs in a sandbox
    file(READ "${CMAKE_CURRENT_LIST_DIR}/.git-release-tags" GENERALS_GIT_OVERRIDE_RELEASE_NAME)
else()
    execute_process(COMMAND "${_fork_git}" tag --points-at HEAD --list "*-bluejanis-*" --sort=-v:refname
        WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
        OUTPUT_VARIABLE GENERALS_GIT_OVERRIDE_RELEASE_NAME OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
endif()
string(REGEX REPLACE "\n.*" "" GENERALS_GIT_OVERRIDE_RELEASE_NAME "${GENERALS_GIT_OVERRIDE_RELEASE_NAME}")
if(GENERALS_GIT_OVERRIDE_RELEASE_NAME STREQUAL "")
    set(GENERALS_GIT_OVERRIDE_RELEASE_NAME "1.6.5-bluejanis-dev")
endif()
string(REGEX MATCH "^[0-9.]+" GENERALS_GIT_OVERRIDE_RELEASE_VERSION "${GENERALS_GIT_OVERRIDE_RELEASE_NAME}")
# Empty for builds that are not a release
string(REGEX MATCH "[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9]" GENERALS_GIT_OVERRIDE_RELEASE_DATE "${GENERALS_GIT_OVERRIDE_RELEASE_NAME}")
set(GENERALS_GIT_OVERRIDE_AUTHOR "Bluejanis")
