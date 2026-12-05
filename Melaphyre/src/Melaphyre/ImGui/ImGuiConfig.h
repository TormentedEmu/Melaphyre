#pragma once

// Dear ImGui configuration (IMGUI_USER_CONFIG), shared by the vendored imgui and ImGuizmo targets and
// the engine. It is compiled into those vendored targets too, so it must not include engine headers
// (routing IM_ASSERT to MP_CORE_ASSERT would make imgui depend on the engine's logging).
//
// ImTextureID keeps its default (ImU64, invalid = 0): the NVRHI renderer uses it as an opaque key.
// ImDrawIdx keeps 16 bits: the renderer supports ImGuiBackendFlags_RendererHasVtxOffset.

#define IMGUI_DISABLE_OBSOLETE_FUNCTIONS
// ImVec2/ImVec4 arithmetic for every user of imgui.h (imgui_internal.h requires it to be defined before
// imgui.h is first included, so it lives here).
#define IMGUI_DEFINE_MATH_OPERATORS
