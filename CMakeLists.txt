cmake_minimum_required(VERSION 3.20)
project(RocollyFoxyEngine VERSION 1.2.0 LANGUAGES CXX)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

find_package(PkgConfig REQUIRED)
pkg_check_modules(X11 REQUIRED IMPORTED_TARGET x11)
pkg_check_modules(XI REQUIRED IMPORTED_TARGET xi)
pkg_check_modules(OPENAL REQUIRED IMPORTED_TARGET openal)
pkg_check_modules(VULKAN REQUIRED IMPORTED_TARGET vulkan)
pkg_check_modules(GLM REQUIRED IMPORTED_TARGET glm)
pkg_check_modules(STB REQUIRED IMPORTED_TARGET stb)

find_program(SLANGC_EXECUTABLE slangc REQUIRED)

set(RFE_SHADER_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/shaders CACHE INTERNAL "RFE Slang module directory")
set(RFE_INSTALL_SHADERDIR "${CMAKE_INSTALL_DATADIR}/rfe/shaders")
set(RFE_INSTALL_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/RFE")

# Reusable CMake helper for any game using RFE to compile .slang -> SPIR-V
function(rfe_compile_slang_shaders TARGET_NAME OUT_DIR)
    set(SPV_LIST "")
    foreach(SLANG_FILE ${ARGN})
        get_filename_component(SHADER_NAME "${SLANG_FILE}" NAME_WE)
        set(OUT_VERT "${OUT_DIR}/${SHADER_NAME}_vert.spv")
        set(OUT_FRAG "${OUT_DIR}/${SHADER_NAME}_frag.spv")
        add_custom_command(
            OUTPUT "${OUT_VERT}" "${OUT_FRAG}"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${OUT_DIR}"
            COMMAND "${SLANGC_EXECUTABLE}" "${SLANG_FILE}" -I "${RFE_SHADER_INCLUDE_DIR}" -target spirv -entry vertMain -o "${OUT_VERT}"
            COMMAND "${SLANGC_EXECUTABLE}" "${SLANG_FILE}" -target spirv -I "${RFE_SHADER_INCLUDE_DIR}" -entry fragMain -o "${OUT_FRAG}"
            DEPENDS "${SLANG_FILE}" "${RFE_SHADER_INCLUDE_DIR}/rfe_raymarch.slang" "${RFE_SHADER_INCLUDE_DIR}/rfe_clouds.slang" "${RFE_SHADER_INCLUDE_DIR}/rfe_universe.slang" "${RFE_SHADER_INCLUDE_DIR}/rfe_weather.slang" "${RFE_SHADER_INCLUDE_DIR}/rfe_snow.slang" "${RFE_SHADER_INCLUDE_DIR}/rfe_atmosphere.slang" "${RFE_SHADER_INCLUDE_DIR}/rfe_ibl.slang" "${RFE_SHADER_INCLUDE_DIR}/rfe_aa.slang"
            COMMENT "[RFE Slang] ${SHADER_NAME}.slang -> SPIR-V"
            VERBATIM
        )
        list(APPEND SPV_LIST "${OUT_VERT}" "${OUT_FRAG}")
    endforeach()
    add_custom_target(${TARGET_NAME} ALL DEPENDS ${SPV_LIST})
endfunction()

add_library(rfe_engine STATIC
    src/Logger.cpp
    src/Window.cpp
    src/VulkanContext.cpp
    src/Terrain.cpp
    src/TextureCodec.cpp
    src/AssetStreamer.cpp
    src/MaterialTextures.cpp
    src/Mesh.cpp
    src/CelestialSystem.cpp
    src/WeatherSystem.cpp
    src/AudioEngine.cpp
    src/HudRenderer.cpp
    src/Physics.cpp
    src/ModelLoader.cpp
    src/Scene.cpp
    src/ShaderHotReloader.cpp
    src/Plugin.cpp
    src/DebugUI.cpp
    src/Gamepad.cpp
    src/Config.cpp
    src/ClimberSystem.cpp
    src/RescueHelicopter.cpp
    src/WildlifeSystem.cpp
    src/HimalayaAtlas.cpp
)
add_library(rfe::engine ALIAS rfe_engine)
add_library(RFE::rfe_engine ALIAS rfe_engine)

target_compile_features(rfe_engine PUBLIC cxx_std_20)

target_include_directories(rfe_engine PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

target_compile_definitions(rfe_engine PUBLIC
    GLM_FORCE_RADIANS
    GLM_FORCE_DEPTH_ZERO_TO_ONE
    RFE_VERSION_MAJOR=1
    RFE_VERSION_MINOR=2
    RFE_VERSION_PATCH=0
    RFE_SLANGC_PATH="${SLANGC_EXECUTABLE}"
    $<BUILD_INTERFACE:RFE_ENGINE_SHADER_DIR="${RFE_SHADER_INCLUDE_DIR}">
    $<INSTALL_INTERFACE:RFE_ENGINE_SHADER_DIR="${CMAKE_INSTALL_FULL_DATADIR}/rfe/shaders">
)

target_link_libraries(rfe_engine PUBLIC
    PkgConfig::X11
    PkgConfig::XI
    PkgConfig::OPENAL
    PkgConfig::VULKAN
    PkgConfig::GLM
    PkgConfig::STB
    pthread
    dl
)

target_compile_options(rfe_engine PRIVATE $<$<NOT:$<CONFIG:Debug>>:-O3> -Wall -Wextra -Wno-unused-parameter)

# ============================================================================
# RFE Beta 0.8.9: CMake find_package(RFE) Install & Export Packaging
# ============================================================================
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RFEConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/RFEConfig.cmake"
    INSTALL_DESTINATION "${RFE_INSTALL_CMAKEDIR}"
    PATH_VARS RFE_INSTALL_SHADERDIR
)

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/RFEConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMinorVersion
)

install(TARGETS rfe_engine
    EXPORT RFETargets
    ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/rfe"
    DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
)

install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/shaders/"
    DESTINATION "${RFE_INSTALL_SHADERDIR}"
    FILES_MATCHING PATTERN "*.slang"
)

install(EXPORT RFETargets
    FILE RFETargets.cmake
    NAMESPACE RFE::
    DESTINATION "${RFE_INSTALL_CMAKEDIR}"
)

install(FILES
    "${CMAKE_CURRENT_BINARY_DIR}/RFEConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/RFEConfigVersion.cmake"
    DESTINATION "${RFE_INSTALL_CMAKEDIR}"
)

# ============================================================================
# RFE Beta 0.9.6: Automated Headless Vulkan GPU Shader Regression & Benchmark Suite
# ============================================================================
option(RFE_BUILD_TESTS "Build RFE automated headless Vulkan GPU shader regression & benchmark suite" ON)
if(RFE_BUILD_TESTS)
    include(CTest)
    set(RFE_PROBE_SPV_DIR "${CMAKE_CURRENT_BINARY_DIR}/test_shaders")
    rfe_compile_slang_shaders(rfe_probe_shaders
        ${RFE_PROBE_SPV_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/rfe_shader_probe.slang
    )
    add_executable(rfe_gpu_test_suite
        tests/gpu_shader_regression.cpp
    )
    add_dependencies(rfe_gpu_test_suite rfe_probe_shaders)
    target_include_directories(rfe_gpu_test_suite PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    target_link_libraries(rfe_gpu_test_suite PRIVATE PkgConfig::VULKAN)
    target_compile_options(rfe_gpu_test_suite PRIVATE $<$<NOT:$<CONFIG:Debug>>:-O3> -Wall -Wextra -Wno-unused-parameter)

    add_test(NAME rfe_gpu_shader_regression
        COMMAND $<TARGET_FILE:rfe_gpu_test_suite>
            --probe-vert ${RFE_PROBE_SPV_DIR}/rfe_shader_probe_vert.spv
            --probe-frag ${RFE_PROBE_SPV_DIR}/rfe_shader_probe_frag.spv
            --bench-frames 120
    )
endif()

# ============================================================================
# RFE Beta 0.9.8: 3 Standalone SDK Examples (hello_triangle, hello_terrain, hello_audio3d)
# ============================================================================
option(RFE_BUILD_EXAMPLES "Build standalone RFE SDK examples (hello_triangle, hello_terrain, hello_audio3d)" ON)
if(RFE_BUILD_EXAMPLES)
    set(RFE_EX_TRI_DIR "${CMAKE_CURRENT_BINARY_DIR}/examples/hello_triangle")
    rfe_compile_slang_shaders(rfe_ex_triangle_shaders
        ${RFE_EX_TRI_DIR}/shaders
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/hello_triangle/triangle.slang
    )
    add_executable(hello_triangle examples/hello_triangle/hello_triangle.cpp)
    add_dependencies(hello_triangle rfe_ex_triangle_shaders)
    target_link_libraries(hello_triangle PRIVATE rfe_engine)
    set_target_properties(hello_triangle PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${RFE_EX_TRI_DIR}")

    set(RFE_EX_TER_DIR "${CMAKE_CURRENT_BINARY_DIR}/examples/hello_terrain")
    rfe_compile_slang_shaders(rfe_ex_terrain_shaders
        ${RFE_EX_TER_DIR}/shaders
        ${CMAKE_CURRENT_SOURCE_DIR}/examples/hello_terrain/simple_terrain.slang
    )
    add_executable(hello_terrain examples/hello_terrain/hello_terrain.cpp)
    add_dependencies(hello_terrain rfe_ex_terrain_shaders)
    target_link_libraries(hello_terrain PRIVATE rfe_engine)
    set_target_properties(hello_terrain PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${RFE_EX_TER_DIR}")

    set(RFE_EX_AUD_DIR "${CMAKE_CURRENT_BINARY_DIR}/examples/hello_audio3d")
    add_executable(hello_audio3d examples/hello_audio3d/hello_audio3d.cpp)
    target_link_libraries(hello_audio3d PRIVATE rfe_engine)
    set_target_properties(hello_audio3d PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${RFE_EX_AUD_DIR}")

    if(RFE_BUILD_TESTS)
        add_test(NAME rfe_example_hello_audio3d
            COMMAND $<TARGET_FILE:hello_audio3d> --duration 0.4
        )
    endif()
endif()
