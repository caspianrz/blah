if(TARGET noon_glm)
    return()
endif()

include(FetchContent)
FetchContent_Declare(glm
    URL https://codeload.github.com/g-truc/glm/tar.gz/refs/tags/1.0.3
    URL_HASH SHA256=6775e47231a446fd086d660ecc18bcd076531cfedd912fbd66e576b118607001
)

function(noon_fetch_glm)
    set(GLM_BUILD_LIBRARY OFF)
    set(GLM_BUILD_TESTS OFF)
    set(GLM_BUILD_INSTALL OFF)
    FetchContent_MakeAvailable(glm)
endfunction()
noon_fetch_glm()

add_library(noon_glm INTERFACE)
target_link_libraries(noon_glm INTERFACE glm::glm-header-only)
target_compile_definitions(noon_glm INTERFACE GLM_FORCE_PURE GLM_FORCE_EXPLICIT_CTOR)
