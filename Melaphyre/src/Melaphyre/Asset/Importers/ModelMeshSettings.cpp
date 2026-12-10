#include "mppch.h"
#include "ModelMeshSettings.h"

#include "Melaphyre/Asset/Importers/AssetImporter.h"
#include "Melaphyre/Asset/Mesh/MeshSimplifier.h"

#include <charconv>
#include <cmath>

namespace Melaphyre {

	namespace {

		constexpr std::string_view KeyPrefix = "Mesh";
		constexpr std::string_view LevelSeparator = "@LOD";
		constexpr int64_t MaxTrianglesLimit = 100'000'000;
		// A budget missed by more than this is worth a warning.
		constexpr double BudgetTolerance = 1.1;

		// A whole number without a sign or leading zeros.
		template<typename T>
		bool ParseNumber(std::string_view text, T& value)
		{
			if (text.empty() || (text.size() > 1 && text.front() == '0'))
				return false;
			const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
			return error == std::errc() && end == text.data() + text.size();
		}

	}

	ModelMeshSettings ModelMeshSettings::From(const ImportSettings& settings)
	{
		ModelMeshSettings result;
		result.MaxTriangles = static_cast<uint32_t>(std::clamp<int64_t>(settings.GetInt("MaxTriangles", 0), 0, MaxTrianglesLimit));
		result.LODLevels = static_cast<uint32_t>(std::clamp<int64_t>(settings.GetInt("LODLevels", 0), 0, MaxLODLevels));
		result.LODReduction = static_cast<float>(std::clamp(settings.GetFloat("LODReduction", 0.5), 0.05, 0.95));
		return result;
	}

	void ModelMeshSettings::AddToSchema(ImportSettingsSchema& schema)
	{
		schema.push_back(ImportSettingInfo::MakeInt("MaxTriangles", 0, 0, MaxTrianglesLimit, "Meshes with more triangles are simplified to about this many (0: no limit)"));
		schema.push_back(ImportSettingInfo::MakeInt("LODLevels", 0, 0, MaxLODLevels, "Simplified versions made of each mesh; a placed model shows them at a distance through a LOD group (0: none)"));
		schema.push_back(ImportSettingInfo::MakeFloat("LODReduction", 0.5, 0.05, 0.95, "The part of the triangles each of those levels keeps of the level before it"));
	}

	std::string ModelMeshSettings::MakeKey(size_t mesh, uint32_t level)
	{
		return level == 0 ? fmt::format("{}{}", KeyPrefix, mesh) : fmt::format("{}{}{}{}", KeyPrefix, mesh, LevelSeparator, level);
	}

	std::optional<ModelMeshSettings::MeshKey> ModelMeshSettings::ParseKey(std::string_view key) const
	{
		if (!key.starts_with(KeyPrefix))
			return std::nullopt;
		key.remove_prefix(KeyPrefix.size());
		const size_t separator = key.find(LevelSeparator);
		MeshKey result;
		if (!ParseNumber(key.substr(0, separator), result.Mesh))
			return std::nullopt;
		if (separator == std::string_view::npos)
			return result;
		if (!ParseNumber(key.substr(separator + LevelSeparator.size()), result.Level) || result.Level < 1 || result.Level > LODLevels)
			return std::nullopt;
		return result;
	}

	void ModelMeshSettings::AddEntries(std::vector<SubAssetEntry>& entries, size_t mesh, const std::string& name) const
	{
		entries.push_back({ MakeKey(mesh), name, AssetType::StaticMesh, 0 });
		for (uint32_t level = 1; level <= LODLevels; level++)
			entries.push_back({ MakeKey(mesh, level), fmt::format("{}_LOD{}", name, level), AssetType::StaticMesh, 0 });
	}

	std::vector<AssetHandle> ModelMeshSettings::FindLevels(const std::vector<SubAssetEntry>& entries, size_t mesh) const
	{
		std::vector<AssetHandle> handles;
		for (uint32_t level = 1; level <= LODLevels; level++)
		{
			const std::string key = MakeKey(mesh, level);
			const auto entry = std::find_if(entries.begin(), entries.end(), [&key](const SubAssetEntry& candidate) { return candidate.Key == key; });
			if (entry != entries.end())
				handles.push_back(entry->Handle);
		}
		return handles;
	}

	MeshData ModelMeshSettings::Reduce(MeshData mesh, uint32_t level, std::string_view name, ImportContext& context) const
	{
		const uint32_t triangles = mesh.GetTriangleCount();
		if (MaxTriangles > 0 && triangles > MaxTriangles)
		{
			mesh = MeshSimplifier::Simplify(mesh, MaxTriangles);
			if (mesh.GetTriangleCount() > MaxTriangles * BudgetTolerance)
				context.Warn("mesh \"{}\": its {} triangles could only be reduced to {} (MaxTriangles is {})", name, triangles, mesh.GetTriangleCount(), MaxTriangles);
			else
				context.Info("mesh \"{}\": reduced from {} to {} triangles", name, triangles, mesh.GetTriangleCount());
		}
		if (level > 0)
		{
			const double kept = std::pow(static_cast<double>(LODReduction), static_cast<double>(level));
			mesh = MeshSimplifier::Simplify(mesh, std::max(static_cast<uint32_t>(mesh.GetTriangleCount() * kept), 1u));
		}
		return mesh;
	}

}
