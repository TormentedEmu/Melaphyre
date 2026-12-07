#include "mppch.h"
#include "NativeApi.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Core/Input.h"
#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Math/Math.h"
#include "Melaphyre/Physics/PhysicsScene.h"
#include "Melaphyre/Plugins/PluginEngineFunctions.h"
#include "Melaphyre/Plugins/PluginManager.h"
#include "Melaphyre/Plugins/PluginNetworkBridge.h"
#include "Melaphyre/Plugins/PluginRegistry.h"
#include "Melaphyre/Reflection/ValueSerialization.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scene/SceneSerializer.h"

#include <nlohmann/json.hpp>

// Every function here is called by plugin code through Melaphyre.ScriptCore and must survive any input:
// malformed strings, null pointers, stale entity IDs, invalid JSON. Failures return a status and, where
// the signature allows, an error message; nothing asserts on what a plugin passes.

namespace Melaphyre::Interop {

	namespace {

		std::array<std::atomic<uint64_t>, NativeApiEntryCount> s_CallCounts{};

		void CountCall(NativeApiEntry entry)
		{
			s_CallCounts[static_cast<size_t>(entry)].fetch_add(1, std::memory_order_relaxed);
		}

		bool TryView(InteropString text, std::string_view& out)
		{
			if (text.Length < 0 || (text.Length > 0 && !text.Data))
				return false;
			out = text.Length > 0 ? std::string_view(text.Data, static_cast<size_t>(text.Length)) : std::string_view();
			return true;
		}

		void Write(void* context, WriteStringFn write, std::string_view text)
		{
			if (write)
			{
				const InteropString value = ToInteropString(text);
				write(context, value.Data, value.Length);
			}
		}

		template<typename... Args>
		int32_t Fail(void* context, WriteStringFn write, int32_t status, fmt::format_string<Args...> format, Args&&... args)
		{
			Write(context, write, fmt::format(format, std::forward<Args>(args)...));
			return status;
		}

		std::string Dump(const nlohmann::json& json)
		{
			return json.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
		}

		// The context scene, or null when there is none or the call came from another thread.
		Scene* ContextScene()
		{
			return PluginManager::IsMainThread() ? PluginManager::GetContextScene() : nullptr;
		}

		// A live entity of the scene (not destroyed, not waiting to be destroyed).
		Entity FindLiveEntity(Scene& scene, uint64_t id)
		{
			if (id == 0)
				return {};
			Entity entity = scene.GetEntityByUUID(UUID(id));
			if (!entity || scene.IsPendingDestroy(entity))
				return {};
			return entity;
		}

		// Components plugins may use: the scriptable ones (not Hidden), as for Lua.
		const ComponentInfo* FindComponentType(std::string_view name)
		{
			const ComponentInfo* info = ComponentRegistry::Find(name);
			return info && !info->HasFlag(ComponentFlags::Hidden) ? info : nullptr;
		}

		// Resolves the scene, the entity and (when `componentName` is given) the component type, or
		// returns the failure status with a message.
		struct Target
		{
			Scene* TargetScene = nullptr;
			Entity TargetEntity;
			const ComponentInfo* Component = nullptr;
		};

		int32_t ResolveTarget(uint64_t id, const InteropString* componentName, Target& target, void* context, WriteStringFn writeError)
		{
			target.TargetScene = ContextScene();
			if (!target.TargetScene)
				return Fail(context, writeError, StatusNoScene, "no scene is active (or the call did not come from the main thread)");
			target.TargetEntity = FindLiveEntity(*target.TargetScene, id);
			if (!target.TargetEntity)
				return Fail(context, writeError, StatusInvalidEntity, "the entity {} does not exist", id);
			if (!componentName)
				return StatusOk;
			std::string_view name;
			if (!TryView(*componentName, name))
				return Fail(context, writeError, StatusInvalidArgument, "the component name is not a valid string");
			target.Component = FindComponentType(name);
			if (!target.Component)
				return Fail(context, writeError, StatusUnknownComponent, "there is no component named '{}'", name);
			return StatusOk;
		}

		bool IsFinite(const float* values, int count)
		{
			for (int i = 0; i < count; i++)
			{
				if (!std::isfinite(values[i]))
					return false;
			}
			return true;
		}

		// The rotation of the entity in world space: the product of the local rotations up the hierarchy.
		glm::quat WorldRotation(Entity entity)
		{
			glm::quat rotation = entity.GetTransform().Rotation;
			for (Entity parent = entity.GetParent(); parent; parent = parent.GetParent())
				rotation = parent.GetTransform().Rotation * rotation;
			return glm::normalize(rotation);
		}

		// The Script component's entries belong to the scripting system while the scene runs (as in Lua).
		bool IsReadOnlyComponent(const ComponentInfo& component)
		{
			return component.TypeID == entt::type_hash<ScriptComponent>::value();
		}

		// --- Functions -----------------------------------------------------------------------------------

		void NativeLog(int32_t level, InteropString message)
		{
			CountCall(NativeApiEntry::Log);
			std::string_view text;
			if (!TryView(message, text))
				text = "<an invalid log message>";
			switch (std::clamp(level, static_cast<int32_t>(LogLevel::Trace), static_cast<int32_t>(LogLevel::Critical)))
			{
				case static_cast<int32_t>(LogLevel::Trace): MP_TRACE("{}", text); break;
				case static_cast<int32_t>(LogLevel::Debug): Log::Write(Log::GetClientLogger(), spdlog::level::debug, "{}", text); break;
				case static_cast<int32_t>(LogLevel::Info): MP_INFO("{}", text); break;
				case static_cast<int32_t>(LogLevel::Warning): MP_WARN("{}", text); break;
				case static_cast<int32_t>(LogLevel::Error): MP_ERROR("{}", text); break;
				default: MP_CRITICAL("{}", text); break;
			}
		}

		uint64_t NativeCreateEntity(InteropString name, uint64_t parent, void* context, WriteStringFn writeError)
		{
			CountCall(NativeApiEntry::CreateEntity);
			// 0 is "no entity": the reason goes to the error writer.
			Scene* scene = ContextScene();
			if (!scene)
			{
				Write(context, writeError, "no scene is active (or the call did not come from the main thread)");
				return 0;
			}
			std::string_view text;
			if (!TryView(name, text))
			{
				Write(context, writeError, "the entity name is not a valid string");
				return 0;
			}
			Entity parentEntity;
			if (parent != 0)
			{
				parentEntity = FindLiveEntity(*scene, parent);
				if (!parentEntity)
				{
					Write(context, writeError, fmt::format("the parent entity {} does not exist", parent));
					return 0;
				}
			}
			Entity entity = scene->CreateEntity(text.empty() ? std::string("Entity") : std::string(text), parentEntity);
			return entity ? static_cast<uint64_t>(entity.GetUUID()) : 0;
		}

		int32_t NativeDestroyEntity(uint64_t id)
		{
			CountCall(NativeApiEntry::DestroyEntity);
			Target target;
			if (const int32_t status = ResolveTarget(id, nullptr, target, nullptr, nullptr); status != StatusOk)
				return status;
			target.TargetScene->DestroyEntity(target.TargetEntity);
			return StatusOk;
		}

		uint64_t NativeFindEntityByName(InteropString name)
		{
			CountCall(NativeApiEntry::FindEntityByName);
			Scene* scene = ContextScene();
			std::string_view text;
			if (!scene || !TryView(name, text))
				return 0;
			Entity entity = scene->FindEntityByName(text);
			return entity && !scene->IsPendingDestroy(entity) ? static_cast<uint64_t>(entity.GetUUID()) : 0;
		}

		int32_t NativeIsEntityValid(uint64_t id)
		{
			CountCall(NativeApiEntry::IsEntityValid);
			Scene* scene = ContextScene();
			return scene && FindLiveEntity(*scene, id) ? StatusOk : StatusFailed;
		}

		int32_t NativeGetEntityName(uint64_t id, void* context, WriteStringFn write)
		{
			CountCall(NativeApiEntry::GetEntityName);
			Target target;
			if (const int32_t status = ResolveTarget(id, nullptr, target, nullptr, nullptr); status != StatusOk)
				return status;
			Write(context, write, target.TargetEntity.GetName());
			return StatusOk;
		}

		int32_t NativeGetPosition(uint64_t id, float* xyz)
		{
			CountCall(NativeApiEntry::GetPosition);
			if (!xyz)
				return StatusInvalidArgument;
			Target target;
			if (const int32_t status = ResolveTarget(id, nullptr, target, nullptr, nullptr); status != StatusOk)
				return status;
			const glm::vec3 position(target.TargetScene->GetWorldTransform(target.TargetEntity)[3]);
			xyz[0] = position.x;
			xyz[1] = position.y;
			xyz[2] = position.z;
			return StatusOk;
		}

		int32_t NativeSetPosition(uint64_t id, const float* xyz)
		{
			CountCall(NativeApiEntry::SetPosition);
			if (!xyz || !IsFinite(xyz, 3))
				return StatusInvalidArgument;
			Target target;
			if (const int32_t status = ResolveTarget(id, nullptr, target, nullptr, nullptr); status != StatusOk)
				return status;
			const glm::vec3 position(xyz[0], xyz[1], xyz[2]);
			Entity parent = target.TargetEntity.GetParent();
			const glm::vec3 local = parent ? glm::vec3(glm::inverse(target.TargetScene->GetWorldTransform(parent)) * glm::vec4(position, 1.0f)) : position;
			// A parent with a zero scale has no inverse.
			if (!Math::IsFinite(local))
				return StatusFailed;
			target.TargetEntity.GetTransform().Translation = local;
			return StatusOk;
		}

		int32_t NativeGetRotation(uint64_t id, float* xyzw)
		{
			CountCall(NativeApiEntry::GetRotation);
			if (!xyzw)
				return StatusInvalidArgument;
			Target target;
			if (const int32_t status = ResolveTarget(id, nullptr, target, nullptr, nullptr); status != StatusOk)
				return status;
			const glm::quat rotation = WorldRotation(target.TargetEntity);
			xyzw[0] = rotation.x;
			xyzw[1] = rotation.y;
			xyzw[2] = rotation.z;
			xyzw[3] = rotation.w;
			return StatusOk;
		}

		int32_t NativeSetRotation(uint64_t id, const float* xyzw)
		{
			CountCall(NativeApiEntry::SetRotation);
			if (!xyzw || !IsFinite(xyzw, 4))
				return StatusInvalidArgument;
			const glm::quat rotation(xyzw[3], xyzw[0], xyzw[1], xyzw[2]);
			if (glm::length(rotation) < 1e-6f)
				return StatusInvalidArgument;
			Target target;
			if (const int32_t status = ResolveTarget(id, nullptr, target, nullptr, nullptr); status != StatusOk)
				return status;
			Entity parent = target.TargetEntity.GetParent();
			const glm::quat parentRotation = parent ? WorldRotation(parent) : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
			target.TargetEntity.GetTransform().SetRotation(glm::inverse(parentRotation) * glm::normalize(rotation));
			return StatusOk;
		}

		int32_t NativeHasComponent(uint64_t id, InteropString component)
		{
			CountCall(NativeApiEntry::HasComponent);
			Target target;
			if (const int32_t status = ResolveTarget(id, &component, target, nullptr, nullptr); status != StatusOk)
				return status;
			return target.Component->Has(target.TargetScene->GetRegistry(), target.TargetEntity.GetHandle()) ? StatusOk : StatusFailed;
		}

		int32_t NativeAddComponent(uint64_t id, InteropString component, void* context, WriteStringFn writeError)
		{
			CountCall(NativeApiEntry::AddComponent);
			Target target;
			if (const int32_t status = ResolveTarget(id, &component, target, context, writeError); status != StatusOk)
				return status;
			target.TargetScene->AddComponent(target.TargetEntity, *target.Component);
			// A system reacting to the new component may destroy the entity.
			if (!target.TargetScene->IsValid(target.TargetEntity))
				return Fail(context, writeError, StatusFailed, "the entity was destroyed while {} was added", target.Component->Name);
			return StatusOk;
		}

		int32_t NativeRemoveComponent(uint64_t id, InteropString component, void* context, WriteStringFn writeError)
		{
			CountCall(NativeApiEntry::RemoveComponent);
			Target target;
			if (const int32_t status = ResolveTarget(id, &component, target, context, writeError); status != StatusOk)
				return status;
			if (Result<void> removed = target.TargetScene->RemoveComponent(target.TargetEntity, *target.Component); removed.IsError())
				return Fail(context, writeError, StatusFailed, "{}", removed.GetError());
			return StatusOk;
		}

		int32_t NativeGetComponentJson(uint64_t id, InteropString component, void* context, WriteStringFn write)
		{
			CountCall(NativeApiEntry::GetComponentJson);
			Target target;
			if (const int32_t status = ResolveTarget(id, &component, target, context, write); status != StatusOk)
				return status;
			if (!target.Component->Has(target.TargetScene->GetRegistry(), target.TargetEntity.GetHandle()))
				return Fail(context, write, StatusFailed, "'{}' has no {} component", target.TargetEntity.GetName(), target.Component->Name);
			Write(context, write, Dump(SceneSerializer::ComponentToJson(target.TargetEntity, *target.Component)));
			return StatusOk;
		}

		int32_t NativeSetComponentFieldsJson(uint64_t id, InteropString component, InteropString json, void* context, WriteStringFn writeError)
		{
			CountCall(NativeApiEntry::SetComponentFieldsJson);
			Target target;
			if (const int32_t status = ResolveTarget(id, &component, target, context, writeError); status != StatusOk)
				return status;
			std::string_view text;
			if (!TryView(json, text))
				return Fail(context, writeError, StatusInvalidArgument, "the field values are not a valid string");
			const nlohmann::json patch = nlohmann::json::parse(text, nullptr, false);
			if (patch.is_discarded() || !patch.is_object())
				return Fail(context, writeError, StatusInvalidArgument, "{}: the field values must be a JSON object", target.Component->Name);
			if (IsReadOnlyComponent(*target.Component) && !patch.empty())
				return Fail(context, writeError, StatusFailed, "{} is managed by the scripting system and cannot be changed by plugins", target.Component->Name);

			std::vector<std::string> warnings;
			SceneLoadOptions options;
			options.Resolver = &AssetManager::GetActive();
			options.Warnings = &warnings;
			// Every failure here is about the values: unknown or read-only fields, wrong types, ranges.
			if (Result<void> applied = SceneSerializer::ApplyComponentJson(target.TargetEntity, *target.Component, patch, options); applied.IsError())
				return Fail(context, writeError, StatusInvalidArgument, "{}", applied.GetError());
			for (const std::string& warning : warnings)
				MP_CORE_WARN("Plugin change of {} on '{}': {}", target.Component->Name, target.TargetEntity.GetName(), warning);
			return StatusOk;
		}

		int32_t NativeInvokeComponentMethodJson(uint64_t id, InteropString component, InteropString method, InteropString argumentsJson, void* context, WriteStringFn writeResult)
		{
			CountCall(NativeApiEntry::InvokeComponentMethodJson);
			Target target;
			if (const int32_t status = ResolveTarget(id, &component, target, context, writeResult); status != StatusOk)
				return status;
			std::string_view methodName;
			std::string_view text;
			if (!TryView(method, methodName) || !TryView(argumentsJson, text))
				return Fail(context, writeResult, StatusInvalidArgument, "the method name or the arguments are not a valid string");
			const MethodInfo* info = target.Component->FindMethod(methodName);
			if (!info)
				return Fail(context, writeResult, StatusFailed, "{} has no method '{}'", target.Component->Name, methodName);

			const nlohmann::json json = text.empty() ? nlohmann::json::array() : nlohmann::json::parse(text, nullptr, false);
			if (json.is_discarded() || !json.is_array())
				return Fail(context, writeResult, StatusInvalidArgument, "{}.{}: the arguments must be a JSON array", target.Component->Name, methodName);
			if (json.size() > info->Parameters.size())
				return Fail(context, writeResult, StatusInvalidArgument, "{}.{} takes {} argument(s), got {}", target.Component->Name, methodName, info->Parameters.size(), json.size());

			// Missing trailing arguments are None (the method's defaults), as in Lua.
			std::vector<Value> arguments;
			arguments.reserve(info->Parameters.size());
			for (size_t i = 0; i < info->Parameters.size(); i++)
			{
				if (i >= json.size())
				{
					arguments.emplace_back();
					continue;
				}
				ValueReadContext read;
				read.ExpectedType = info->Parameters[i].Type;
				Result<Value> argument = ValueFromJson(json[i], read);
				if (argument.IsError())
					return Fail(context, writeResult, StatusInvalidArgument, "{}.{} argument {} ({}): {}", target.Component->Name, methodName, i + 1, info->Parameters[i].Name, argument.GetError());
				arguments.push_back(std::move(argument).GetValue());
			}

			Result<Value> result = info->Invoke(*target.TargetScene, target.TargetEntity.GetHandle(), arguments);
			if (result.IsError())
				return Fail(context, writeResult, StatusFailed, "{}.{}: {}", target.Component->Name, methodName, result.GetError());
			Write(context, writeResult, info->ReturnType == ValueType::None ? std::string("null") : Dump(ValueToJson(*result)));
			return StatusOk;
		}

		int32_t NativeGetKey(int32_t key, int32_t query)
		{
			CountCall(NativeApiEntry::GetKey);
			if (key < 0 || key > MaxKeyCode || KeyCodeToString(static_cast<KeyCode>(key)) == "Unknown")
				return StatusInvalidArgument;
			if (query < KeyQueryDown || query > KeyQueryReleasedThisFrame)
				return StatusInvalidArgument;
			const InputState* input = PluginManager::IsMainThread() ? Input::GetActiveState() : nullptr;
			if (!input)
				return 0;
			const KeyCode code = static_cast<KeyCode>(key);
			switch (query)
			{
				case KeyQueryDown: return input->IsKeyDown(code) ? 1 : 0;
				case KeyQueryPressedThisFrame: return input->IsKeyPressedThisFrame(code) ? 1 : 0;
				default: return input->IsKeyReleasedThisFrame(code) ? 1 : 0;
			}
		}

		void NativeGetTime(double* time, float* deltaTime, float* fixedDeltaTime)
		{
			CountCall(NativeApiEntry::GetTime);
			const Scene* scene = ContextScene();
			if (time)
				*time = scene ? scene->GetTime() : 0.0;
			if (deltaTime)
				*deltaTime = scene ? scene->GetLastDeltaTime() : 0.0f;
			if (fixedDeltaTime)
				*fixedDeltaTime = scene ? scene->GetFixedTimestep() : 0.0f;
		}

		int32_t NativeRaycast(const float* origin, const float* direction, float maxDistance, uint32_t layerMask, uint64_t* entity, float* pointNormalDistance)
		{
			CountCall(NativeApiEntry::Raycast);
			if (!origin || !direction || !entity || !pointNormalDistance)
				return StatusInvalidArgument;
			Scene* scene = ContextScene();
			PhysicsScene* physics = scene ? PhysicsScene::Get(*scene) : nullptr;
			if (!physics)
				return StatusNoScene;
			// PhysicsScene validates the ray (finite, non-zero direction) and reports bad ones.
			RaycastHit hit;
			if (!physics->Raycast(glm::vec3(origin[0], origin[1], origin[2]), glm::vec3(direction[0], direction[1], direction[2]), maxDistance, hit, layerMask))
				return 0;
			*entity = hit.HitEntity ? static_cast<uint64_t>(hit.HitEntity.GetUUID()) : 0;
			const float values[7] = { hit.Point.x, hit.Point.y, hit.Point.z, hit.Normal.x, hit.Normal.y, hit.Normal.z, hit.Distance };
			std::copy(std::begin(values), std::end(values), pointNormalDistance);
			return StatusOk;
		}

		int32_t NativeRegisterEditorCommand(int32_t pluginId, InteropString name, InteropString description, InteropString parameterSchemaJson, int32_t handlerId, void* context, WriteStringFn writeError)
		{
			CountCall(NativeApiEntry::RegisterEditorCommand);
			if (!PluginManager::IsMainThread())
				return Fail(context, writeError, StatusFailed, "editor commands must be registered on the main thread");
			std::string_view nameText;
			std::string_view descriptionText;
			std::string_view schemaText;
			if (!TryView(name, nameText) || !TryView(description, descriptionText) || !TryView(parameterSchemaJson, schemaText))
				return Fail(context, writeError, StatusInvalidArgument, "the name, description or schema is not a valid string");
			if (Result<void> registered = PluginManager::RegisterManagedEditorCommand(pluginId, nameText, descriptionText, schemaText, handlerId); registered.IsError())
				return Fail(context, writeError, StatusFailed, "{}", registered.GetError());
			return StatusOk;
		}

		int32_t NativeRegisterScriptFunction(int32_t pluginId, InteropString name, InteropString description, int32_t handlerId, void* context, WriteStringFn writeError)
		{
			CountCall(NativeApiEntry::RegisterScriptFunction);
			if (!PluginManager::IsMainThread())
				return Fail(context, writeError, StatusFailed, "script functions must be registered on the main thread");
			std::string_view nameText;
			std::string_view descriptionText;
			if (!TryView(name, nameText) || !TryView(description, descriptionText))
				return Fail(context, writeError, StatusInvalidArgument, "the name or description is not a valid string");
			if (Result<void> registered = PluginManager::RegisterManagedScriptFunction(pluginId, nameText, descriptionText, handlerId); registered.IsError())
				return Fail(context, writeError, StatusFailed, "{}", registered.GetError());
			return StatusOk;
		}

		int32_t NativeUnregisterPlugin(int32_t pluginId)
		{
			CountCall(NativeApiEntry::UnregisterPlugin);
			if (!PluginManager::IsMainThread())
				return StatusFailed;
			PluginManager::GetRegistry().UnregisterPlugin(pluginId);
			return StatusOk;
		}

		int32_t NativeInvokeNetworkJson(InteropString function, InteropString argumentsJson, void* context, WriteStringFn writeResult)
		{
			CountCall(NativeApiEntry::InvokeNetworkJson);
			Scene* scene = ContextScene();
			if (!scene)
				return Fail(context, writeResult, StatusNoScene, "no scene is active (or the call did not come from the main thread)");
			std::string_view name;
			std::string_view text;
			if (!TryView(function, name) || !TryView(argumentsJson, text))
				return Fail(context, writeResult, StatusInvalidArgument, "the function name or the arguments are not a valid string");
			const nlohmann::json json = text.empty() ? nlohmann::json::array() : nlohmann::json::parse(text, nullptr, false);
			if (json.is_discarded() || !json.is_array())
				return Fail(context, writeResult, StatusInvalidArgument, "the arguments must be a JSON array");
			Result<nlohmann::json> result = InvokeNetworkFunction(*scene, name, json);
			if (result.IsError())
				return Fail(context, writeResult, StatusFailed, "{}", result.GetError());
			Write(context, writeResult, Dump(*result));
			return StatusOk;
		}

		int32_t NativeInvokeEngineJson(InteropString function, InteropString argumentsJson, void* context, WriteStringFn writeResult)
		{
			CountCall(NativeApiEntry::InvokeEngineJson);
			Scene* scene = ContextScene();
			if (!scene)
				return Fail(context, writeResult, StatusNoScene, "no scene is active (or the call did not come from the main thread)");
			std::string_view name;
			std::string_view text;
			if (!TryView(function, name) || !TryView(argumentsJson, text))
				return Fail(context, writeResult, StatusInvalidArgument, "the function name or the arguments are not a valid string");
			const nlohmann::json json = text.empty() ? nlohmann::json::array() : nlohmann::json::parse(text, nullptr, false);
			if (json.is_discarded() || !json.is_array())
				return Fail(context, writeResult, StatusInvalidArgument, "the arguments must be a JSON array");
			Result<nlohmann::json> result = InvokeEngineFunction(*scene, name, json);
			if (result.IsError())
				return Fail(context, writeResult, StatusFailed, "{}", result.GetError());
			Write(context, writeResult, Dump(*result));
			return StatusOk;
		}

		// --- Profiler ---------------------------------------------------------------------------------------

		constexpr size_t MaxProfilerNameLength = 256;
		// Distinct marker names (names built from changing data would grow the profiler's tables).
		constexpr size_t MaxProfilerMarkers = 10000;

		struct ProfilerMarkerState
		{
			std::unordered_map<std::string, ProfileScopeId> Markers;
			// (plugin, marker) pairs whose unclosed marker was reported.
			std::unordered_set<std::string> Reported;
		};

		ProfilerMarkerState& Markers()
		{
			static ProfilerMarkerState s_State;
			return s_State;
		}

		uint32_t NativeProfilerRegisterScope(InteropString name, int32_t kind)
		{
			CountCall(NativeApiEntry::ProfilerRegisterScope);
			std::string_view text;
			if (!PluginManager::IsMainThread() || !TryView(name, text) || text.empty() || text.size() > MaxProfilerNameLength)
				return ProfilerNoScope;
			if (kind == ProfilerScopePluginCallback)
				return Profiler::RegisterScope(text, ProfileCategory::Plugins);
			if (kind != ProfilerScopeMarker)
				return ProfilerNoScope;
			ProfilerMarkerState& state = Markers();
			if (const auto it = state.Markers.find(std::string(text)); it != state.Markers.end())
				return it->second;
			if (state.Markers.size() >= MaxProfilerMarkers)
				return ProfilerNoScope;
			const ProfileScopeId scope = Profiler::RegisterScope(text, ProfileCategory::Plugins, ProfileScopeKind::UserMarker);
			state.Markers.emplace(std::string(text), scope);
			return scope;
		}

		bool IsProfilerScope(uint32_t scope)
		{
			return scope != ProfilerNoScope && scope < Profiler::GetScopeCount();
		}

		uint64_t NativeProfilerBeginCallback(uint32_t scope)
		{
			CountCall(NativeApiEntry::ProfilerBeginCallback);
			if (!PluginManager::IsMainThread())
				return 0;
			// The token keeps the previous marker floor and whether the scope was recorded.
			const bool recorded = IsProfilerScope(scope) && Profiler::IsEnabled() && Profiler::BeginScope(scope);
			const uint64_t floor = Profiler::EnterUserSampleFrame();
			return (floor << 1) | (recorded ? 1u : 0u);
		}

		uint64_t NativeProfilerEndCallback(uint32_t scope, uint64_t token)
		{
			CountCall(NativeApiEntry::ProfilerEndCallback);
			if (!PluginManager::IsMainThread())
				return 0;
			ProfileScopeId outermost = 0;
			const uint32_t unclosed = Profiler::LeaveUserSampleFrame(static_cast<uint32_t>(token >> 1), &outermost);
			if ((token & 1u) != 0 && IsProfilerScope(scope))
				Profiler::EndScope(scope);
			return unclosed == 0 ? 0 : (static_cast<uint64_t>(outermost) << 32) | unclosed;
		}

		void NativeProfilerReportUnclosed(uint64_t ended, InteropString plugin)
		{
			CountCall(NativeApiEntry::ProfilerReportUnclosed);
			const uint32_t unclosed = static_cast<uint32_t>(ended & 0xFFFFFFFFu);
			const ProfileScopeId outermost = static_cast<ProfileScopeId>(ended >> 32);
			if (!PluginManager::IsMainThread() || unclosed == 0)
				return;
			std::string_view name;
			if (!TryView(plugin, name))
				name = "a plugin";
			const std::string marker = Profiler::GetScopeInfo(outermost).Name;
			if (Markers().Reported.insert(fmt::format("{}\x1f{}", name, marker)).second)
				MP_CORE_WARN("Profiler.BeginSample(\"{}\") in plugin '{}' was not ended before its callback returned; {} open sample(s) were ended there (end every sample in the callback that began it)", marker, name, unclosed);
		}

		int32_t NativeProfilerBeginSample(uint32_t scope)
		{
			CountCall(NativeApiEntry::ProfilerBeginSample);
			if (!PluginManager::IsMainThread())
				return ProfilerSampleWrongThread;
			if (!IsProfilerScope(scope))
				return ProfilerSampleInvalidName;
			return Profiler::BeginUserSample(scope) == ProfileUserSampleResult::TooDeep ? ProfilerSampleTooDeep : ProfilerSampleOk;
		}

		int32_t NativeProfilerEndSample(uint32_t scope)
		{
			CountCall(NativeApiEntry::ProfilerEndSample);
			if (!PluginManager::IsMainThread())
				return ProfilerSampleWrongThread;
			const std::optional<ProfileScopeId> expected = scope == ProfilerNoScope ? std::nullopt : std::optional<ProfileScopeId>(scope);
			switch (Profiler::EndUserSample(expected))
			{
				case ProfileUserSampleResult::Ok: return ProfilerSampleOk;
				case ProfileUserSampleResult::NotOpen: return ProfilerSampleNotOpen;
				case ProfileUserSampleResult::NameMismatch: return ProfilerSampleNameMismatch;
				case ProfileUserSampleResult::TooDeep: return ProfilerSampleTooDeep;
			}
			return ProfilerSampleNotOpen;
		}

		void NativeProfilerDescribeSampleStatus(int32_t status, void* context, WriteStringFn writeMessage)
		{
			CountCall(NativeApiEntry::ProfilerDescribeSampleStatus);
			std::string message;
			switch (status)
			{
				case ProfilerSampleOk: break;
				case ProfilerSampleNotOpen: message = "no sample is open in this callback (BeginSample and EndSample pair inside one callback)"; break;
				case ProfilerSampleNameMismatch:
				{
					const std::optional<ProfileScopeId> open = PluginManager::IsMainThread() ? Profiler::GetInnermostUserSample() : std::nullopt;
					message = fmt::format("the innermost open sample is '{}'", open ? Profiler::GetScopeInfo(*open).Name : std::string());
					break;
				}
				case ProfilerSampleTooDeep: message = fmt::format("more than {} samples are open", Profiler::MaxUserSampleDepth); break;
				case ProfilerSampleInvalidName: message = fmt::format("the sample name is empty, too long (over {} bytes) or one too many different names (over {})", MaxProfilerNameLength, MaxProfilerMarkers); break;
				case ProfilerSampleWrongThread: message = "the profiler is used from the main thread only"; break;
				default: message = fmt::format("unknown profiler status {}", status); break;
			}
			Write(context, writeMessage, message);
		}

		uint32_t NativeProfilerGetSampleDepth()
		{
			CountCall(NativeApiEntry::ProfilerGetSampleDepth);
			return PluginManager::IsMainThread() ? Profiler::GetUserSampleDepth() : 0;
		}

		uint32_t NativeProfilerCloseSamples(uint32_t depth)
		{
			CountCall(NativeApiEntry::ProfilerCloseSamples);
			return PluginManager::IsMainThread() ? Profiler::CloseUserSamples(depth) : 0;
		}

		int32_t NativeProfilerGetState(int32_t* enabled, double* lastCpuMilliseconds, double* lastGpuMilliseconds)
		{
			CountCall(NativeApiEntry::ProfilerGetState);
			// The last frame's times are the main thread's.
			if (!PluginManager::IsMainThread())
				return StatusFailed;
			if (enabled)
				*enabled = Profiler::IsEnabled() ? 1 : 0;
			if (lastCpuMilliseconds)
				*lastCpuMilliseconds = Profiler::GetLastCpuFrameTime().value_or(std::numeric_limits<double>::quiet_NaN());
			if (lastGpuMilliseconds)
				*lastGpuMilliseconds = Profiler::GetLastGpuFrameTime().value_or(std::numeric_limits<double>::quiet_NaN());
			return StatusOk;
		}

		int32_t NativeProfilerSetEnabled(int32_t enabled)
		{
			CountCall(NativeApiEntry::ProfilerSetEnabled);
			if (!PluginManager::IsMainThread())
				return StatusFailed;
			Profiler::SetEnabled(enabled != 0);
			return StatusOk;
		}

		NativeApi CreateNativeApi()
		{
			NativeApi api;
			api.Log = &NativeLog;
			api.CreateEntity = &NativeCreateEntity;
			api.DestroyEntity = &NativeDestroyEntity;
			api.FindEntityByName = &NativeFindEntityByName;
			api.IsEntityValid = &NativeIsEntityValid;
			api.GetEntityName = &NativeGetEntityName;
			api.GetPosition = &NativeGetPosition;
			api.SetPosition = &NativeSetPosition;
			api.GetRotation = &NativeGetRotation;
			api.SetRotation = &NativeSetRotation;
			api.HasComponent = &NativeHasComponent;
			api.AddComponent = &NativeAddComponent;
			api.RemoveComponent = &NativeRemoveComponent;
			api.GetComponentJson = &NativeGetComponentJson;
			api.SetComponentFieldsJson = &NativeSetComponentFieldsJson;
			api.InvokeComponentMethodJson = &NativeInvokeComponentMethodJson;
			api.GetKey = &NativeGetKey;
			api.GetTime = &NativeGetTime;
			api.Raycast = &NativeRaycast;
			api.RegisterEditorCommand = &NativeRegisterEditorCommand;
			api.RegisterScriptFunction = &NativeRegisterScriptFunction;
			api.UnregisterPlugin = &NativeUnregisterPlugin;
			api.InvokeNetworkJson = &NativeInvokeNetworkJson;
			api.InvokeEngineJson = &NativeInvokeEngineJson;
			api.ProfilerRegisterScope = &NativeProfilerRegisterScope;
			api.ProfilerBeginCallback = &NativeProfilerBeginCallback;
			api.ProfilerEndCallback = &NativeProfilerEndCallback;
			api.ProfilerReportUnclosed = &NativeProfilerReportUnclosed;
			api.ProfilerBeginSample = &NativeProfilerBeginSample;
			api.ProfilerEndSample = &NativeProfilerEndSample;
			api.ProfilerDescribeSampleStatus = &NativeProfilerDescribeSampleStatus;
			api.ProfilerGetSampleDepth = &NativeProfilerGetSampleDepth;
			api.ProfilerCloseSamples = &NativeProfilerCloseSamples;
			api.ProfilerGetState = &NativeProfilerGetState;
			api.ProfilerSetEnabled = &NativeProfilerSetEnabled;
			return api;
		}

		constexpr std::array<std::string_view, NativeApiEntryCount> EntryNames = {
			"Log",
			"CreateEntity",
			"DestroyEntity",
			"FindEntityByName",
			"IsEntityValid",
			"GetEntityName",
			"GetPosition",
			"SetPosition",
			"GetRotation",
			"SetRotation",
			"HasComponent",
			"AddComponent",
			"RemoveComponent",
			"GetComponentJson",
			"SetComponentFieldsJson",
			"InvokeComponentMethodJson",
			"GetKey",
			"GetTime",
			"Raycast",
			"RegisterEditorCommand",
			"RegisterScriptFunction",
			"UnregisterPlugin",
			"InvokeNetworkJson",
			"InvokeEngineJson",
			"ProfilerRegisterScope",
			"ProfilerBeginCallback",
			"ProfilerEndCallback",
			"ProfilerReportUnclosed",
			"ProfilerBeginSample",
			"ProfilerEndSample",
			"ProfilerDescribeSampleStatus",
			"ProfilerGetSampleDepth",
			"ProfilerCloseSamples",
			"ProfilerGetState",
			"ProfilerSetEnabled",
		};

	}

	const NativeApi& GetNativeApi()
	{
		static const NativeApi s_Api = CreateNativeApi();
		return s_Api;
	}

	uint64_t GetNativeApiCallCount(NativeApiEntry entry)
	{
		const size_t index = static_cast<size_t>(entry);
		return index < NativeApiEntryCount ? s_CallCounts[index].load(std::memory_order_relaxed) : 0;
	}

	std::string_view GetNativeApiEntryName(NativeApiEntry entry)
	{
		const size_t index = static_cast<size_t>(entry);
		return index < NativeApiEntryCount ? EntryNames[index] : std::string_view("Unknown");
	}

}
