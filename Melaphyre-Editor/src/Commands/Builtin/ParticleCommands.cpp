#include "Commands/Builtin/BuiltinCommands.h"

#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Particles/ParticlePreview.h"
#include "Melaphyre/Particles/ParticleSceneSystem.h"
#include "Melaphyre/Particles/ParticleSimulation.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <optional>
#include <vector>

// Particle systems through the command layer (Docs/Design/Particles.md §7.3): in edit mode the commands drive
// the editor's preview (which never changes the scene), in play mode the running systems. None records undo.

namespace Melaphyre::BuiltinCommands {

	namespace {

		Expected<std::vector<Entity>> ResolveSystems(CommandContext& context, const Json& params)
		{
			std::vector<Entity> systems;
			if (params.contains("entities"))
			{
				Expected<std::vector<Entity>> entities = context.ResolveEntities(params["entities"]);
				if (!entities)
					return entities.GetError();
				systems = std::move(*entities);
			}
			else
			{
				for (UUID id : context.GetEditor().GetSelection().Get().Entities)
				{
					if (const Entity entity = context.GetScene().GetEntityByUUID(id))
						systems.push_back(entity);
				}
				if (systems.empty())
					return CommandError::Make(ErrorCode::InvalidValue, "Nothing is selected and no entities were given", "Pass entities, or select some with editor.select.");
			}
			for (const Entity& entity : systems)
			{
				if (!entity.HasComponent<ParticleSystemComponent>())
				{
					return CommandError::Make(ErrorCode::ComponentMissing, fmt::format("Entity '{}' has no ParticleSystem", entity.GetName()))
						.WithData("entity", CommandContext::EntityInfo(entity))
						.WithData("component", "ParticleSystem");
				}
			}
			return systems;
		}

		Json VectorJson(const glm::vec3& value)
		{
			return Json::array({ value.x, value.y, value.z });
		}

		Json SystemState(CommandContext& context, Entity entity)
		{
			Json state = { { "entity", CommandContext::EntityInfo(entity) } };
			const ParticleSimulation* simulation = ParticleSceneSystem::FindSimulation(entity);
			state["previewing"] = !context.GetEditor().IsPlaying() && context.GetEditor().GetParticlePreview().IsPreviewing(entity.GetUUID());
			state["playing"] = simulation && simulation->IsPlaying();
			state["paused"] = simulation && simulation->IsPaused();
			state["emitting"] = simulation && simulation->IsEmitting();
			state["alive"] = simulation && simulation->IsAlive();
			state["time"] = simulation ? simulation->GetTime() : 0.0f;
			state["particleCount"] = simulation ? simulation->GetCount() : 0u;
			state["capacity"] = simulation ? simulation->GetCapacity() : 0u;
			state["seed"] = ParticleSceneSystem::GetEffectiveSeed(entity.GetUUID(), entity.GetComponent<ParticleSystemComponent>().Seed);
			if (simulation && simulation->GetBounds().IsValid())
			{
				const AABB& local = simulation->GetBounds();
				const AABB bounds = simulation->GetSpace() == ParticleSimulationSpace::Local ? local.Transformed(context.GetScene().GetWorldTransform(entity)) : local;
				state["bounds"] = { { "min", VectorJson(bounds.Min) }, { "max", VectorJson(bounds.Max) } };
			}
			return state;
		}

		Json StatesJson(CommandContext& context, const std::vector<Entity>& systems)
		{
			Json states = Json::array();
			for (const Entity& entity : systems)
				states.push_back(SystemState(context, entity));
			return Json{ { "mode", context.GetEditor().IsPlaying() ? "play" : "edit" }, { "systems", std::move(states) } };
		}

		// The running scene's particle system, or an error naming the problem.
		Expected<ParticleSceneSystem*> RunningSystem(CommandContext& context)
		{
			ParticleSceneSystem* system = context.GetScene().GetSystem<ParticleSceneSystem>();
			if (!system)
				return CommandError::Make(ErrorCode::WrongPlayMode, "The playing scene runs no particle systems");
			return system;
		}

		Schema EntitiesParam()
		{
			return Schema::Array(Schema::Ref("EntityRef")).MinItems(1).MaxItems(1024).Description("Entities with a ParticleSystem (default: the selection).");
		}

		Schema StatesResult()
		{
			const Schema system = Schema::Object()
									  .Required("entity", Schema::Ref("EntityInfo"))
									  .Required("previewing", Schema::Boolean().Description("Edit mode: the editor's preview simulates it."))
									  .Required("playing", Schema::Boolean())
									  .Required("paused", Schema::Boolean())
									  .Required("emitting", Schema::Boolean())
									  .Required("alive", Schema::Boolean().Description("Playing or particles left."))
									  .Required("time", Schema::Number().Description("Seconds into the current cycle."))
									  .Required("particleCount", Schema::Integer())
									  .Required("capacity", Schema::Integer().Description("Particles the arrays hold without growing."))
									  .Required("seed", Schema::Integer().Description("The seed the random stream starts from."))
									  .Property("bounds", Schema::Object().AnyProperties().Description("{min, max}: the particles' world bounds (when there are particles)."));
			return Schema::Object().Required("mode", Schema::Enum({ "edit", "play" })).Required("systems", Schema::Array(system));
		}

		using Action = std::optional<CommandError> (*)(CommandContext&, const std::vector<Entity>&);

		// Resolves the systems, runs `action` and returns every system's state.
		CommandResult RunOnSystems(CommandContext& context, const Json& params, Action action)
		{
			Expected<std::vector<Entity>> systems = ResolveSystems(context, params);
			if (!systems)
				return systems.GetError();
			if (std::optional<CommandError> error = action(context, *systems))
				return *error;
			return StatesJson(context, *systems);
		}

		std::optional<CommandError> ToCommandError(Result<void> result)
		{
			if (result.IsError())
				return CommandError::Make(ErrorCode::InvalidValue, result.GetError());
			return std::nullopt;
		}

		std::optional<CommandError> PlaySystems(CommandContext& context, const std::vector<Entity>& systems)
		{
			if (!context.GetEditor().IsPlaying())
			{
				for (const Entity& entity : systems)
					context.GetEditor().GetParticlePreview().Play(entity);
				return std::nullopt;
			}
			Expected<ParticleSceneSystem*> system = RunningSystem(context);
			if (!system)
				return system.GetError();
			for (const Entity& entity : systems)
			{
				if (std::optional<CommandError> error = ToCommandError((*system)->Play(entity)))
					return error;
			}
			return std::nullopt;
		}

		std::optional<CommandError> PauseSystems(CommandContext& context, const std::vector<Entity>& systems)
		{
			if (!context.GetEditor().IsPlaying())
			{
				for (const Entity& entity : systems)
					context.GetEditor().GetParticlePreview().Pause(entity);
				return std::nullopt;
			}
			Expected<ParticleSceneSystem*> system = RunningSystem(context);
			if (!system)
				return system.GetError();
			for (const Entity& entity : systems)
			{
				if (std::optional<CommandError> error = ToCommandError((*system)->Pause(entity)))
					return error;
			}
			return std::nullopt;
		}

		std::optional<CommandError> StopSystems(CommandContext& context, const std::vector<Entity>& systems)
		{
			const bool clear = context.GetBool("clear");
			if (!context.GetEditor().IsPlaying())
			{
				for (const Entity& entity : systems)
					context.GetEditor().GetParticlePreview().Stop(entity, clear);
				return std::nullopt;
			}
			Expected<ParticleSceneSystem*> system = RunningSystem(context);
			if (!system)
				return system.GetError();
			for (const Entity& entity : systems)
			{
				if (std::optional<CommandError> error = ToCommandError((*system)->Stop(entity, clear)))
					return error;
			}
			return std::nullopt;
		}

		std::optional<CommandError> RestartSystems(CommandContext& context, const std::vector<Entity>& systems)
		{
			const float time = static_cast<float>(context.GetNumber("time"));
			const bool paused = context.GetBool("paused");
			if (!context.GetEditor().IsPlaying())
			{
				for (const Entity& entity : systems)
					context.GetEditor().GetParticlePreview().Restart(entity, time, paused);
				return std::nullopt;
			}
			Expected<ParticleSceneSystem*> system = RunningSystem(context);
			if (!system)
				return system.GetError();
			for (const Entity& entity : systems)
			{
				if (std::optional<CommandError> error = ToCommandError((*system)->Restart(entity)))
					return error;
				if (time > 0.0f)
				{
					if (std::optional<CommandError> error = ToCommandError((*system)->Simulate(entity, time)))
						return error;
				}
				if (paused)
				{
					if (std::optional<CommandError> error = ToCommandError((*system)->Pause(entity)))
						return error;
				}
			}
			return std::nullopt;
		}

		std::optional<CommandError> ReadSystems(CommandContext&, const std::vector<Entity>&)
		{
			return std::nullopt;
		}

	}

	void RegisterParticleCommands(CommandRegistry& registry)
	{
		CommandBuilder(registry, "particles.play", "Play particle systems")
			.Summary("Plays particle systems: in edit mode the editor's preview (without changing the scene), in play mode the running systems.")
			.Description("Edit mode: a system that is not previewed yet starts from the beginning with its seed; a paused or stopped one continues. "
						 "The preview runs with the editor's frames and keeps running while the entity is unselected, until particles.stop with clear. "
						 "Play mode: ParticleSystem.Play().")
			.Params(Schema::Object().Property("entities", EntitiesParam()))
			.Result(StatesResult())
			.Flags(CommandFlags::None)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::AmbiguousReference, ErrorCode::ComponentMissing, ErrorCode::InvalidValue })
			.Example("Preview the fire", Json::parse(R"({"entities":["Fire"]})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			return RunOnSystems(context, params, PlaySystems);
		});

		CommandBuilder(registry, "particles.pause", "Pause particle systems")
			.Summary("Pauses particle systems (the edit-mode preview or the running systems); particles.play resumes them.")
			.Params(Schema::Object().Property("entities", EntitiesParam()))
			.Result(StatesResult())
			.Flags(CommandFlags::None)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::AmbiguousReference, ErrorCode::ComponentMissing, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			return RunOnSystems(context, params, PauseSystems);
		});

		CommandBuilder(registry, "particles.stop", "Stop particle systems")
			.Summary("Stops emitting; live particles finish their lives unless clear is true (which also ends an edit-mode preview of an unselected system).")
			.Params(Schema::Object().Property("entities", EntitiesParam()).Property("clear", Schema::Boolean().Default(false)))
			.Result(StatesResult())
			.Flags(CommandFlags::None)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::AmbiguousReference, ErrorCode::ComponentMissing, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			return RunOnSystems(context, params, StopSystems);
		});

		CommandBuilder(registry, "particles.restart", "Restart particle systems")
			.Summary("Stops, clears and plays particle systems from their seed, then fast-forwards time seconds: the same call always gives the same particles.")
			.Description("Use it before view.screenshot to show an effect at a moment deterministically: {\"time\": 1.5, \"paused\": true} freezes it 1.5 s in. "
						 "Edit mode drives the preview; play mode the running systems (ParticleSystem.Restart, Simulate and Pause).")
			.Params(Schema::Object()
					.Property("entities", EntitiesParam())
					.Property("time", Schema::Number().Range(0.0, 100000.0).Default(0.0).Description("Seconds to fast-forward after restarting (ParticleSystem.Simulate: a prewarm first, then the last two lifetimes in 1/30 s steps, coarser for very large MaxParticles)."))
					.Property("paused", Schema::Boolean().Default(false).Description("Pause there.")))
			.Result(StatesResult())
			.Flags(CommandFlags::None)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::AmbiguousReference, ErrorCode::ComponentMissing, ErrorCode::InvalidValue })
			.Example("Freeze an explosion half a second in", Json::parse(R"({"entities":["Explosion"],"time":0.5,"paused":true})"))
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			return RunOnSystems(context, params, RestartSystems);
		});

		CommandBuilder(registry, "particles.state", "Get particle system states")
			.Summary("Returns each particle system's playback state, time, particle count, capacity, seed and world bounds (edit-mode preview or play mode).")
			.Params(Schema::Object().Property("entities", EntitiesParam()))
			.Result(StatesResult())
			.Flags(CommandFlags::ReadOnly)
			.Errors({ ErrorCode::EntityNotFound, ErrorCode::AmbiguousReference, ErrorCode::ComponentMissing, ErrorCode::InvalidValue })
			.Handler([](CommandContext& context, const Json& params) -> CommandResult {
			return RunOnSystems(context, params, ReadSystems);
		});
	}

}
