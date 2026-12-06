#include "mppch.h"
#include "MaterialMethods.h"

#include "Melaphyre/Asset/AssetManager.h"
#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/StaticMesh.h"
#include "Melaphyre/Asset/SurfaceShader.h"
#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"
#include "Melaphyre/Scripting/ScriptMaterials.h"
#include "Melaphyre/Scripting/ScriptSystem.h"

namespace Melaphyre {

	namespace {

		using Arguments = std::span<const Value>;

		// Slots: one per submesh of the mesh, or more when more materials are assigned (at least one).
		size_t CountSlots(const MeshRendererComponent& renderer)
		{
			size_t count = std::max<size_t>(renderer.Materials.size(), 1);
			AssetManagerBase& manager = AssetManager::GetActive();
			if (manager.GetAssetType(renderer.Mesh) == AssetType::StaticMesh)
			{
				if (Ref<StaticMesh> mesh = manager.GetAsset<StaticMesh>(renderer.Mesh))
					count = std::max(count, mesh->GetSubmeshes().size());
			}
			return count;
		}

		// The material a slot draws with: its own, else the default material.
		Ref<Material> SlotMaterial(const MeshRendererComponent& renderer, size_t slot)
		{
			AssetManagerBase& manager = AssetManager::GetActive();
			const AssetHandle handle = slot < renderer.Materials.size() ? renderer.Materials[slot] : AssetHandle(0);
			if (handle.IsValid() && manager.GetAssetType(handle) == AssetType::Material)
			{
				if (Ref<Material> material = manager.GetAsset<Material>(handle))
					return material;
			}
			return manager.GetAsset<Material>(BuiltinAssets::DefaultMaterial);
		}

		bool Declares(const Material& material, std::string_view name)
		{
			const Ref<SurfaceShader> shader = MaterialParameters::FindShader(material.GetProperties().Shader);
			return shader && shader->FindProperty(name);
		}

		Result<std::string> ReadName(Arguments arguments, std::string_view method)
		{
			if (arguments.empty() || arguments[0].GetType() != ValueType::String)
				return Error("{}: Name must be a string", method);
			return arguments[0].GetString();
		}

		Result<MeshRendererComponent*> RequireRenderer(Scene& scene, entt::entity handle, std::string_view method)
		{
			Entity entity(handle, &scene);
			if (!entity || !entity.HasComponent<MeshRendererComponent>())
				return Error("{}: the entity has no MeshRenderer", method);
			return &entity.GetComponent<MeshRendererComponent>();
		}

		Result<Value> InvokeSet(Scene& scene, entt::entity handle, Arguments arguments)
		{
			constexpr std::string_view Method = "MeshRenderer.SetMaterialParameter";
			Result<std::string> name = ReadName(arguments, Method);
			if (name.IsError())
				return Error(name.GetError());
			Result<MeshRendererComponent*> renderer = RequireRenderer(scene, handle, Method);
			if (renderer.IsError())
				return Error(renderer.GetError());
			ScriptSystem* scripts = scene.GetSystem<ScriptSystem>();
			if (!scripts)
				return Error("{} needs a running scene (material instances belong to it)", Method);

			const Value value = arguments.size() > 1 ? arguments[1] : Value();
			Entity entity(handle, &scene);
			// Every slot whose shader declares the name is checked on a copy first: an invalid value (for any
			// of them) changes nothing and makes no instance.
			std::vector<size_t> declaring;
			const size_t slots = CountSlots(**renderer);
			for (size_t slot = 0; slot < slots; slot++)
			{
				const Ref<Material> shown = SlotMaterial(**renderer, slot);
				if (!shown || !Declares(*shown, *name))
					continue;
				MaterialProperties properties = shown->GetProperties();
				if (Result<void> set = MaterialParameters::Set(properties, *name, value); set.IsError())
					return Error("{}: {}", Method, set.GetError());
				declaring.push_back(slot);
			}
			if (declaring.empty())
				return Error("{}: no material of the renderer has a surface shader with the property '{}'", Method, *name);

			for (size_t slot : declaring)
			{
				const AssetHandle instance = scripts->GetMaterials().GetInstance(entity, slot);
				Ref<Material> material = AssetManager::GetAsset<Material>(instance);
				if (!material)
					return Error("{}: the material instance of slot {} could not be made", Method, slot + 1);
				MaterialProperties properties = material->GetProperties();
				if (Result<void> set = MaterialParameters::Set(properties, *name, value); set.IsError())
					return Error("{}: {}", Method, set.GetError());
				material->GetProperties() = std::move(properties);
				AssetManager::GetActive().MarkAssetModified(instance);
			}
			return Value();
		}

		// The value of a property in the first slot that declares it.
		Result<std::pair<Value, SurfacePropertyType>> Lookup(Scene& scene, entt::entity handle, Arguments arguments, std::string_view method)
		{
			Result<std::string> name = ReadName(arguments, method);
			if (name.IsError())
				return Error(name.GetError());
			Result<MeshRendererComponent*> renderer = RequireRenderer(scene, handle, method);
			if (renderer.IsError())
				return Error(renderer.GetError());
			const size_t slots = CountSlots(**renderer);
			for (size_t slot = 0; slot < slots; slot++)
			{
				const Ref<Material> material = SlotMaterial(**renderer, slot);
				if (!material || !Declares(*material, *name))
					continue;
				Result<Value> value = MaterialParameters::Get(material->GetProperties(), *name);
				if (value.IsError())
					return Error("{}: {}", method, value.GetError());
				const Ref<SurfaceShader> shader = MaterialParameters::FindShader(material->GetProperties().Shader);
				return std::pair<Value, SurfacePropertyType>(std::move(*value), shader->FindProperty(*name)->Type);
			}
			return Error("{}: no material of the renderer has a surface shader with the property '{}'", method, *name);
		}

		Result<Value> InvokeGetFloat(Scene& scene, entt::entity handle, Arguments arguments)
		{
			constexpr std::string_view Method = "MeshRenderer.GetMaterialFloat";
			Result<std::pair<Value, SurfacePropertyType>> found = Lookup(scene, handle, arguments, Method);
			if (found.IsError())
				return Error(found.GetError());
			if (found->second != SurfacePropertyType::Float)
				return Error("{}: the property is a {} (use GetMaterialVector, GetMaterialColor or GetMaterialTexture)", Method, SurfacePropertyTypeToString(found->second));
			return found->first;
		}

		Result<Value> InvokeGetVector(Scene& scene, entt::entity handle, Arguments arguments)
		{
			constexpr std::string_view Method = "MeshRenderer.GetMaterialVector";
			Result<std::pair<Value, SurfacePropertyType>> found = Lookup(scene, handle, arguments, Method);
			if (found.IsError())
				return Error(found.GetError());
			const Value& value = found->first;
			switch (found->second)
			{
				case SurfacePropertyType::Float: return Value::Vec4(glm::vec4(static_cast<float>(value.GetFloat()), 0.0f, 0.0f, 0.0f));
				case SurfacePropertyType::Float2: return Value::Vec4(glm::vec4(value.GetVec2(), 0.0f, 0.0f));
				case SurfacePropertyType::Float3: return Value::Vec4(glm::vec4(value.GetVec3(), 0.0f));
				case SurfacePropertyType::Float4:
				case SurfacePropertyType::Color: return Value::Vec4(value.GetVec4());
				case SurfacePropertyType::Texture: break;
			}
			return Error("{}: the property is a texture (use GetMaterialTexture)", Method);
		}

		Result<Value> InvokeGetColor(Scene& scene, entt::entity handle, Arguments arguments)
		{
			constexpr std::string_view Method = "MeshRenderer.GetMaterialColor";
			Result<std::pair<Value, SurfacePropertyType>> found = Lookup(scene, handle, arguments, Method);
			if (found.IsError())
				return Error(found.GetError());
			if (found->second != SurfacePropertyType::Color && found->second != SurfacePropertyType::Float4)
				return Error("{}: the property is a {} (use GetMaterialFloat, GetMaterialVector or GetMaterialTexture)", Method, SurfacePropertyTypeToString(found->second));
			return Value::Color4(found->first.GetVec4());
		}

		Result<Value> InvokeGetTexture(Scene& scene, entt::entity handle, Arguments arguments)
		{
			constexpr std::string_view Method = "MeshRenderer.GetMaterialTexture";
			Result<std::pair<Value, SurfacePropertyType>> found = Lookup(scene, handle, arguments, Method);
			if (found.IsError())
				return Error(found.GetError());
			if (found->second != SurfacePropertyType::Texture)
				return Error("{}: the property is a {} (use GetMaterialFloat, GetMaterialVector or GetMaterialColor)", Method, SurfacePropertyTypeToString(found->second));
			return found->first;
		}

		void AddMethod(std::string name, std::string description, std::vector<MethodParameter> parameters, ValueType returnType, decltype(MethodInfo::Invoke) invoke)
		{
			MethodInfo method;
			method.Name = std::move(name);
			method.Description = std::move(description);
			method.Parameters = std::move(parameters);
			method.ReturnType = returnType;
			method.Invoke = std::move(invoke);
			const bool added = ComponentRegistry::AddMethod(entt::type_hash<MeshRendererComponent>::value(), std::move(method));
			MP_CORE_ASSERT(added, "RegisterMaterialMethods: MeshRenderer is not registered");
		}

	}

	void RegisterMaterialMethods()
	{
		AddMethod("SetMaterialParameter",
			"Sets a surface shader property on this renderer's own material instance (made on first use) of every slot whose shader declares it; nil resets it to the default. Play mode only.",
			{ { "Name", ValueType::String }, { "Value", ValueType::None } }, ValueType::None, InvokeSet);
		AddMethod("GetMaterialFloat", "The value of a float surface shader property (the first slot that declares it).", { { "Name", ValueType::String } }, ValueType::Float, InvokeGetFloat);
		AddMethod("GetMaterialVector", "A float, float2, float3, float4 or color surface shader property as a Vec4 (missing components 0).", { { "Name", ValueType::String } }, ValueType::Vec4, InvokeGetVector);
		AddMethod("GetMaterialColor", "The value of a color (or float4) surface shader property.", { { "Name", ValueType::String } }, ValueType::Color4, InvokeGetColor);
		AddMethod("GetMaterialTexture", "The texture of a texture surface shader property (an asset with id 0 when it has none).", { { "Name", ValueType::String } }, ValueType::Asset, InvokeGetTexture);
	}

}
