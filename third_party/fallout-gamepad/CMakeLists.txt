# Vendors the fallout-gamepad library (MPL-2.0 plus one additional term, see its LICENSE) via FetchContent, pinned to a commit.
# Local development: -DFETCHCONTENT_SOURCE_DIR_FALLOUT_GAMEPAD=/path/to/fallout-gamepad
# (see src/gamepad/README.md). Bump the pin in a commit on the dev branch.

set(FGP_BUILD_SDL2 ON CACHE BOOL "" FORCE)
set(FGP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(FGP_BUILD_TOOLS OFF CACHE BOOL "" FORCE)

include(FetchContent)

FetchContent_Declare(fallout_gamepad
    GIT_REPOSITORY "https://github.com/0x537711/fallout-gamepad.git"
    GIT_TAG "48e7a76542e6f1f2110aba6556215a24087c181b"
    GIT_PROGRESS TRUE
    EXCLUDE_FROM_ALL
)

# The library's sdl2 target reuses SDL2_INCLUDE_DIRS / SDL2_LIBRARIES set by the engine.
FetchContent_MakeAvailable(fallout_gamepad)
