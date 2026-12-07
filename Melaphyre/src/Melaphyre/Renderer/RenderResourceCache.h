#pragma once

#include "Melaphyre/Asset/Asset.h"
#include "Melaphyre/Asset/Material.h"
#include "Melaphyre/Asset/SurfaceShader.h"
#include "Melaphyre/Core/Base.h"
#include "Melaphyre/Math/Geometry.h"
#include "Melaphyre/Renderer/IBLProcessor.h"

#include <nvrhi/nvrhi.h>

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Melaphyre {

	class AssetManagerBase;
	class Font;
	class RendererContext;
	class Skeleton;
	class Texture2D;
	enum class AssetEvent : uint8_t;

	struct GpuSubmesh
	{
		uint32_t IndexOffset = 0;
		uint32_t IndexCount = 0;
		uint32_t BaseVertex = 0;
		AABB Bounds;
	};

	// The bytes per vertex of GpuMesh::Attributes: float3 normal, float4 tangent, float2 uv0, float2 uv1,
	// half4 colour.
	inline constexpr uint32_t AttributeStride = 52;

	// The GPU copy of a StaticMesh (Docs/Design/SceneRenderer.md §9.1): positions (stream 0), the other
	// attributes interleaved (stream 1, AttributeStride bytes), 16- or 32-bit indices relative to each
	// submesh's base vertex. Skinned meshes (Docs/Design/Animation.md §8.1) add a skin buffer (per vertex
	// four u16 joints and four unorm16 weights), and their position and attribute buffers can be read as
	// raw buffers by the skinning shader.
	struct GpuMesh
	{
		nvrhi::BufferHandle Positions;
		nvrhi::BufferHandle Attributes;
		nvrhi::BufferHandle Indices;
		nvrhi::BufferHandle Skin; // skinned meshes only
		nvrhi::Format IndexFormat = nvrhi::Format::R32_UINT;
		std::vector<GpuSubmesh> Submeshes;
		AABB Bounds;
		std::vector<AABB> JointBounds; // skinned meshes only: bind-pose bounds per joint (culling)
		std::string Name;
		uint64_t Version = 0;
		uint64_t Generation = 0; // unique per build: a stable sort key (instanced draws)
		uint32_t VertexCount = 0;
		uint32_t JointCount = 0; // skinned meshes only: the joints the vertices refer to

		bool IsSkinned() const { return Skin != nullptr; }
	};

	// A surface shader's pixel programs as shader objects (Docs/Design/Materials.md §5), by SurfaceProgram.
	struct GpuSurfaceShader
	{
		std::array<nvrhi::ShaderHandle, SurfaceProgramCount> Programs;
		uint64_t Version = 0;

		nvrhi::IShader* Get(SurfaceProgram program) const { return Programs[static_cast<size_t>(program)]; }
	};

	// The textures a material binds: the five PBR maps, then the four surface shader textures.
	inline constexpr size_t GpuMaterialTextureCount = 9;

	// A material's constant buffers and binding set (space 2), plus what pipeline selection needs.
	struct GpuMaterial
	{
		nvrhi::BufferHandle Constants;
		nvrhi::BufferHandle SurfaceConstants; // the surface shader's parameters (null: the shared zero buffer)
		nvrhi::BindingSetHandle BindingSet;
		MaterialAlphaMode AlphaMode = MaterialAlphaMode::Opaque;
		MaterialShadingModel ShadingModel = MaterialShadingModel::Lit;
		bool DoubleSided = false;
		bool Magenta = false;                     // the surface shader is missing or broken
		const GpuSurfaceShader* Surface = nullptr; // null: the engine's shaders
		AssetHandle SurfaceHandle = 0;             // the material's surface shader asset (0 = none)
		uint64_t SurfaceVersion = 0;               // that asset's version when the material was built
		uint64_t Generation = 0;                   // unique per build: a stable sort key
		uint64_t Version = 0;
		AssetHandle Handle = 0;
		std::array<AssetHandle, GpuMaterialTextureCount> TextureHandles = { 0, 0, 0, 0, 0, 0, 0, 0, 0 }; // UUID() would be random
		std::array<uint64_t, GpuMaterialTextureCount> TextureGenerations = {};
		uint64_t ValidatedFrame = 0;
	};

	struct GpuEnvironment
	{
		EnvironmentLighting Lighting;
		uint64_t Version = 0;
		uint64_t Generation = 0; // unique per build (binding sets compare it, not the address)
	};

	// A font's SDF atlas (R8_UNORM) and the CPU metrics for text layout.
	struct GpuFont
	{
		Ref<Font> Source;
		nvrhi::TextureHandle Atlas;
		uint64_t Version = 0;
	};

	// A texture's GPU image for 2D drawing (sprites, UI images), which picks its own clamped samplers.
	struct GpuTextureView
	{
		nvrhi::ITexture* Texture = nullptr;
		bool PointFilter = false; // the texture's Filter import setting is Point
		uint64_t Generation = 0;  // unique per build (binding sets compare it, not the address)
	};

	// What scene extraction needs from the GPU cache; RenderScene tests implement it without a GPU.
	class IRenderResourceProvider
	{
	public:
		virtual ~IRenderResourceProvider() = default;

		// Null for a missing, failed or empty mesh (reported once per handle).
		virtual const GpuMesh* GetMesh(AssetHandle handle) = 0;
		// A missing material (or handle 0) is the default material; null only when not even the default
		// material can be built (a GPU failure).
		virtual const GpuMaterial* GetMaterial(AssetHandle handle) = 0;
		// The CPU skeleton of a skinned renderer (its inverse bind matrices); null when missing. The default
		// asks the active asset manager.
		virtual Ref<Skeleton> GetSkeleton(AssetHandle handle);
	};

	// GPU resources of assets, created lazily from the CPU assets and keyed by handle and asset version
	// (§9). Uploads (buffers, texture mips, environment processing) are recorded into an upload command
	// list that Flush() executes; callers flush before executing work that uses the resources. Entries
	// are rebuilt when the asset version changes, dropped on AssetEvent::Reloaded/Removed, and the whole
	// cache is cleared when another asset manager becomes active. Missing assets fall back to defaults
	// and are reported once. Main thread only.
	class RenderResourceCache final : public IRenderResourceProvider
	{
	public:
		explicit RenderResourceCache(RendererContext& context);
		~RenderResourceCache() override;

		RenderResourceCache(const RenderResourceCache&) = delete;
		RenderResourceCache& operator=(const RenderResourceCache&) = delete;

		// Applies asset events and asset manager changes; call before looking up resources each frame.
		void BeginFrame();

		const GpuMesh* GetMesh(AssetHandle handle) override;
		const GpuMaterial* GetMaterial(AssetHandle handle) override;
		const GpuMaterial* GetDefaultMaterial();
		// Null when the environment is missing or failed (reported once): no image-based lighting.
		const GpuEnvironment* GetEnvironment(AssetHandle handle);
		// 0 = the built-in Inter font; a missing font falls back to Inter (reported once).
		const GpuFont* GetFont(AssetHandle handle);
		// A missing or failed texture (reported once) has a null Texture: 2D drawing uses white instead.
		GpuTextureView GetTextureView(AssetHandle handle);

		// Executes the recorded uploads, if any. False when the submission failed.
		bool Flush();
		// Drops every entry (GPU objects live on until the GPU no longer uses them).
		void Clear();

		size_t GetMeshCount() const { return m_Meshes.size(); }
		size_t GetTextureCount() const { return m_Textures.size(); }
		size_t GetMaterialCount() const { return m_Materials.size(); }
		size_t GetSurfaceShaderCount() const { return m_SurfaceShaders.size(); }
		size_t GetEnvironmentCount() const { return m_Environments.size(); }
		uint64_t GetUploadCount() const { return m_UploadCount; }

		// Tests: decode block-compressed textures on the CPU as on a GPU without BC support (textures
		// uploaded afterwards).
		static void SetForceCpuBlockDecode(bool force);
	private:
		struct TextureEntry
		{
			nvrhi::TextureHandle Texture;
			nvrhi::ISampler* Sampler = nullptr;
			uint64_t Generation = 0;
			uint64_t Version = 0;
			bool PointFilter = false;
		};

		template<typename T>
		static void Retire(std::unordered_map<AssetHandle, Scope<T>>& entries, std::vector<Scope<T>>& retired, AssetHandle handle)
		{
			if (const auto found = entries.find(handle); found != entries.end())
			{
				retired.push_back(std::move(found->second));
				entries.erase(found);
			}
		}

		void OnAssetEvent(AssetEvent event, AssetHandle handle);
		void AttachToActiveManager();
		void Invalidate(AssetHandle handle);
		bool ReportOnce(AssetHandle handle);
		// The asset's first import runs on an import worker (a placeholder is used meanwhile).
		static bool IsImporting(AssetHandle handle);
		// Warns about a material's problems ("; "-joined) when they differ from what was last reported.
		void ReportChanged(AssetHandle handle, const std::string& problems);
		bool HasFailed(AssetHandle handle, uint64_t version) const;
		void RecordFailure(AssetHandle handle);
		nvrhi::ICommandList* GetUploadList();

		bool BuildMesh(AssetHandle handle, GpuMesh& mesh);
		const TextureEntry* GetTexture(AssetHandle handle);
		bool BuildTexture(AssetHandle handle, TextureEntry& entry);
		// A texture whose mip levels are stored (block-compressed textures), uploaded as they are or, when the
		// GPU cannot sample the block format, decoded to RGBA8 first.
		bool BuildStoredTexture(AssetHandle handle, Texture2D& texture, TextureEntry& entry);
		bool BuildMaterial(AssetHandle handle, const MaterialProperties& properties, GpuMaterial& material);
		// The GPU programs of a compiled surface shader; null (reported once) when they cannot be created.
		const GpuSurfaceShader* GetSurfaceShader(AssetHandle handle, const SurfaceShader& shader);
		void RetireSurfaceShader(AssetHandle handle);
		bool IsMaterialCurrent(GpuMaterial& material);
		const GpuMaterial* GetOrBuildMaterial(AssetHandle handle, const MaterialProperties& properties);
	private:
		RendererContext& m_Context;
		// Entries are heap objects: callers keep pointers for the whole frame. A rebuilt or invalidated
		// entry is retired (kept alive) until the next BeginFrame().
		std::unordered_map<AssetHandle, Scope<GpuMesh>> m_Meshes;
		std::unordered_map<AssetHandle, TextureEntry> m_Textures;
		std::unordered_map<AssetHandle, Scope<GpuMaterial>> m_Materials;
		std::unordered_map<AssetHandle, Scope<GpuEnvironment>> m_Environments;
		std::unordered_map<AssetHandle, Scope<GpuFont>> m_Fonts;
		std::unordered_map<AssetHandle, Scope<GpuSurfaceShader>> m_SurfaceShaders;
		std::vector<Scope<GpuMesh>> m_RetiredMeshes;
		std::vector<Scope<GpuMaterial>> m_RetiredMaterials;
		std::vector<Scope<GpuEnvironment>> m_RetiredEnvironments;
		std::vector<Scope<GpuFont>> m_RetiredFonts;
		std::vector<Scope<GpuSurfaceShader>> m_RetiredSurfaceShaders;
		std::unordered_set<AssetHandle> m_Reported;
		std::unordered_map<AssetHandle, uint64_t> m_ReportedProblems; // material -> hash of its last warning
		// Asset version whose GPU build failed: not retried until the asset changes.
		std::unordered_map<AssetHandle, uint64_t> m_FailedBuilds;
		std::vector<AssetHandle> m_Invalidated;

		AssetManagerBase* m_Manager = nullptr;
		std::weak_ptr<AssetManagerBase> m_ManagerRef;
		uint64_t m_ListenerID = 0;

		nvrhi::CommandListHandle m_UploadList;
		std::vector<uint8_t> m_Scratch;
		uint64_t m_Frame = 1;
		uint64_t m_UploadCount = 0;
	};

}
