#include "LightingPanel.h"

#include "Editor/EditorContext.h"
#include "UI/EditorUI.h"
#include "UI/Icons.h"
#include "UI/Theme.h"
#include "UI/Widgets.h"

#include "Melaphyre/Reflection/Reflection.h"
#include "Melaphyre/Scene/Components.h"
#include "Melaphyre/Scene/Entity.h"
#include "Melaphyre/Scene/Scene.h"

#include <spdlog/fmt/fmt.h>

#include <optional>
#include <span>
#include <string>

namespace Melaphyre {

	namespace {

		template<typename T>
		UUID FindFirstActive(const Scene& scene)
		{
			for (const Entity& entity : scene.GetEntitiesInHierarchyOrder())
			{
				if (entity.HasComponent<T>() && entity.IsActiveInHierarchy())
					return entity.GetUUID();
			}
			return 0;
		}

	}

	LightingPanel::LightingPanel(EditorUI& ui)
		: EditorPanel(ui, "Lighting", "Lighting", Icons::Sun, false), m_Fields(ui)
	{
	}

	void LightingPanel::DrawComponentFields(const char* component, UUID id)
	{
		Scene& scene = GetUI().GetEditor().GetActiveScene();
		const Entity entity = scene.GetEntityByUUID(id);
		const ComponentInfo* info = ComponentRegistry::Find(component);
		if (!entity || !info)
			return;
		const void* data = info->GetConst(scene.GetRegistry(), entity.GetHandle());
		if (!data)
			return;
		ImGui::TextDisabled("On '%s'", entity.GetName().c_str());
		ImGui::SameLine();
		if (ImGui::SmallButton(fmt::format("Select##{}", component).c_str()))
			GetUI().SelectEntities({ id });
		// Scoped to the entity too: when another entity becomes the first active one mid-drag, the drag does
		// not continue on it.
		ImGui::PushID(component);
		ImGui::PushID(static_cast<int>(static_cast<uint64_t>(id) ^ (static_cast<uint64_t>(id) >> 32)));
		if (Widgets::BeginProperties("fields"))
		{
			for (const FieldInfo& field : info->Fields)
			{
				if (field.HasFlag(FieldFlags::Hidden) || field.HasFlag(FieldFlags::RuntimeOnly))
					continue;
				const Value value = field.Get(data);
				if (std::optional<FieldEdit> edit = m_Fields.DrawRow(field, std::span<const Value>(&value, 1), false))
				{
					const std::string pointer = edit->Pointer.empty() ? field.Name : fmt::format("{}/{}", field.Name, edit->Pointer);
					GetUI().Enqueue("component.setField", Json{ { "entities", Json::array({ std::to_string(static_cast<uint64_t>(id)) }) }, { "component", component }, { "field", pointer }, { "value", edit->Value } }, edit->MergeKey);
				}
			}
			Widgets::EndProperties();
		}
		ImGui::PopID();
		ImGui::PopID();
	}

	void LightingPanel::OnDraw()
	{
		Scene& scene = GetUI().GetEditor().GetActiveScene();
		Widgets::SectionTitle("Environment");
		const UUID sky = FindFirstActive<SkyLightComponent>(scene);
		if (sky != 0)
			DrawComponentFields("SkyLight", sky);
		else if (ImGui::Button(fmt::format("{}  Create Sky Light", Icons::Sky).c_str()))
			GetUI().Enqueue("entity.create", Json{ { "preset", "SkyLight" }, { "select", true } });
		if (GetUI().GetPreferences().PolyHavenEnabled && ImGui::Button(fmt::format("{}  Browse Poly Haven...", Icons::Hdri).c_str()))
			GetUI().ShowWindow("PolyHaven");

		ImGui::Spacing();
		Widgets::SectionTitle("Fog");
		const UUID fog = FindFirstActive<FogComponent>(scene);
		if (fog != 0)
			DrawComponentFields("Fog", fog);
		else if (ImGui::Button(fmt::format("{}  Create Fog", Icons::Fog).c_str()))
			GetUI().Enqueue("entity.create", Json{ { "preset", "Fog" }, { "select", true } });

		ImGui::Spacing();
		Widgets::SectionTitle("Post-processing");
		const UUID post = FindFirstActive<PostProcessComponent>(scene);
		if (post != 0)
			DrawComponentFields("PostProcess", post);
		else if (ImGui::Button(fmt::format("{}  Create Post-processing", Icons::PostProcess).c_str()))
			GetUI().Enqueue("entity.create", Json{ { "preset", "PostProcess" }, { "select", true } });
		// Merge sessions of fields that went away (another entity, a removed component) end.
		m_Fields.EndFrame();
	}

}
