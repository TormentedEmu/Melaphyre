#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Reflection/ValueSerialization.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Prefab.h"

#include <nlohmann/json_fwd.hpp>

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// Options for loading scenes and prefabs.
	struct SceneLoadOptions
	{
		// Resolves text asset references ("Assets/Materials/Red.mat", "Builtin/Cube"); optional.
		const IAssetReferenceResolver* Resolver = nullptr;
		// Collects non-fatal problems (unknown components or fields, unresolved assets, repaired
		// hierarchy links); optional.
		std::vector<std::string>* Warnings = nullptr;
	};

	// YAML scene and prefab files (Docs/Architecture.md §5), driven entirely by the component
	// registry. Output is stable: saving, loading and saving again produces identical text.
	//
	// Loading never modifies an existing scene: a new scene is returned, or an error that names the
	// entity, component and field at fault. Unknown components and fields are warnings. Files end with
	// an EntityCount (FileVersion 2), so a file cut short is an error rather than a smaller scene;
	// FileVersion 1 files have none and load unchecked (the file loaders note that once per file).
	class SceneSerializer
	{
	public:
		static constexpr int CurrentFileVersion = 2;

		static std::string Serialize(const Scene& scene);
		static Result<void> SaveToFile(const Scene& scene, const std::filesystem::path& path);
		static Result<Ref<Scene>> Deserialize(std::string_view yaml, const SceneLoadOptions& options = {});
		static Result<Ref<Scene>> LoadFromFile(const std::filesystem::path& path, const SceneLoadOptions& options = {});

		static std::string SerializePrefab(const Prefab& prefab);
		static Result<void> SavePrefabToFile(const Prefab& prefab, const std::filesystem::path& path);
		static Result<Ref<Prefab>> DeserializePrefab(std::string_view yaml, const SceneLoadOptions& options = {});
		static Result<Ref<Prefab>> LoadPrefabFromFile(const std::filesystem::path& path, const SceneLoadOptions& options = {});

		// JSON views for remote control: every serialized component of an entity, and one component.
		static nlohmann::json EntityToJson(Entity entity);
		static nlohmann::json ComponentToJson(Entity entity, const ComponentInfo& component);
		// Applies the fields in `patch` (an object of field name to value) to an existing component,
		// all or nothing, and tells the scene's running systems (ISceneSystem::OnComponentChanged).
		static Result<void> ApplyComponentJson(Entity entity, const ComponentInfo& component, const nlohmann::json& patch, const SceneLoadOptions& options = {});
	};

}
