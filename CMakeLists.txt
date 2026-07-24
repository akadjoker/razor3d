cmake_minimum_required(VERSION 3.16)
project(coregl LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

# Every demo/game/editor executable lands in one place (<repo root>/bin)
# instead of scattered under build/demos/, build/games/<name>/,
# build/editor/ — easier to find, and still one level deep from the repo
# root so the existing multi-root asset search (fs::Filesystem's
# addFolder(".")/addFolder("..")/... in every demo/game's own main()) keeps
# resolving assets correctly without any changes there.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin)

option(COREGL_BUILD_TESTS "Build coregl tests" ON)
option(COREGL_BUILD_DEMOS "Build coregl demos" ON)
option(COREGL_BUILD_GAMES "Build coregl games" ON)
option(COREGL_BUILD_EDITOR "Build the razor3d editor" ON)

# ── ASan + UBSan: catches exactly the class of bug that bit urbantactics'
# enemy AI this session (MorphAnimator indexing kf.framePos/tags.perFrame
# out of bounds — silent memory corruption, not a clean crash at the fault
# site) far earlier and with a real stack trace at the actual bad access,
# instead of a segfault three frames downstream once the corrupted data
# gets used. Off by default (real cost: slower + more memory, not something
# every build should pay) — opt in with -DCOREGL_SANITIZE=ON. Applied
# globally via add_compile_options/add_link_options so every target
# (core/scene/demos/games/tests) gets it uniformly; must be set before any
# add_subdirectory() call to affect all of them. ──
option(COREGL_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
if(COREGL_SANITIZE)
    if(MSVC)
        message(WARNING "COREGL_SANITIZE: no effect under MSVC — enable /fsanitize=address manually if needed")
    else()
        add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -g)
        add_link_options(-fsanitize=address,undefined)
        message(STATUS "COREGL_SANITIZE: ASan + UBSan enabled")
    endif()
endif()

add_subdirectory(core)
add_subdirectory(scene)

if(COREGL_BUILD_TESTS)
    add_subdirectory(tests)
    add_subdirectory(scene_tests)
endif()

if(COREGL_BUILD_DEMOS)
    add_subdirectory(demos)
endif()

if(COREGL_BUILD_GAMES)
    add_subdirectory(games)
endif()

if(COREGL_BUILD_EDITOR)
    add_subdirectory(editor)
endif()
