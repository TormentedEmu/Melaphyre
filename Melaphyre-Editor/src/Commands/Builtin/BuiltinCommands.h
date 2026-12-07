#pragma once

#include "Commands/CommandContext.h"
#include "Commands/CommandRegistry.h"
#include "Commands/ValueJson.h"
#include "Editor/EditorContext.h"

#include "Melaphyre/Core/Assert.h"

#include <initializer_list>
#include <optional>
#include <string>
#include <utility>

namespace Melaphyre {

	// Registers the schema definitions and every built-in command family.
	void RegisterBuiltinCommands(CommandRegistry& registry);

	namespace BuiltinCommands {

		void RegisterSchemaDefinitions();

		void RegisterEditorCommands(CommandRegistry& registry);
		void RegisterProjectCommands(CommandRegistry& registry);
		void RegisterSceneCommands(CommandRegistry& registry);
		void RegisterEntityCommands(CommandRegistry& registry);
		void RegisterComponentCommands(CommandRegistry& registry);
		void RegisterAssetCommands(CommandRegistry& registry);
		void RegisterAssetPipelineCommands(CommandRegistry& registry);
		void RegisterMaterialCommands(CommandRegistry& registry);
		void RegisterAnimationCommands(CommandRegistry& registry);
		void RegisterParticleCommands(CommandRegistry& registry);
		void RegisterLODCommands(CommandRegistry& registry);
		void RegisterPrefabCommands(CommandRegistry& registry);
		void RegisterPlayCommands(CommandRegistry& registry);
		void RegisterInputCommands(CommandRegistry& registry);
		void RegisterInputActionCommands(CommandRegistry& registry);
		void RegisterJointCommands(CommandRegistry& registry);
		void RegisterAudioMixerCommands(CommandRegistry& registry);
		void RegisterNavigationCommands(CommandRegistry& registry);
		void RegisterLogCommands(CommandRegistry& registry);
		void RegisterLuaCommands(CommandRegistry& registry);
		void RegisterViewCommands(CommandRegistry& registry);
		void RegisterHdriCommands(CommandRegistry& registry);
		void RegisterBuildCommands(CommandRegistry& registry);
		void RegisterEditorUiCommands(CommandRegistry& registry);
		void RegisterUICommands(CommandRegistry& registry);
		void RegisterNetworkCommands(CommandRegistry& registry);
		void RegisterDebugCommands(CommandRegistry& registry);
		void RegisterProfilerCommands(CommandRegistry& registry);

		// A copy of a shared definition as a schema (for result schemas, which must be objects).
		Schema Definition(std::string_view name);

		// Fluent registration: CommandBuilder(registry, "entity.rename", "Rename entity").Summary(...)
		// .Params(...).Result(...).Flags(...).Handler(...). Handler() registers the command.
		class CommandBuilder
		{
		public:
			CommandBuilder(CommandRegistry& registry, std::string name, std::string title)
				: m_Registry(registry)
			{
				m_Specification.Name = std::move(name);
				m_Specification.Title = std::move(title);
			}

			CommandBuilder& Summary(std::string summary)
			{
				m_Specification.Summary = std::move(summary);
				return *this;
			}

			CommandBuilder& Description(std::string description)
			{
				m_Specification.Description = std::move(description);
				return *this;
			}

			CommandBuilder& Params(Schema params)
			{
				m_Specification.Params = std::move(params);
				return *this;
			}

			CommandBuilder& Result(Schema result)
			{
				m_Specification.Result = std::move(result);
				return *this;
			}

			CommandBuilder& Flags(uint32_t flags)
			{
				m_Specification.Flags = flags;
				return *this;
			}

			CommandBuilder& Flags(CommandFlags flag)
			{
				m_Specification.Flags = static_cast<uint32_t>(flag);
				return *this;
			}

			CommandBuilder& PlayMode(PlayModePolicy policy)
			{
				m_Specification.PlayMode = policy;
				return *this;
			}

			CommandBuilder& Errors(std::initializer_list<ErrorCode> errors)
			{
				m_Specification.Errors.assign(errors.begin(), errors.end());
				return *this;
			}

			CommandBuilder& Example(std::string title, Json params)
			{
				m_Specification.Examples.push_back({ std::move(title), std::move(params) });
				return *this;
			}

			void Handler(CommandHandler handler) { m_Registry.Register(std::move(m_Specification), std::move(handler)); }
		private:
			CommandRegistry& m_Registry;
			CommandSpec m_Specification;
		};

		// Adds the component when missing and writes `values` before running systems hear about it
		// (a playing scene's scripts and physics see the final data). Record the entity for undo first.
		std::optional<CommandError> AddComponentWithValues(Entity entity, const ComponentInfo& info, const ValueJson::FieldValues& values);
		// The world transform of an entity as { position, rotation, scale }.
		Json WorldTransformToJson(Entity entity);
		Json LocalTransformToJson(Entity entity);

		// Runs a Lua chunk in the Lua state of `scene` (the running scene's own state while playing, else
		// a scene-bound edit state) under an instruction budget. Returns the chunk's results as JSON
		// values and appends what it printed or logged to `output`.
		Expected<Json> RunLua(CommandContext& context, bool runtime, std::string_view code, std::string_view chunkName, int64_t timeoutMs, std::vector<std::string>* output);
		// Compiles `code` in the state RunLua would use, without running it (syntax errors, and
		// Unsupported when that state does not exist).
		std::optional<CommandError> CheckLua(CommandContext& context, bool runtime, std::string_view code, std::string_view chunkName);

		// SceneInfo of the open scene (the runtime copy while playing).
		Json MakeSceneInfo(CommandContext& context);
		// PlayState of the editor.
		Json MakePlayState(EditorContext& editor);

		// "error" | "save" | "discard" (validated by the schemas).
		UnsavedChangesPolicy ParseUnsavedChanges(std::string_view text);
		// The parameter schema shared by commands that replace the scene or project.
		Schema UnsavedChangesParam();

	}

}
