# Engine shaders, compiled by mp_add_shader_library() (cmake/MelaphyreShaders.cmake). Source paths are
# relative to this directory. One mp_shader() call = one stage and entry point with its permutations.

mp_shader(ImGui SOURCE ImGui/ImGui.hlsl STAGE VS ENTRY MainVS)
mp_shader(ImGui SOURCE ImGui/ImGui.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_IMGUI_SRGB_TARGET=1")

mp_shader(MipDownsample SOURCE Mip/Downsample.hlsl STAGE VS ENTRY MainVS)
mp_shader(MipDownsample SOURCE Mip/Downsample.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_MIP_ARRAY=1")

# Scene renderer (Docs/Design/SceneRenderer.md §8.2).
mp_shader(Fullscreen SOURCE Common/Fullscreen.hlsl STAGE VS ENTRY MainVS)

mp_shader(ShadowDepth SOURCE Scene/ShadowDepth.hlsl STAGE VS ENTRY MainVS PERMUTATIONS DEFAULT "MP_ALPHA_MASK=1")
mp_shader(ShadowDepth SOURCE Scene/ShadowDepth.hlsl STAGE PS ENTRY MainPS PERMUTATIONS "MP_ALPHA_MASK=1")
mp_shader(Prepass SOURCE Scene/Prepass.hlsl STAGE VS ENTRY MainVS PERMUTATIONS DEFAULT "MP_ALPHA_MASK=1")
mp_shader(Prepass SOURCE Scene/Prepass.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_ALPHA_MASK=1" "MP_WRITE_PICK_ID=1" "MP_ALPHA_MASK=1|MP_WRITE_PICK_ID=1")
mp_shader(ForwardPBR SOURCE Scene/ForwardPBR.hlsl STAGE VS ENTRY MainVS)
# Lit (default) and unlit shading (Docs/Design/Materials.md §3.1); user surface shaders compile the same
# permutations with MP_CUSTOM_SURFACE=1 at import time (Renderer/ShaderCompiler).
mp_shader(ForwardPBR SOURCE Scene/ForwardPBR.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_ALPHA_MODE=1" "MP_ALPHA_MODE=2" "MP_DIFFUSE_BURLEY=1" "MP_ALPHA_MODE=1|MP_DIFFUSE_BURLEY=1" "MP_ALPHA_MODE=2|MP_DIFFUSE_BURLEY=1"
	"MP_SHADING_MODEL=1" "MP_ALPHA_MODE=1|MP_SHADING_MODEL=1" "MP_ALPHA_MODE=2|MP_SHADING_MODEL=1")
mp_shader(Skybox SOURCE Scene/Skybox.hlsl STAGE VS ENTRY MainVS)
mp_shader(Skybox SOURCE Scene/Skybox.hlsl STAGE PS ENTRY MainPS)
mp_shader(Skinning SOURCE Scene/Skinning.hlsl STAGE CS ENTRY CSMain)

mp_shader(GTAOPrefilterDepth SOURCE AO/GTAOPrefilterDepth.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_FIRST_MIP=1")
mp_shader(GTAOMain SOURCE AO/GTAOMain.hlsl STAGE PS ENTRY MainPS)
mp_shader(GTAODenoise SOURCE AO/GTAOFilter.hlsl STAGE PS ENTRY DenoisePS)
mp_shader(GTAOUpsample SOURCE AO/GTAOFilter.hlsl STAGE PS ENTRY UpsamplePS)

mp_shader(LuminanceHistogram SOURCE Post/LuminanceHistogram.hlsl STAGE CS ENTRY CSMain)
mp_shader(ExposureAdapt SOURCE Post/ExposureAdapt.hlsl STAGE CS ENTRY CSMain)
mp_shader(BloomDownsample SOURCE Post/BloomDownsample.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_FIRST_PASS=1")
mp_shader(BloomUpsample SOURCE Post/BloomUpsample.hlsl STAGE PS ENTRY MainPS)
mp_shader(Composite SOURCE Post/Composite.hlsl STAGE PS ENTRY MainPS PERMUTATIONS "MP_TONEMAPPER=0" "MP_TONEMAPPER=1" "MP_TONEMAPPER=2" "MP_TONEMAPPER=3" "MP_TONEMAPPER=4")
mp_shader(FXAA SOURCE Post/FXAA.hlsl STAGE PS ENTRY MainPS)
mp_shader(Blit SOURCE Post/Blit.hlsl STAGE PS ENTRY MainPS)

mp_shader(OverlayMesh SOURCE Overlay/OverlayMesh.hlsl STAGE VS ENTRY MainVS)
mp_shader(SelectionMask SOURCE Overlay/OverlayMesh.hlsl STAGE PS ENTRY MaskPS)
mp_shader(Wireframe SOURCE Overlay/OverlayMesh.hlsl STAGE PS ENTRY WireframePS)
mp_shader(OverlayPick SOURCE Overlay/OverlayMesh.hlsl STAGE VS ENTRY PickVS)
mp_shader(OverlayPick SOURCE Overlay/OverlayMesh.hlsl STAGE PS ENTRY PickPS)
mp_shader(Outline SOURCE Overlay/Outline.hlsl STAGE PS ENTRY MainPS)
mp_shader(Grid SOURCE Overlay/Grid.hlsl STAGE VS ENTRY MainVS)
mp_shader(Grid SOURCE Overlay/Grid.hlsl STAGE PS ENTRY MainPS)
mp_shader(Lines SOURCE Overlay/Lines.hlsl STAGE VS ENTRY MainVS)
mp_shader(Lines SOURCE Overlay/Lines.hlsl STAGE PS ENTRY MainPS)
mp_shader(Text SOURCE Overlay/Text.hlsl STAGE VS ENTRY MainVS PERMUTATIONS DEFAULT "MP_WORLD_SPACE=1")
mp_shader(Text SOURCE Overlay/Text.hlsl STAGE PS ENTRY MainPS)
mp_shader(Icon SOURCE Overlay/Icon.hlsl STAGE VS ENTRY MainVS)
mp_shader(Icon SOURCE Overlay/Icon.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_WRITE_PICK_ID=1")

mp_shader(BRDFLut SOURCE IBL/BRDFLut.hlsl STAGE PS ENTRY MainPS)
mp_shader(EquirectToCube SOURCE IBL/EquirectToCube.hlsl STAGE PS ENTRY MainPS)
mp_shader(PrefilterEnvironment SOURCE IBL/PrefilterEnvironment.hlsl STAGE PS ENTRY MainPS)
mp_shader(SHProject SOURCE IBL/SHProject.hlsl STAGE CS ENTRY CSProject)
mp_shader(SHReduce SOURCE IBL/SHProject.hlsl STAGE CS ENTRY CSReduce)

# 2D: world sprites and UI quads (Docs/Design/UI.md §9).
mp_shader(Sprite SOURCE 2D/Sprite.hlsl STAGE VS ENTRY MainVS)
mp_shader(Sprite SOURCE 2D/Sprite.hlsl STAGE PS ENTRY MainPS)
mp_shader(UI SOURCE 2D/UI.hlsl STAGE VS ENTRY MainVS)
mp_shader(UI SOURCE 2D/UI.hlsl STAGE PS ENTRY MainPS)

# Particles: instanced billboards in the transparent stage (Docs/Design/Particles.md §6).
mp_shader(Particles SOURCE Particles/Particles.hlsl STAGE VS ENTRY MainVS)
mp_shader(Particles SOURCE Particles/Particles.hlsl STAGE PS ENTRY MainPS)
