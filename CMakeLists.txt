cmake_minimum_required(VERSION 3.21)
project(o5m LANGUAGES C CXX)

# ---------------------------------------------------------------------------
# LSP Supply
# ---------------------------------------------------------------------------
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ---------------------------------------------------------------------------
# C++ Standard
# ---------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ---------------------------------------------------------------------------
# glm configuration — MUST apply to every TU in the tree (core + apps).
# GLM_FORCE_DEPTH_ZERO_TO_ONE changes glm::perspective's depth range to
# Vulkan's [0, 1]; defining it only in core/ would give apps/ TUs a silently
# different glm configuration (ODR divergence). Kept global on purpose.
# ---------------------------------------------------------------------------
add_compile_definitions(GLM_FORCE_DEPTH_ZERO_TO_ONE)

# ---------------------------------------------------------------------------
# Vendored Third-Party Dependencies
# ---------------------------------------------------------------------------
add_subdirectory(third_party)

include(FetchContent)
set(TINYGLTF_HEADER_ONLY ON CACHE BOOL "" FORCE)
set(TINYGLTF_BUILD_LOADER_EXAMPLE OFF CACHE BOOL "" FORCE)
set(TINYGLTF_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(tinygltf
    GIT_REPOSITORY https://github.com/syoyo/tinygltf.git
    GIT_TAG v2.9.4
)
FetchContent_MakeAvailable(tinygltf)

# ---------------------------------------------------------------------------
# System / Package Dependencies
# ---------------------------------------------------------------------------
# Vulkan 与 shaderc 由 core/CMakeLists.txt 自行查找（本引擎单 Vulkan 后端，
# 不存在"可选后端"开关；旧的 O5M_VULKAN option 是死代码，已删除）。

# GLFW3 — window and input management (Phase 2 实时帧循环依赖).
#   vcpkg: ./vcpkg install glfw3
#   Homebrew (macOS): brew install glfw
#   apt (Linux): sudo apt install libglfw3-dev
find_package(glfw3 QUIET)
if(NOT glfw3_FOUND)
    # Some distributions package GLFW as "glfw" (lowercase).
    find_package(glfw QUIET)
endif()
if(NOT glfw3_FOUND AND NOT glfw_FOUND)
    message(FATAL_ERROR
        "GLFW3 not found.\n"
        "Install via vcpkg:  ./vcpkg install glfw3\n"
        "Or via system package manager (brew install glfw / apt install libglfw3-dev)"
    )
endif()

# ---------------------------------------------------------------------------
# Core Library
# ---------------------------------------------------------------------------
# Added AFTER dependency discovery (Vulkan/glfw3/shaderc) so that the
# imported targets they create (Vulkan::Vulkan, shaderc::shaderc_combined)
# are visible to the RHI backends defined in core/.
add_subdirectory(core)

# ---------------------------------------------------------------------------
# Playground（Phase 5 起的主程序：基于应用层的示例 / 实验应用）
# ---------------------------------------------------------------------------
add_executable(o5m_playground apps/playground/main.cpp)
target_link_libraries(o5m_playground PRIVATE o5m_core)
target_compile_definitions(o5m_playground PRIVATE
    O5M_SHADER_DIR="${CMAKE_CURRENT_SOURCE_DIR}/shaders"
    O5M_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")

# ---------------------------------------------------------------------------
# Showcase（产品级渲染样例：CC0 资产、两套大场景、Deferred / Forward+ 对照）
# ---------------------------------------------------------------------------
add_executable(o5m_showcase
    apps/showcase/main.cpp
    apps/showcase/ShowcaseAssets.cpp
    apps/showcase/ShowcaseScenes.cpp)
target_link_libraries(o5m_showcase PRIVATE o5m_core)
target_compile_definitions(o5m_showcase PRIVATE
    O5M_SHADER_DIR="${CMAKE_CURRENT_SOURCE_DIR}/shaders"
    O5M_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")

# ---------------------------------------------------------------------------
# apps/tests：验证程序（rhi_verify / tex_verify / mesh_verify，无窗口）
# 与迁移参照（o5m_viewer / pbr_verify，带窗口）；默认构建、产物仍在 build/ 根
# ---------------------------------------------------------------------------
add_subdirectory(apps/tests)

# ---------------------------------------------------------------------------
# Unit Tests（ctest）
# ---------------------------------------------------------------------------
enable_testing()
add_executable(resmgr_cycle_test test/resmgr_cycle_test.cpp)
target_link_libraries(resmgr_cycle_test PRIVATE o5m_core)
add_test(NAME resmgr_cycle COMMAND resmgr_cycle_test)

add_executable(rendergraph_tests test/rendergraph_tests.cpp)
target_link_libraries(rendergraph_tests PRIVATE o5m_core)
add_test(NAME rendergraph COMMAND rendergraph_tests)

# ECS 验收：O5MWorld 实体身份/槽位回收/延迟销毁/组件生命周期/集中式 dt
add_executable(ecs_tests test/ecs_tests.cpp)
target_link_libraries(ecs_tests PRIVATE o5m_core)
add_test(NAME ecs COMMAND ecs_tests)
