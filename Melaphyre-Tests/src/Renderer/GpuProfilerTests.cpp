#include <doctest/doctest.h>

#include "Asset/AssetTestUtils.h"
#include "Debug/ProfilerTestUtils.h"
#include "Renderer/GpuTestEnvironment.h"
#include "Renderer/SceneRendererTestUtils.h"

#include "Melaphyre/Asset/BuiltinAssets.h"
#include "Melaphyre/Debug/ProfileAnalysis.h"
#include "Melaphyre/Debug/Profiler.h"
#include "Melaphyre/Particles/ParticleComponents.h"
#include "Melaphyre/Particles/ParticleSceneSystem.h"
#include "Melaphyre/Particles/ParticleSimulation.h"
#include "Melaphyre/Renderer/DemoScene.h"
#include "Melaphyre/Renderer/GpuProfiler.h"
#include "Melaphyre/Renderer/SceneRenderer.h"

#include <glm/gtc/matrix_transform.hpp>
#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

// GPU pass timings (Docs/Design/Profiler.md §5): every pass of a frame that renders a game view and an editor
// view gets a time, nested under its view, read back without stalls and delivered to the frame that recorded
// it. Skipped (with a message) on devices without timestamp queries.

namespace {

	// The profiler on, with the real clock (GPU timings do not use it), reset afterwards.
	struct ScopedProfiling
	{
		ScopedProfiling()
		{
			Profiler::Reset();
			Profiler::SetEnabled(true);
		}

		~ScopedProfiling() { Profiler::Reset(); }

		ScopedProfiling(const ScopedProfiling&) = delete;
		ScopedProfiling& operator=(const ScopedProfiling&) = delete;
	};

	bool TimestampsSupported(GraphicsDevice& device)
	{
		if (device.GetGpuProfiler().IsSupported())
			return true;
		MESSAGE("GPU pass timings are not available on this device: " << device.GetGpuProfiler().GetUnsupportedReason() << " (skipped)");
		return false;
	}

	// The scope names of a frame's GPU passes with their depths.
	std::vector<std::pair<std::string, uint16_t>> GpuPasses(const ProfileFrame& frame)
	{
		std::vector<std::pair<std::string, uint16_t>> passes;
		for (const ProfileGpuSample& sample : frame.Gpu)
			passes.emplace_back(Profiler::GetScopeInfo(sample.Scope).Name, sample.Depth);
		return passes;
	}

	// The passes nested under the top-level pass named `view`.
	std::set<std::string> PassesUnder(const ProfileFrame& frame, std::string_view view)
	{
		std::set<std::string> names;
		bool inside = false;
		for (const ProfileGpuSample& sample : frame.Gpu)
		{
			const std::string name = Profiler::GetScopeInfo(sample.Scope).Name;
			if (sample.Depth == 0)
			{
				inside = name == view;
				continue;
			}
			if (inside)
				names.insert(name);
		}
		return names;
	}

}

TEST_SUITE("GPU")
{
	TEST_CASE("GPU profiler: every pass of a game view and an editor view is timed under its view")
	{
		GpuTestScope gpu;
		if (!TimestampsSupported(gpu.GetDevice()))
			return;
		ScopedProfiling profiling;

		Ref<Scene> scene = CreateRendererDemoScene();
		Entity post = scene->FindEntityByName("Post Processing");
		REQUIRE(post);
		PostProcessComponent& settings = post.GetComponent<PostProcessComponent>();
		settings.AutoExposure = true;
		settings.BloomEnabled = true;
		settings.BloomIntensity = 0.2f;
		settings.FXAAEnabled = true;
		MaterialProperties glass;
		glass.AlphaMode = MaterialAlphaMode::Blend;
		glass.BaseColor = glm::vec4(0.4f, 0.6f, 1.0f, 0.4f);
		AddMesh(*scene, "Glass", BuiltinAssets::Quad, CreateMaterial(glass), glm::vec3(0.0f, 1.0f, 2.0f));
		Entity sparks = scene->CreateEntity("Sparks");
		sparks.GetTransform().Translation = glm::vec3(0.5f, 1.0f, 1.0f);
		ParticleSystemComponent& particles = sparks.AddComponent<ParticleSystemComponent>();
		particles.Texture = BuiltinAssets::White;
		particles.SimulationSpace = ParticleSimulationSpace::World;
		particles.RateOverTime = 0.0f;
		particles.StartLifetime = glm::vec2(100.0f);
		REQUIRE(ParticleSceneSystem::EnsureSimulation(sparks).Emit(particles, glm::translate(glm::mat4(1.0f), glm::vec3(0.5f, 1.0f, 1.0f)), 4) == 4);
		scene->UpdateWorldTransforms();

		SceneRenderer game({ .Width = 160, .Height = 90, .GameView = true, .DebugName = "Test Game View" });
		SceneRendererSpecification editorSpecification;
		editorSpecification.Width = 160;
		editorSpecification.Height = 90;
		editorSpecification.EditorView = true;
		editorSpecification.DebugName = "Test Scene View";
		SceneRenderer editor(editorSpecification);
		REQUIRE(game.IsReady());
		REQUIRE(editor.IsReady());
		std::vector<UUID> selection = { scene->FindEntityByName("Cube").GetUUID() };
		SceneRendererOptions editorOptions;
		editorOptions.Grid = true;
		editorOptions.Icons = true;
		editorOptions.Selection = selection;
		editorOptions.Wireframe = gpu.GetDevice().GetInfo().FillModeNonSolid;
		const glm::mat4 view = glm::lookAtRH(glm::vec3(0.0f, 6.0f, 9.0f), glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		const RenderCamera camera = RenderCamera::Perspective(view, glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);

		Profiler::BeginFrame();
		const uint64_t frameIndex = Profiler::GetCurrentFrameIndex();
		REQUIRE(game.Render(*scene));
		REQUIRE(editor.Render(*scene, camera, editorOptions));
		Profiler::EndFrame();

		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 1);
		// The readback waits for the GPU only here: a frame is delivered once its command lists finished.
		const ProfileGpuState before = history.GetFrame(0).GpuState;
		CHECK((before == ProfileGpuState::Pending || before == ProfileGpuState::Complete));
		gpu.GetDevice().WaitIdle();
		const ProfileFrame& frame = history.GetFrame(0);
		REQUIRE(frame.Index == frameIndex);
		REQUIRE(frame.GpuState == ProfileGpuState::Complete);

		const std::vector<std::pair<std::string, uint16_t>> passes = GpuPasses(frame);
		REQUIRE_FALSE(passes.empty());
		CHECK(passes.front().second == 0);
		for (size_t index = 1; index < passes.size(); index++)
			CHECK(passes[index].second <= passes[index - 1].second + 1);
		const bool timesValid = std::all_of(frame.Gpu.begin(), frame.Gpu.end(), [](const ProfileGpuSample& sample) { return sample.Duration >= 0; });
		CHECK(timesValid);

		const std::set<std::string> gameView = PassesUnder(frame, "Test Game View");
		for (const char* expected : { "Uploads", "Shadows", "Cascade 0", "Cascade 3", "Spot Shadow", "Point Shadow Face", "Depth Prepass", "Ambient Occlusion", "Opaque", "Transparent", "Particles", "Auto Exposure",
				 "Bloom", "Tonemapping", "FXAA", "Overlays" })
		{
			CAPTURE(expected);
			CHECK(gameView.contains(expected));
		}
		const std::set<std::string> sceneView = PassesUnder(frame, "Test Scene View");
		for (const char* expected : { "Depth Prepass", "Opaque", "Selection Outline", "Grid", "Icons", "Icon Picking" })
		{
			CAPTURE(expected);
			CHECK(sceneView.contains(expected));
		}
		CHECK(gameView.size() > 10);

		// Both views are top-level passes; the frame's GPU time is theirs together.
		size_t views = 0;
		for (const auto& [name, depth] : passes)
			views += depth == 0 ? 1 : 0;
		CHECK(views == 2);
		const std::optional<int64_t> gpuTime = frame.GetGpuTime();
		REQUIRE(gpuTime);
		CHECK(*gpuTime >= 0);
		CHECK(Profiler::GetLastGpuFrameTime().has_value());

		// The summary lists the passes in their place and can judge the frame.
		const ProfileSummary summary = SummarizeProfile(history, 0, 1);
		CHECK(summary.GpuFrames == 1);
		CHECK_FALSE(summary.GpuPasses.empty());
		CHECK(summary.GpuPasses.size() <= frame.Gpu.size());
		CHECK(summary.Verdict.Bound != ProfileBound::Unknown);
		CHECK(gpu.GetDevice().GetGpuProfiler().GetPendingQueryCount() == 0);
	}

	TEST_CASE("GPU profiler: more than four runs of particles in the Transparent pass are timed as part of it")
	{
		GpuTestScope gpu;
		if (!TimestampsSupported(gpu.GetDevice()))
			return;
		ScopedProfiling profiling;
		MaterialProperties glass;
		glass.AlphaMode = MaterialAlphaMode::Blend;
		glass.BaseColor = glm::vec4(0.4f, 0.6f, 1.0f, 0.4f);
		const AssetHandle glassMaterial = CreateMaterial(glass);
		const glm::mat4 view = glm::lookAtRH(glm::vec3(0.0f, 6.0f, 9.0f), glm::vec3(0.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		const RenderCamera camera = RenderCamera::Perspective(view, glm::radians(60.0f), 16.0f / 9.0f, 0.1f, 100.0f);

		// Glass and particle systems alternating along the view, back to front: every particle system is a
		// run of its own between two panes. The GPU passes of one frame, by name.
		auto render = [&](int runs) {
			Ref<Scene> scene = CreateRendererDemoScene();
			for (int index = 0; index < runs; index++)
			{
				const float z = -4.0f + static_cast<float>(index) * 0.6f; // all in front of the camera at z = 9
				AddMesh(*scene, fmt::format("Glass {}", index), BuiltinAssets::Quad, glassMaterial, glm::vec3(0.0f, 1.0f, z));
				const glm::vec3 position(0.0f, 1.0f, z + 0.3f);
				Entity sparks = scene->CreateEntity(fmt::format("Sparks {}", index));
				sparks.GetTransform().Translation = position;
				ParticleSystemComponent& particles = sparks.AddComponent<ParticleSystemComponent>();
				particles.Texture = BuiltinAssets::White;
				particles.SimulationSpace = ParticleSimulationSpace::World;
				particles.RateOverTime = 0.0f;
				particles.StartLifetime = glm::vec2(100.0f);
				REQUIRE(ParticleSceneSystem::EnsureSimulation(sparks).Emit(particles, glm::translate(glm::mat4(1.0f), position), 2) == 2);
			}
			scene->UpdateWorldTransforms();
			SceneRenderer renderer({ .Width = 160, .Height = 90, .DebugName = "Test Particle Runs" });
			REQUIRE(renderer.IsReady());
			Profiler::Clear();
			Profiler::BeginFrame();
			REQUIRE(renderer.Render(*scene, camera, SceneRendererOptions()));
			Profiler::EndFrame();
			gpu.GetDevice().WaitIdle();
			const ProfileFrameSet& history = Profiler::GetHistory();
			REQUIRE(history.GetFrameCount() == 1);
			const ProfileFrame& frame = history.GetFrame(0);
			REQUIRE(frame.GpuState == ProfileGpuState::Complete);
			std::vector<std::string> names;
			for (const auto& [name, depth] : GpuPasses(frame))
				names.push_back(name);
			// The CPU still times every run.
			size_t cpuRuns = 0;
			for (const ProfileLane& lane : frame.Lanes)
			{
				for (const ProfileSample& sample : lane.Samples)
					cpuRuns += Profiler::GetScopeInfo(sample.Scope).Name == "Particles" ? 1 : 0;
			}
			return std::make_pair(names, cpuRuns);
		};

		// A few runs (batches next to each other in depth order make one run): each is a GPU pass under
		// Transparent.
		const auto [few, fewCpu] = render(3);
		CHECK(fewCpu >= 1);
		CHECK(fewCpu <= 4);
		CHECK(static_cast<size_t>(std::count(few.begin(), few.end(), "Particles")) == fewCpu);
		CHECK(std::count(few.begin(), few.end(), "Transparent") == 1);
		// Many: none is timed on its own (no queries used up, no render pass broken per run); Transparent
		// has their GPU time, the CPU still has each run.
		const auto [many, manyCpu] = render(12);
		CHECK(manyCpu > 4);
		CHECK(std::count(many.begin(), many.end(), "Particles") == 0);
		CHECK(std::count(many.begin(), many.end(), "Transparent") == 1);
		CHECK(gpu.GetDevice().GetGpuProfiler().GetPendingQueryCount() == 0);
	}

	TEST_CASE("GPU profiler: nothing is timed while the profiler is off or outside frames")
	{
		GpuTestScope gpu;
		Profiler::Reset();
		Ref<Scene> scene = CreateRendererDemoScene();
		SceneRenderer renderer({ .Width = 64, .Height = 64 });
		REQUIRE(renderer.IsReady());
		Profiler::BeginFrame();
		REQUIRE(renderer.Render(*scene));
		Profiler::EndFrame();
		CHECK(gpu.GetDevice().GetGpuProfiler().GetPendingQueryCount() == 0);
		CHECK_FALSE(gpu.GetDevice().GetGpuProfiler().IsActive());

		// On, but no frame open: there is no frame to give the times to.
		Profiler::SetEnabled(true);
		REQUIRE(renderer.Render(*scene));
		CHECK(gpu.GetDevice().GetGpuProfiler().GetPendingQueryCount() == 0);
		gpu.GetDevice().WaitIdle();
		Profiler::Reset();
	}

	TEST_CASE("GPU profiler: frames are delivered in order across several frames in flight")
	{
		GpuTestScope gpu;
		if (!TimestampsSupported(gpu.GetDevice()))
			return;
		ScopedProfiling profiling;
		Ref<Scene> scene = CreateRendererDemoScene();
		SceneRenderer renderer({ .Width = 64, .Height = 64, .DebugName = "Test Frames" });
		REQUIRE(renderer.IsReady());
		for (int index = 0; index < 4; index++)
		{
			Profiler::BeginFrame();
			REQUIRE(renderer.Render(*scene));
			Profiler::EndFrame();
			// What a frame start does: read what the GPU finished, without waiting.
			gpu.GetDevice().GetGpuProfiler().Resolve();
		}
		gpu.GetDevice().WaitIdle();
		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 4);
		for (size_t index = 0; index < 4; index++)
		{
			CAPTURE(index);
			CHECK(history.GetFrame(index).GpuState == ProfileGpuState::Complete);
			REQUIRE_FALSE(history.GetFrame(index).Gpu.empty());
			CHECK(Profiler::GetScopeInfo(history.GetFrame(index).Gpu.front().Scope).Name == "Test Frames");
		}
		CHECK(gpu.GetDevice().GetGpuProfiler().GetPendingQueryCount() == 0);
	}

	TEST_CASE("GPU profiler: a frame timing more passes than the pool holds has no GPU timings, and says so once")
	{
		GpuTestScope gpu;
		if (!TimestampsSupported(gpu.GetDevice()))
			return;
		ScopedProfiling profiling;
		LogCapture log;
		GraphicsDevice& device = gpu.GetDevice();
		GpuProfiler& profiler = device.GetGpuProfiler();
		nvrhi::CommandListHandle list = device.GetDevice()->createCommandList();
		REQUIRE(list != nullptr);
		const ProfileScopeId pass = Profiler::RegisterScope("Many Passes Pass", ProfileCategory::Rendering, ProfileScopeKind::Gpu);
		// A frame with more passes than the pool, then an ordinary one.
		for (const uint32_t passes : { GpuProfiler::MaxQueries + 10, 3u })
		{
			Profiler::BeginFrame();
			list->open();
			for (uint32_t index = 0; index < passes; index++)
			{
				if (profiler.BeginPass(list, pass))
					profiler.EndPass(list);
			}
			list->close();
			device.ExecuteCommandList(list);
			Profiler::EndFrame();
			device.WaitIdle();
		}
		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 2);
		CHECK(history.GetFrame(0).GpuState == ProfileGpuState::Unavailable);
		CHECK(history.GetFrame(0).Gpu.empty());
		CHECK(history.GetFrame(1).GpuState == ProfileGpuState::Complete);
		CHECK(history.GetFrame(1).Gpu.size() == 3);
		CHECK(log.Count(LogLevel::Warning) == 1);
		CHECK(log.Contains("passes are waiting to be read back"));
		CHECK(profiler.GetPendingQueryCount() == 0);
	}

	TEST_CASE("GPU profiler: a list recorded but never executed gives its frame no timings, never stale ones")
	{
		GpuTestScope gpu;
		if (!TimestampsSupported(gpu.GetDevice()))
			return;
		ScopedProfiling profiling;
		GraphicsDevice& device = gpu.GetDevice();
		GpuProfiler& profiler = device.GetGpuProfiler();
		nvrhi::CommandListHandle list = device.GetDevice()->createCommandList();
		REQUIRE(list != nullptr);
		const ProfileScopeId pass = Profiler::RegisterScope("Abandoned List Pass", ProfileCategory::Rendering, ProfileScopeKind::Gpu);
		auto record = [&]() {
			list->open();
			REQUIRE(profiler.BeginPass(list, pass));
			profiler.EndPass(list);
			list->close();
		};
		// Once with the list executed so its queries have results, then a frame whose recording fails (closed,
		// never executed), then the list again. NVRHI's validation says the list was reopened unexecuted.
		gpu.ExpectValidationMessages(1);
		for (const bool execute : { true, false, true })
		{
			Profiler::BeginFrame();
			record();
			if (execute)
				device.ExecuteCommandList(list);
			Profiler::EndFrame();
			device.WaitIdle();
		}
		const ProfileFrameSet& history = Profiler::GetHistory();
		REQUIRE(history.GetFrameCount() == 3);
		CHECK(history.GetFrame(0).GpuState == ProfileGpuState::Complete);
		CHECK(history.GetFrame(1).GpuState == ProfileGpuState::Unavailable);
		CHECK(history.GetFrame(1).Gpu.empty());
		CHECK(history.GetFrame(2).GpuState == ProfileGpuState::Complete);
		CHECK(history.GetFrame(2).Gpu.size() == 1);
		CHECK(profiler.GetPendingQueryCount() == 0);
	}
}

TEST_SUITE("Profiler")
{
	TEST_CASE("GpuProfiler: without a device or timestamps it times nothing and says why")
	{
		ProfilerTestFixture fixture;
		const ProfileGpuInfo previous = Profiler::GetGpuInfo();
		{
			GpuProfiler none(nullptr, GpuTimestampSupport{});
			CHECK_FALSE(none.IsSupported());
			CHECK(none.GetUnsupportedReason() == "no GPU device");
			CHECK_FALSE(Profiler::GetGpuInfo().Supported);
			Profiler::SetEnabled(true);
			Profiler::BeginFrame();
			CHECK_FALSE(none.IsActive());
			CHECK_FALSE(none.BeginPass(nullptr, FrameScopeId));
			Profiler::EndFrame();
			CHECK(Profiler::GetHistory().GetFrame(0).GpuState == ProfileGpuState::None);
		}
		Profiler::SetGpuInfo(previous);
	}
}
