#include "mppch.h"
#include "Melaphyre/Scripting/Lua/Bindings/LuaBindings.h"

#include "Melaphyre/Renderer/RenderSettings.h"
#include "Melaphyre/Renderer/Renderer.h"
#include "Melaphyre/Renderer/SceneRenderer.h"
#include "Melaphyre/Scripting/Lua/LuaApiBinder.h"

// Graphics: the process-wide rendering quality settings (Renderer::GetRenderSettings) and the statistics of
// the last frame drawn for the game (Docs/Design/Instancing.md §6). The settings need no graphics device, so
// headless runs can set them.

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

		void SetField(lua_State* L, const char* name, lua_Integer value)
		{
			lua_pushinteger(L, value);
			lua_setfield(L, -2, name);
		}

		sol::stack_count GetStats(sol::this_state state)
		{
			const SceneRendererStats& stats = Renderer::GetGameStats();
			lua_createtable(state, 0, 8);
			SetField(state, "drawCalls", static_cast<lua_Integer>(stats.DrawCalls));
			SetField(state, "shadowDrawCalls", static_cast<lua_Integer>(stats.ShadowDrawCalls));
			SetField(state, "batches", static_cast<lua_Integer>(stats.Batches));
			SetField(state, "instances", static_cast<lua_Integer>(stats.Instances));
			SetField(state, "triangles", static_cast<lua_Integer>(std::min<uint64_t>(stats.Triangles, static_cast<uint64_t>(INT64_MAX))));
			SetField(state, "renderables", static_cast<lua_Integer>(stats.Scene.Renderables));
			SetField(state, "visible", static_cast<lua_Integer>(stats.Scene.Visible));
			lua_pushboolean(state, stats.Instancing ? 1 : 0);
			lua_setfield(state, -2, "instancing");
			return sol::stack_count(1);
		}

	}

	void RegisterGraphicsBindings(LuaApiBinder& binder)
	{
		binder.Namespace("Graphics", "Rendering quality settings of every view (like Unity's QualitySettings) and the statistics of the game's last frame. The settings are not reset when the scene changes.")
			.Property("instancing", "boolean", "Draws objects that share a mesh, a material and pipeline state together (instanced draws; the default). Off draws every object separately: the same image, for comparing frame times.", &GetInstancing, &SetInstancing)
			.Property("stats", "GraphicsStats", "The statistics of the last frame drawn for the game (the window, or the editor's Game view), as a new table; zeros before the first frame and without graphics.", &GetStats);

		binder.GetRegistry().AddType("GraphicsStats", LuaApiTypeKind::Table, "What one frame drew (Graphics.stats).");
		binder.RecordMember("GraphicsStats", "drawCalls", LuaApiKind::Field, {}, "integer", "Draw calls outside the shadow maps: meshes, sprites, canvases, particles and overlays.", true);
		binder.RecordMember("GraphicsStats", "shadowDrawCalls", LuaApiKind::Field, {}, "integer", "Draw calls of the shadow maps.", true);
		binder.RecordMember("GraphicsStats", "batches", LuaApiKind::Field, {}, "integer", "Mesh draw calls of every pass (each draws one or more instances).", true);
		binder.RecordMember("GraphicsStats", "instances", LuaApiKind::Field, {}, "integer", "Mesh instances those draws drew: the mesh draw calls the frame would take without instancing.", true);
		binder.RecordMember("GraphicsStats", "triangles", LuaApiKind::Field, {}, "integer", "Triangles of every mesh instance in every pass.", true);
		binder.RecordMember("GraphicsStats", "renderables", LuaApiKind::Field, {}, "integer", "Submeshes of the active mesh renderers.", true);
		binder.RecordMember("GraphicsStats", "visible", LuaApiKind::Field, {}, "integer", "Of those, the ones inside the camera's view.", true);
		binder.RecordMember("GraphicsStats", "instancing", LuaApiKind::Field, {}, "boolean", "Whether the frame was drawn with instancing.", true);
	}

}
