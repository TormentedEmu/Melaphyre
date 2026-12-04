#include "mppch.h"
#include "ShaderLibrary.h"

#include "Melaphyre/Core/Hash.h"
#include "Melaphyre/Renderer/GpuGuard.h"
#include "Melaphyre/Renderer/GraphicsDevice.h"

#include <set>
#include <tuple>

namespace Melaphyre {

	namespace {

		constexpr uint32_t SpirvMagicNumber = 0x07230203;

	}

	std::string_view ShaderTypeToString(nvrhi::ShaderType stage)
	{
		switch (stage)
		{
			case nvrhi::ShaderType::Vertex: return "VS";
			case nvrhi::ShaderType::Pixel: return "PS";
			case nvrhi::ShaderType::Compute: return "CS";
			case nvrhi::ShaderType::Geometry: return "GS";
			case nvrhi::ShaderType::Hull: return "HS";
			case nvrhi::ShaderType::Domain: return "DS";
			default: return "unknown stage";
		}
	}

	ShaderLibrary::ShaderLibrary(GraphicsDevice& device, std::vector<std::span<const ShaderTableEntry>> tables)
		: m_Device(device)
	{
		for (const std::span<const ShaderTableEntry>& table : tables)
		{
			for (const ShaderTableEntry& entry : table)
			{
				if (FindCached(entry.Name, entry.Stage, entry.PermutationKey))
				{
					MP_CORE_ERROR("Shader '{}' ({}, permutation '{}') is embedded twice; the copy from '{}' is ignored", entry.Name, ShaderTypeToString(entry.Stage), entry.PermutationKey, entry.SourcePath);
					continue;
				}
				m_Entries.push_back(&entry);
				m_Index[HashKey(entry.Name, entry.Stage, entry.PermutationKey)].push_back({ &entry, nullptr });
			}
		}
	}

	nvrhi::ShaderHandle ShaderLibrary::GetShader(std::string_view name, nvrhi::ShaderType stage, std::span<const ShaderDefine> defines)
	{
		const std::string key = MakePermutationKey(defines);
		CachedShader* cached = FindCached(name, stage, key);
		if (!cached)
		{
			MP_CORE_ERROR("Shader '{}' ({}) has no permutation '{}'; declare it in the shader manifest", name, ShaderTypeToString(stage), key);
			return nullptr;
		}
		if (cached->Shader)
			return cached->Shader;

		const ShaderTableEntry& entry = *cached->Entry;
		nvrhi::ShaderDesc desc;
		desc.setShaderType(stage).setDebugName(key.empty() ? fmt::format("{} {}", name, ShaderTypeToString(stage)) : fmt::format("{} {} [{}]", name, ShaderTypeToString(stage), key));
		RunGpuWork(m_Device, "ShaderLibrary::GetShader", [&]() {
			cached->Shader = m_Device.GetDevice()->createShader(desc, entry.Spirv.data(), entry.Spirv.size());
		});
		if (!cached->Shader)
			MP_CORE_ERROR("Cannot create the shader '{}' ({}, permutation '{}', from {})", name, ShaderTypeToString(stage), key, entry.SourcePath);
		return cached->Shader;
	}

	const ShaderTableEntry* ShaderLibrary::FindEntry(std::string_view name, nvrhi::ShaderType stage, std::string_view permutationKey) const
	{
		const auto bucket = m_Index.find(HashKey(name, stage, permutationKey));
		if (bucket == m_Index.end())
			return nullptr;
		for (const CachedShader& cached : bucket->second)
		{
			if (cached.Entry->Name == name && cached.Entry->Stage == stage && cached.Entry->PermutationKey == permutationKey)
				return cached.Entry;
		}
		return nullptr;
	}

	void ShaderLibrary::Clear()
	{
		for (auto& [hash, bucket] : m_Index)
		{
			for (CachedShader& cached : bucket)
				cached.Shader = nullptr;
		}
	}

	std::string ShaderLibrary::MakePermutationKey(std::span<const ShaderDefine> defines)
	{
		std::vector<std::string> pairs;
		pairs.reserve(defines.size());
		for (const ShaderDefine& define : defines)
			pairs.push_back(fmt::format("{}={}", define.Name, define.Value.empty() ? std::string_view("1") : define.Value));
		std::sort(pairs.begin(), pairs.end());

		std::string key;
		for (const std::string& pair : pairs)
		{
			if (!key.empty())
				key += ',';
			key += pair;
		}
		return key;
	}

	Result<void> ShaderLibrary::ValidateTable(std::span<const ShaderTableEntry> table)
	{
		std::set<std::tuple<std::string_view, nvrhi::ShaderType, std::string_view>> keys;
		for (const ShaderTableEntry& entry : table)
		{
			const std::string_view stage = ShaderTypeToString(entry.Stage);
			if (entry.Name.empty())
				return Error("a shader from '{}' has no name", entry.SourcePath);
			if (entry.Stage == nvrhi::ShaderType::None)
				return Error("shader '{}' has no stage", entry.Name);
			if (entry.Spirv.size() < sizeof(uint32_t) || entry.Spirv.size() % sizeof(uint32_t) != 0)
				return Error("shader '{}' ({}): {} bytes of SPIR-V is not a whole number of words", entry.Name, stage, entry.Spirv.size());
			if (reinterpret_cast<uintptr_t>(entry.Spirv.data()) % alignof(uint32_t) != 0)
				return Error("shader '{}' ({}): the SPIR-V is not 4-byte aligned", entry.Name, stage);

			uint32_t magic = 0;
			std::memcpy(&magic, entry.Spirv.data(), sizeof(magic));
			if (magic != SpirvMagicNumber)
				return Error("shader '{}' ({}): not SPIR-V (magic number 0x{:08X})", entry.Name, stage, magic);
			if (!keys.emplace(entry.Name, entry.Stage, entry.PermutationKey).second)
				return Error("shader '{}' ({}, permutation '{}') appears twice", entry.Name, stage, entry.PermutationKey);
		}
		return {};
	}

	uint64_t ShaderLibrary::HashKey(std::string_view name, nvrhi::ShaderType stage, std::string_view permutationKey)
	{
		const std::string_view separator("\0", 1);
		uint64_t hash = Hash::FNV1a64(name);
		hash = Hash::FNV1a64(separator, hash);
		hash = Hash::FNV1a64(ShaderTypeToString(stage), hash);
		hash = Hash::FNV1a64(separator, hash);
		return Hash::FNV1a64(permutationKey, hash);
	}

	ShaderLibrary::CachedShader* ShaderLibrary::FindCached(std::string_view name, nvrhi::ShaderType stage, std::string_view permutationKey)
	{
		const auto bucket = m_Index.find(HashKey(name, stage, permutationKey));
		if (bucket == m_Index.end())
			return nullptr;
		for (CachedShader& cached : bucket->second)
		{
			if (cached.Entry->Name == name && cached.Entry->Stage == stage && cached.Entry->PermutationKey == permutationKey)
				return &cached;
		}
		return nullptr;
	}

}
