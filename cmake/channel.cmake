# Which update channel a build is for, and which features it has.
#
# Dualscreen is published on two channels (see docs/building.md): Nightly, a
# build of every push, and Release, a build made when one is asked for. A
# build carries its channel in itself, so the updater knows what it is, and a
# Release build leaves out every feature not ready for it yet.
#
# The channel comes from DUALSCREEN_CHANNEL -- -D or the environment, as CI
# sets it -- and is "nightly" when nothing says: a build made by hand has
# everything in it.
#
# A feature held back from Release is a build option declared with
# dualscreen_feature(<NAME> <description> nightly): on in a Nightly build, off
# in a Release one. Once it is ready, change "nightly" to "release" and it is
# in both. The option is DUALSCREEN_<NAME>; code tests it through whatever
# definition the option sets on the targets (Web Play's is DS_WEB_PLAY).
# switch/Makefile and wup/build-apps.sh read the same DUALSCREEN_CHANNEL, for
# a feature of theirs.

include_guard(GLOBAL)

if(NOT DEFINED DUALSCREEN_CHANNEL)
    if(DEFINED ENV{DUALSCREEN_CHANNEL} AND NOT "$ENV{DUALSCREEN_CHANNEL}" STREQUAL "")
        set(DUALSCREEN_CHANNEL "$ENV{DUALSCREEN_CHANNEL}")
    else()
        set(DUALSCREEN_CHANNEL nightly)
    endif()
endif()
if(NOT DUALSCREEN_CHANNEL STREQUAL "nightly" AND NOT DUALSCREEN_CHANNEL STREQUAL "release")
    message(FATAL_ERROR "DUALSCREEN_CHANNEL is \"${DUALSCREEN_CHANNEL}\", not nightly or release")
endif()
message(STATUS "update channel: ${DUALSCREEN_CHANNEL}")

# `channel` is the first channel the feature is in: nightly, or release once
# it is ready for everyone.
function(dualscreen_feature name description channel)
    if(NOT channel STREQUAL "nightly" AND NOT channel STREQUAL "release")
        message(FATAL_ERROR "dualscreen_feature(${name}): \"${channel}\" is not nightly or release")
    endif()
    if(DUALSCREEN_CHANNEL STREQUAL "release" AND channel STREQUAL "nightly")
        # Forced, so a build folder once configured for Nightly cannot carry
        # the feature into a Release build.
        set(DUALSCREEN_${name} OFF CACHE BOOL "${description} (Nightly only)" FORCE)
        message(STATUS "${name}: held back from Release")
    else()
        option(DUALSCREEN_${name} "${description}" ON)
    endif()
endfunction()
