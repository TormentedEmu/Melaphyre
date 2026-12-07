#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Renderer/RenderSettings.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"

#include <cmath>

// Graphics: the process-wide rendering quality settings (Renderer::GetRenderSettings: instancing, LOD bias
// and the most detailed LOD level) and the statistics of the last frame drawn for the game
// (Docs/Design/Instancing.md §6). The settings need no graphics device, so headless runs can set them.

namespace Melaphyre {

	namespace {

		bool GetInstancing()
		{
			return Renderer::GetRenderSettings().Instancing;
		}

		void SetInstancing(bool instancing)
		{
			RenderSettings settings = Renderer::GetRenderSettings();
			settings.Instancing = instancing;
			Renderer::SetRenderSettings(settings);
		}

		double GetLODBias()
		{
			return Renderer::GetRenderSettings().LODBias;
		}

		void SetLODBias(double bias, sol::this_state state)
		{
			if (!std::isfinite(bias) || bias < RenderSettings::MinLODBias || bias > RenderSettings::MaxLODBias)
				ScriptRaise(state, "Graphics.lodBias must be from {} to {} (got {})", RenderSettings::MinLODBias, RenderSettings::MaxLODBias, bias);
			RenderSettings settings = Renderer::GetRenderSettings();
			settings.LODBias = static_cast<float>(bias);
			Renderer::SetRenderSettings(settings);
		}

		int64_t GetMaximumLODLevel()
		{
			return Renderer::GetRenderSettings().MaximumLODLevel;
		}

		void SetMaximumLODLevel(int64_t level, sol::this_state state)
		{
			if (level < 0 || level >= static_cast<int64_t>(RenderSettings::MaxLODLevels))
				ScriptRaise(state, "Graphics.maximumLODLevel must be from 0 to {} (got {})", RenderSettings::MaxLODLevels - 1, level);
			RenderSettings settings = Renderer::GetRenderSettings();
			settings.MaximumLODLevel = static_cast<uint32_t>(level);
			Renderer::SetRenderSettings(settings);
		}

		void SetField(lua_State* L, const char* name, lua_Integer value)
		{
			lua_pushinteger(L, value);
			lua_setfield(L, -2, name);
		}

		sol::stack_count GetStats(sol::this_state state)
		{
			const SceneRendererStats& stats = Renderer::GetGameStats();
			lua_createtable(state, 0, 10);
			SetField(state, "drawCalls", static_cast<lua_Integer>(stats.DrawCalls));
			SetField(state, "shadowDrawCalls", static_cast<lua_Integer>(stats.ShadowDrawCalls));
			SetField(state, "batches", static_cast<lua_Integer>(stats.Batches));
			SetField(state, "instances", static_cast<lua_Integer>(stats.Instances));
			SetField(state, "triangles", static_cast<lua_Integer>(std::min<uint64_t>(stats.Triangles, static_cast<uint64_t>(INT64_MAX))));
			SetField(state, "renderables", static_cast<lua_Integer>(stats.Scene.Renderables));
			SetField(state, "visible", static_cast<lua_Integer>(stats.Scene.Visible));
			SetField(state, "lodGroups", static_cast<lua_Integer>(stats.Scene.LODGroups));
			SetField(state, "lodHidden", static_cast<lua_Integer>(stats.Scene.LODHidden));
			lua_pushboolean(state, stats.Instancing ? 1 : 0);
			lua_setfield(state, -2, "instancing");
			return sol::stack_count(1);
		}

	}

	void RegisterGraphicsBindings(LuaApiBinder& binder)
	{
		binder.Namespace("Graphics", "Rendering quality settings of every view (like Unity's QualitySettings) and the statistics of the game's last frame. The settings start from the project's Rendering settings and are not reset when the scene changes.")
			.Property("instancing", "boolean", "Draws objects that share a mesh, a material and pipeline state together (instanced draws; the default). Off draws every object separately: the same image, for comparing frame times.", &GetInstancing, &SetInstancing)
			.Property("lodBias", "number", "Multiplies every LOD group's size on screen before its level is chosen: above 1 keeps detailed levels longer, below 1 switches to coarser ones sooner (0.01 to 100, default 1).", &GetLODBias, &SetLODBias)
			.Property("maximumLODLevel", "integer", "The most detailed LOD level drawn: 0 draws every level, 1 never draws LOD 0, and so on (0 to 7; a group with fewer levels uses its last).", &GetMaximumLODLevel, &SetMaximumLODLevel)
			.Property("stats", "GraphicsStats", "The statistics of the last frame drawn for the game (the window, or the editor's Game view), as a new table; zeros before the first frame and without graphics.", &GetStats);

		binder.GetRegistry().AddType("GraphicsStats", LuaApiTypeKind::Table, "What one frame drew (Graphics.stats).");
		binder.RecordMember("GraphicsStats", "drawCalls", LuaApiKind::Field, {}, "integer", "Draw calls outside the shadow maps: meshes, sprites, canvases, particles and overlays.", true);
		binder.RecordMember("GraphicsStats", "shadowDrawCalls", LuaApiKind::Field, {}, "integer", "Draw calls of the shadow maps.", true);
		binder.RecordMember("GraphicsStats", "batches", LuaApiKind::Field, {}, "integer", "Mesh draw calls of every pass (each draws one or more instances).", true);
		binder.RecordMember("GraphicsStats", "instances", LuaApiKind::Field, {}, "integer", "Mesh instances those draws drew: the mesh draw calls the frame would take without instancing.", true);
		binder.RecordMember("GraphicsStats", "triangles", LuaApiKind::Field, {}, "integer", "Triangles of every mesh instance in every pass.", true);
		binder.RecordMember("GraphicsStats", "renderables", LuaApiKind::Field, {}, "integer", "Submeshes of the active mesh renderers that LOD groups did not hide.", true);
		binder.RecordMember("GraphicsStats", "visible", LuaApiKind::Field, {}, "integer", "Of those, the ones inside the camera's view.", true);
		binder.RecordMember("GraphicsStats", "lodGroups", LuaApiKind::Field, {}, "integer", "Active LOD groups.", true);
		binder.RecordMember("GraphicsStats", "lodHidden", LuaApiKind::Field, {}, "integer", "Renderers the LOD groups hid (other levels, culled groups).", true);
		binder.RecordMember("GraphicsStats", "instancing", LuaApiKind::Field, {}, "boolean", "Whether the frame was drawn with instancing.", true);
	}

}
