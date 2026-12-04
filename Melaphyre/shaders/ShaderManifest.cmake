# Engine shaders, compiled by mp_add_shader_library() (cmake/MelaphyreShaders.cmake). Source paths are
# relative to this directory. One mp_shader() call = one stage and entry point with its permutations.

mp_shader(ImGui SOURCE ImGui/ImGui.hlsl STAGE VS ENTRY MainVS)
mp_shader(ImGui SOURCE ImGui/ImGui.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_IMGUI_SRGB_TARGET=1")

mp_shader(MipDownsample SOURCE Mip/Downsample.hlsl STAGE VS ENTRY MainVS)
mp_shader(MipDownsample SOURCE Mip/Downsample.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_MIP_ARRAY=1")
