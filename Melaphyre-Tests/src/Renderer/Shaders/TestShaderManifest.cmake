# Test-only shaders for the GPU tests (Melaphyre-Tests/src/Renderer), compiled and embedded by
# mp_add_shader_library() into GetTestShaderTable(). Paths are relative to this directory.

mp_shader(TestTriangle SOURCE Triangle.hlsl STAGE VS ENTRY MainVS)
mp_shader(TestTriangle SOURCE Triangle.hlsl STAGE PS ENTRY MainPS)

mp_shader(TestTextured SOURCE Textured.hlsl STAGE VS ENTRY MainVS)
mp_shader(TestTextured SOURCE Textured.hlsl STAGE PS ENTRY MainPS)

mp_shader(TestConstantColor SOURCE ConstantColor.hlsl STAGE VS ENTRY MainVS)
mp_shader(TestConstantColor SOURCE ConstantColor.hlsl STAGE PS ENTRY MainPS)

mp_shader(TestFill SOURCE Fill.hlsl STAGE CS ENTRY MainCS)

# Permutation keys are canonical: this one is looked up as "MP_TEST_GREEN=51,MP_TEST_RED=1".
mp_shader(TestPermutation SOURCE Permutation.hlsl STAGE VS ENTRY MainVS)
mp_shader(TestPermutation SOURCE Permutation.hlsl STAGE PS ENTRY MainPS PERMUTATIONS DEFAULT "MP_TEST_RED|MP_TEST_GREEN=51")
