#pragma once

#include "Melaphyre/Core/Result.h"
#include "Melaphyre/Renderer/ShaderTable.h"

#include <nvrhi/nvrhi.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Melaphyre {

	class GraphicsDevice;

	// A preprocessor define that selects a shader permutation. A define without a value means "1".
	struct ShaderDefine
	{
		std::string_view Name;
		std::string_view Value;

		constexpr ShaderDefine(std::string_view name, std::string_view value = "1")
			: Name(name), Value(value)
		{
		}
	};

	// Looks up embedded shaders by name, stage and permutation and creates their NVRHI shader objects
	// once (Docs/Design/Renderer-RHI.md §13.6). Built from the engine table plus optional extra tables
	// (tests, the editor). Main thread only. Every handle it holds must be released before the device
	// is destroyed: destroy the library first, or call Clear().
	class ShaderLibrary
	{
	public:
		ShaderLibrary(GraphicsDevice& device, std::vector<std::span<const ShaderTableEntry>> tables);
		~ShaderLibrary() = default;

		ShaderLibrary(const ShaderLibrary&) = delete;
		ShaderLibrary& operator=(const ShaderLibrary&) = delete;

		// The shader object, created on first use. Null (with an error logged) when no entry matches;
		// requesting a permutation the manifest does not declare is a programmer error.
		nvrhi::ShaderHandle GetShader(std::string_view name, nvrhi::ShaderType stage, std::span<const ShaderDefine> defines = {});
		// The embedded entry, or null. `permutationKey` is canonical (MakePermutationKey()).
		const ShaderTableEntry* FindEntry(std::string_view name, nvrhi::ShaderType stage, std::string_view permutationKey) const;

		std::span<const ShaderTableEntry* const> GetEntries() const { return m_Entries; }
		// Releases every shader object (the entries stay).
		void Clear();

		// The canonical permutation key of a set of defines, as the build computes it: "NAME=VALUE"
		// pairs (an empty value means 1) sorted in byte order and joined with ','. "" for no defines.
		static std::string MakePermutationKey(std::span<const ShaderDefine> defines);
		// Checks a table: SPIR-V magic number, whole 32-bit words, 4-byte alignment, a valid stage and no
		// duplicate (name, stage, permutation).
		static Result<void> ValidateTable(std::span<const ShaderTableEntry> table);
	private:
		struct CachedShader
		{
			const ShaderTableEntry* Entry = nullptr;
			nvrhi::ShaderHandle Shader;
		};

		static uint64_t HashKey(std::string_view name, nvrhi::ShaderType stage, std::string_view permutationKey);
		CachedShader* FindCached(std::string_view name, nvrhi::ShaderType stage, std::string_view permutationKey);
	private:
		GraphicsDevice& m_Device;
		std::vector<const ShaderTableEntry*> m_Entries;
		// FNV-1a of (name, stage, key) -> entries with that hash (compared by value on lookup).
		std::unordered_map<uint64_t, std::vector<CachedShader>> m_Index;
	};

	std::string_view ShaderTypeToString(nvrhi::ShaderType stage);

}
