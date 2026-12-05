if(TARGET blah_glm)
    return()
endif()

include(FetchContent)
FetchContent_Declare(glm
    URL https://codeload.github.com/g-truc/glm/tar.gz/refs/tags/1.0.1
    URL_HASH SHA256=9f3174561fd26904b23f0db5e560971cbf9b3cbda0b280f04d5c379d03bf234c
)

function(blah_fetch_glm)
    # GLM 1.0.1 predates CMP0077. Keep its options local to this dependency.
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(GLM_BUILD_LIBRARY OFF)
    set(GLM_BUILD_TESTS OFF)
    set(GLM_BUILD_INSTALL OFF)
    FetchContent_MakeAvailable(glm)
endfunction()
blah_fetch_glm()

add_library(blah_glm INTERFACE)
target_link_libraries(blah_glm INTERFACE glm::glm-header-only)
target_compile_definitions(blah_glm INTERFACE GLM_FORCE_PURE GLM_FORCE_EXPLICIT_CTOR)
