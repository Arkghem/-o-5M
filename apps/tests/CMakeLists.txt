# ---------------------------------------------------------------------------
# apps/tests —— 验证程序与迁移参照（apps/ 顶层只留 playground 一个真正的应用）
#
#   rhi_verify / tex_verify / mesh_verify   无窗口的永久回归靶场，退出码即结论
#   o5m_viewer / pbr_verify                 P2–P4 的应用层之前的程序，P5 M3 起只作
#                                            迁移参照（要显示环境；不是回归测试）
#
# 它们只依赖 o5m_core。target 名与历史一致，产物仍放到 build/ 根目录，所以文档里的
# `./build/rhi_verify` 等命令路径不变。
# 日常不想编译它们：cmake -DO5M_BUILD_TEST_APPS=OFF
# ---------------------------------------------------------------------------
option(O5M_BUILD_TEST_APPS "Build the verification programs and migration references under apps/tests" ON)
if(NOT O5M_BUILD_TEST_APPS)
    return()
endif()

# offscreen 验证程序：只依赖 o5m_core（Vulkan/glm 经 PUBLIC 传播），无窗口。

# RHI Verification（离屏回归测试，永久保留）
add_executable(rhi_verify rhi_verify.cpp)

# Texture Verification（Phase 0 验收：TextureResource 修复的靶场）
add_executable(tex_verify tex_verify.cpp)

# Mesh Verification（Phase 0 练习 3 验收：手工 GLB，uint16 索引）
add_executable(mesh_verify mesh_verify.cpp)

foreach(target IN ITEMS rhi_verify tex_verify mesh_verify)
    target_link_libraries(${target} PRIVATE o5m_core)
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
endforeach()

# ---------------------------------------------------------------------------
# 迁移参照（带窗口）：各自手写了应用层现在提供的东西，留作对照直到 P5 收尾
# 后删除。功能对照：o5m_viewer -> o5m_playground 的输入 / 收集期；
# pbr_verify -> O5MDeferredRenderer + O5MIBLBaker 的 pass 与屏障表。
# ---------------------------------------------------------------------------

# Viewer（P2 起的窗口 + 实时帧循环程序）
add_executable(o5m_viewer o5m_viewer.cpp)

# PBR Verification（P4 靶场：baking graph + runtime graph）
add_executable(pbr_verify pbr_verify.cpp)

# Shader 源码在 shaders/ 下按 stage 分目录，运行时 shaderc 编译，无离线步骤。
# 绝对路径编进去，这样程序从任何工作目录启动都能找到它们；同时该路径会作为
# shaderc 的 input_file_name，成为 includer 解析相对 #include 的依据。
foreach(target IN ITEMS o5m_viewer pbr_verify)
    target_link_libraries(${target} PRIVATE o5m_core)
    target_compile_definitions(${target} PRIVATE
        O5M_SHADER_DIR="${CMAKE_SOURCE_DIR}/shaders"
        O5M_ASSET_DIR="${CMAKE_SOURCE_DIR}/assets")
    set_target_properties(${target} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
endforeach()
