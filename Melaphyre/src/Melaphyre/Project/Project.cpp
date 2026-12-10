#include "mppch.h"
#include "Project.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Reflection/ValueSerialization.h"

#include <yaml-cpp/yaml.h>

namespace Melaphyre {

	namespace {

		Ref<Project> s_ActiveProject;

		// Paths in project files always use forward slashes, whatever the platform.
		std::string ToGenericUTF8(const std::filesystem::path& path)
		{
			std::string text = FileSystem::ToUTF8(path);
			std::replace(text.begin(), text.end(), '\\', '/');
			return text;
		}

		bool IsDecimalDigit(char character)
		{
			return character >= '0' && character <= '9';
		}

		bool IsControlCharacter(char character)
		{
			const auto byte = static_cast<unsigned char>(character);
			return byte < 0x20 || byte == 0x7F;
		}

		void Warn(std::vector<std::string>* warnings, std::string message)
		{
			if (warnings)
				warnings->push_back(std::move(message));
		}

		template<typename T>
		Result<void> ReadScalar(const YAML::Node& map, const char* key, T& target, std::string_view section)
		{
			const YAML::Node node = map[key];
			if (!node)
				return {};
			if (!node.IsScalar() || !YAML::convert<T>::decode(node, target))
				return Error("{}.{}: invalid value", section, key);
			return {};
		}

	}

	bool NetworkSettings::IsIPv4Address(std::string_view text)
	{
		size_t parts = 0;
		size_t index = 0;
		while (index <= text.size())
		{
			const size_t end = std::min(text.find('.', index), text.size());
			const std::string_view part = text.substr(index, end - index);
			// One to three digits without leading zeros ("010" is octal to some parsers), at most 255.
			if (part.empty() || part.size() > 3 || !std::all_of(part.begin(), part.end(), IsDecimalDigit) || (part.size() > 1 && part.front() == '0'))
				return false;
			int value = 0;
			for (char digit : part)
				value = value * 10 + (digit - '0');
			if (value > 255)
				return false;
			parts++;
			index = end + 1;
		}
		return parts == 4;
	}

	Result<void> RenderingSettings::Validate() const
	{
		if (!std::isfinite(LODBias) || LODBias < MinLODBias || LODBias > MaxLODBias)
			return Error("Rendering.LODBias must be {} to {} (got {})", MinLODBias, MaxLODBias, LODBias);
		if (MaximumLODLevel > MaxLODLevel)
			return Error("Rendering.MaximumLODLevel must be 0 to {} (got {})", MaxLODLevel, MaximumLODLevel);
		return {};
	}

	Result<void> NetworkSettings::Validate() const
	{
		if (Port > 65535)
			return Error("Network.Port must be 0 to 65535 (got {})", Port);
		if (!IsIPv4Address(BindAddress))
			return Error("Network.BindAddress must be an IPv4 address such as 127.0.0.1 or 0.0.0.0 (got '{}')", BindAddress);
		if (MaxClients < 1 || MaxClients > MaxClientsLimit)
			return Error("Network.MaxClients must be 1 to {} (got {})", MaxClientsLimit, MaxClients);
		if (TickRate < 1 || TickRate > MaxTickRate)
			return Error("Network.TickRate must be 1 to {} ticks per second (got {})", MaxTickRate, TickRate);
		if (SendRate < 1 || SendRate > TickRate)
			return Error("Network.SendRate must be 1 to the tick rate ({}) (got {})", TickRate, SendRate);
		if (!(InterpolationDelay >= 0.0f && InterpolationDelay <= MaxInterpolationDelay))
			return Error("Network.InterpolationDelay must be 0 to {} seconds (got {})", MaxInterpolationDelay, InterpolationDelay);
		if (Timeout < 1 || Timeout > MaxTimeout)
			return Error("Network.Timeout must be 1 to {} seconds (got {})", MaxTimeout, Timeout);
		if (MaxMessageSize < MinMessageSize || MaxMessageSize > MaxMessageSizeLimit)
			return Error("Network.MaxMessageSize must be {} to {} bytes (got {})", MinMessageSize, MaxMessageSizeLimit, MaxMessageSize);
		if (MaxMessagesPerSecond < 1 || MaxMessagesPerSecond > MaxMessagesPerSecondLimit)
			return Error("Network.MaxMessagesPerSecond must be 1 to {} (got {})", MaxMessagesPerSecondLimit, MaxMessagesPerSecond);
		return {};
	}

	bool ProjectSettings::IsValidVersion(std::string_view version)
	{
		if (version.empty() || version.size() > MaxVersionLength)
			return false;
		return std::none_of(version.begin(), version.end(), IsControlCharacter);
	}

	PhysicsSettings::PhysicsSettings()
	{
		LayerNames[0] = "Default";
		LayerNames[1] = "TransparentFX";
		LayerNames[2] = "Ignore Raycast";
		LayerNames[4] = "Water";
		LayerNames[5] = "UI";
		CollisionMasks.fill(0xFFFFFFFFu);
	}

	bool PhysicsSettings::LayersCollide(uint32_t a, uint32_t b) const
	{
		if (a >= PhysicsLayerCount || b >= PhysicsLayerCount)
			return false;
		return (CollisionMasks[a] & (1u << b)) != 0;
	}

	void PhysicsSettings::SetLayersCollide(uint32_t a, uint32_t b, bool collide)
	{
		if (a >= PhysicsLayerCount || b >= PhysicsLayerCount)
			return;
		if (collide)
		{
			CollisionMasks[a] |= 1u << b;
			CollisionMasks[b] |= 1u << a;
		}
		else
		{
			CollisionMasks[a] &= ~(1u << b);
			CollisionMasks[b] &= ~(1u << a);
		}
	}

	std::optional<uint32_t> PhysicsSettings::FindLayer(std::string_view name) const
	{
		for (uint32_t i = 0; i < PhysicsLayerCount; i++)
		{
			if (!LayerNames[i].empty() && LayerNames[i] == name)
				return i;
		}
		return std::nullopt;
	}

	Project::Project(std::filesystem::path projectFile, ProjectSettings settings)
		: m_ProjectFile(std::move(projectFile)), m_Settings(std::move(settings))
	{
	}

	Result<Ref<Project>> Project::Create(const std::filesystem::path& directory, const std::string& name)
	{
		if (name.empty() || name.find_first_of("/\\:*?\"<>|") != std::string::npos)
			return Error("'{}' is not a valid project name", name);

		const std::filesystem::path projectFile = directory / FileSystem::FromUTF8(name + std::string(ProjectSerializer::FileExtension));
		if (FileSystem::Exists(projectFile))
			return Error("a project already exists at '{}'", projectFile);

		ProjectSettings settings;
		settings.Name = name;
		auto project = CreateRef<Project>(projectFile, std::move(settings));
		for (const std::filesystem::path& folder : { project->GetAssetDirectory(), project->GetLibraryDirectory() })
		{
			if (Result<void> created = FileSystem::CreateDirectories(folder); created.IsError())
				return Error(created.GetError());
		}
		if (Result<void> saved = project->Save(); saved.IsError())
			return Error(saved.GetError());
		return project;
	}

	Result<Ref<Project>> Project::Load(const std::filesystem::path& path)
	{
		std::filesystem::path projectFile = path;
		if (FileSystem::IsDirectory(path))
		{
			std::vector<std::filesystem::path> candidates;
			std::error_code error;
			std::filesystem::directory_iterator it(path, error);
			for (; !error && it != std::filesystem::directory_iterator(); it.increment(error))
			{
				std::error_code typeError;
				if (it->is_regular_file(typeError) && it->path().extension() == ProjectSerializer::FileExtension)
					candidates.push_back(it->path());
			}
			if (error)
				return Error("Cannot list '{}': {}", path, error.message());
			if (candidates.size() != 1)
				return Error("'{}' contains {} {} files; expected exactly one", path, candidates.size(), ProjectSerializer::FileExtension);
			projectFile = candidates.front();
		}

		Result<std::string> text = FileSystem::ReadText(projectFile);
		if (text.IsError())
			return Error(text.GetError());

		std::vector<std::string> warnings;
		Result<ProjectSettings> settings = ProjectSerializer::Deserialize(*text, &warnings);
		if (settings.IsError())
			return Error("{}: {}", projectFile, settings.GetError());
		for (const std::string& warning : warnings)
			MP_CORE_WARN("{}: {}", projectFile, warning);

		std::error_code absoluteError;
		std::filesystem::path absolute = std::filesystem::absolute(projectFile, absoluteError);
		return CreateRef<Project>(absoluteError ? projectFile : absolute, std::move(settings).GetValue());
	}

	Result<void> Project::Save() const
	{
		return FileSystem::WriteTextAtomic(m_ProjectFile, ProjectSerializer::Serialize(m_Settings));
	}

	const Ref<Project>& Project::GetActive()
	{
		return s_ActiveProject;
	}

	void Project::SetActive(Ref<Project> project)
	{
		s_ActiveProject = std::move(project);
	}

	std::string ProjectSerializer::Serialize(const ProjectSettings& settings)
	{
		YAML::Emitter out;
		out << YAML::BeginMap;
		out << YAML::Key << "FileVersion" << YAML::Value << CurrentFileVersion;
		out << YAML::Key << "Project" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "Name" << YAML::Value << settings.Name;
		out << YAML::Key << "Version" << YAML::Value << settings.Version;
		out << YAML::Key << "StartScene" << YAML::Value << ToGenericUTF8(settings.StartScene);
		out << YAML::Key << "AssetDirectory" << YAML::Value << ToGenericUTF8(settings.AssetDirectory);
		out << YAML::EndMap;

		out << YAML::Key << "Player" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "WindowTitle" << YAML::Value << settings.Player.WindowTitle;
		out << YAML::Key << "Width" << YAML::Value << settings.Player.Width;
		out << YAML::Key << "Height" << YAML::Value << settings.Player.Height;
		out << YAML::Key << "Fullscreen" << YAML::Value << settings.Player.Fullscreen;
		out << YAML::Key << "VSync" << YAML::Value << settings.Player.VSync;
		out << YAML::Key << "Resizable" << YAML::Value << settings.Player.Resizable;
		out << YAML::Key << "HeadlessFrameRate" << YAML::Value << settings.Player.HeadlessFrameRate;
		out << YAML::EndMap;

		const PhysicsSettings& physics = settings.Physics;
		out << YAML::Key << "Physics" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "Gravity" << YAML::Value;
		WriteValue(out, Value::Vec3(physics.Gravity));
		out << YAML::Key << "FixedTimestep" << YAML::Value << FormatNumber(physics.FixedTimestep);
		out << YAML::Key << "Layers" << YAML::Value << YAML::BeginMap;
		for (uint32_t i = 0; i < PhysicsLayerCount; i++)
		{
			if (!physics.LayerNames[i].empty())
				out << YAML::Key << i << YAML::Value << physics.LayerNames[i];
		}
		out << YAML::EndMap;
		// Only the exceptions are stored: pairs of layers that do not collide.
		out << YAML::Key << "IgnoredCollisions" << YAML::Value << YAML::BeginSeq;
		for (uint32_t a = 0; a < PhysicsLayerCount; a++)
		{
			for (uint32_t b = a; b < PhysicsLayerCount; b++)
			{
				if (!physics.LayersCollide(a, b))
					out << YAML::Flow << YAML::BeginSeq << a << b << YAML::EndSeq;
			}
		}
		out << YAML::EndSeq;
		out << YAML::EndMap;

		const ScriptingSettings& scripting = settings.Scripting;
		out << YAML::Key << "Scripting" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "MemoryLimitMB" << YAML::Value << scripting.MemoryLimitMB;
		out << YAML::Key << "InstructionBudget" << YAML::Value << scripting.InstructionBudget;
		out << YAML::Key << "DefinitionBudget" << YAML::Value << scripting.DefinitionBudget;
		out << YAML::EndMap;

		const NetworkSettings& network = settings.Network;
		out << YAML::Key << "Network" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "Port" << YAML::Value << network.Port;
		out << YAML::Key << "BindAddress" << YAML::Value << network.BindAddress;
		out << YAML::Key << "MaxClients" << YAML::Value << network.MaxClients;
		out << YAML::Key << "TickRate" << YAML::Value << network.TickRate;
		out << YAML::Key << "SendRate" << YAML::Value << network.SendRate;
		out << YAML::Key << "InterpolationDelay" << YAML::Value << FormatNumber(network.InterpolationDelay);
		out << YAML::Key << "Timeout" << YAML::Value << network.Timeout;
		out << YAML::Key << "MaxMessageSize" << YAML::Value << network.MaxMessageSize;
		out << YAML::Key << "MaxMessagesPerSecond" << YAML::Value << network.MaxMessagesPerSecond;
		out << YAML::EndMap;

		out << YAML::Key << "Input" << YAML::Value;
		WriteValue(out, settings.Input.ToValue());

		out << YAML::Key << "Audio" << YAML::Value;
		WriteValue(out, settings.Audio.ToValue());

		const RenderingSettings& rendering = settings.Rendering;
		out << YAML::Key << "Rendering" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "Instancing" << YAML::Value << rendering.Instancing;
		out << YAML::Key << "LODBias" << YAML::Value << FormatNumber(rendering.LODBias);
		out << YAML::Key << "MaximumLODLevel" << YAML::Value << rendering.MaximumLODLevel;
		out << YAML::EndMap;

		out << YAML::Key << "Assets" << YAML::Value << YAML::BeginMap;
		out << YAML::Key << "TextureCompression" << YAML::Value << std::string(TextureCompressionQualityToString(settings.Assets.TextureCompression));
		out << YAML::Key << "MaxTextureSize" << YAML::Value << settings.Assets.MaxTextureSize;
		out << YAML::EndMap;

		out << YAML::Key << "Tags" << YAML::Value << YAML::Flow << settings.Tags;
		out << YAML::EndMap;

		std::string text = out.c_str();
		text.push_back('\n');
		return text;
	}

	Result<ProjectSettings> ProjectSerializer::Deserialize(std::string_view yaml, std::vector<std::string>* warnings)
	{
		YAML::Node root;
		try
		{
			root = YAML::Load(std::string(yaml));
		}
		catch (const YAML::ParserException& exception)
		{
			return Error("invalid YAML at line {}, column {}: {}", exception.mark.line + 1, exception.mark.column + 1, exception.msg);
		}

		try
		{
			if (!root.IsMap() || !root["Project"] || !root["Project"].IsMap())
				return Error("not a Melaphyre project file (no 'Project' section)");

			int version = 1;
			if (root["FileVersion"] && (!YAML::convert<int>::decode(root["FileVersion"], version) || version < 1))
				return Error("invalid FileVersion");
			if (version > CurrentFileVersion)
				return Error("the project was saved by a newer engine (FileVersion {})", version);

			ProjectSettings settings;
			const YAML::Node project = root["Project"];
			if (Result<void> read = ReadScalar(project, "Name", settings.Name, "Project"); read.IsError())
				return Error(read.GetError());
			if (Result<void> read = ReadScalar(project, "Version", settings.Version, "Project"); read.IsError())
				return Error(read.GetError());
			if (!ProjectSettings::IsValidVersion(settings.Version))
				return Error("Project.Version must be 1 to {} printable characters (got '{}')", ProjectSettings::MaxVersionLength, settings.Version);
			if (project["StartScene"] && project["StartScene"].IsScalar())
				settings.StartScene = FileSystem::FromUTF8(project["StartScene"].Scalar());
			if (project["AssetDirectory"] && project["AssetDirectory"].IsScalar())
				settings.AssetDirectory = FileSystem::FromUTF8(project["AssetDirectory"].Scalar());
			const std::filesystem::path normalized = settings.AssetDirectory.lexically_normal();
			if (normalized.empty() || normalized.has_root_path() || *normalized.begin() == "..")
				return Error("Project.AssetDirectory must be a relative path inside the project");

			if (const YAML::Node player = root["Player"]; player && player.IsMap())
			{
				for (Result<void> read : { ReadScalar(player, "WindowTitle", settings.Player.WindowTitle, "Player"),
						 ReadScalar(player, "Width", settings.Player.Width, "Player"),
						 ReadScalar(player, "Height", settings.Player.Height, "Player"),
						 ReadScalar(player, "Fullscreen", settings.Player.Fullscreen, "Player"),
						 ReadScalar(player, "VSync", settings.Player.VSync, "Player"),
						 ReadScalar(player, "Resizable", settings.Player.Resizable, "Player"),
						 ReadScalar(player, "HeadlessFrameRate", settings.Player.HeadlessFrameRate, "Player") })
				{
					if (read.IsError())
						return Error(read.GetError());
				}
				if (settings.Player.Width == 0 || settings.Player.Height == 0)
					return Error("Player.Width and Player.Height must be positive");
				if (settings.Player.HeadlessFrameRate > MaxFrameRate)
					return Error("Player.HeadlessFrameRate must be 0 (no cap) to {} frames per second (got {})", MaxFrameRate, settings.Player.HeadlessFrameRate);
			}

			if (const YAML::Node physics = root["Physics"]; physics && physics.IsMap())
			{
				PhysicsSettings& target = settings.Physics;
				if (physics["Gravity"])
				{
					ValueReadContext context;
					context.ExpectedType = ValueType::Vec3;
					Result<Value> gravity = ReadValue(physics["Gravity"], context);
					if (gravity.IsError())
						return Error("Physics.Gravity: {}", gravity.GetError());
					target.Gravity = gravity->GetVec3();
				}
				if (Result<void> read = ReadScalar(physics, "FixedTimestep", target.FixedTimestep, "Physics"); read.IsError())
					return Error(read.GetError());
				if (!(target.FixedTimestep > 0.0f && target.FixedTimestep <= 1.0f))
					return Error("Physics.FixedTimestep must be in (0, 1] seconds");

				if (const YAML::Node layers = physics["Layers"]; layers && layers.IsMap())
				{
					target.LayerNames.fill(std::string());
					for (const auto& entry : layers)
					{
						uint32_t index = 0;
						if (!YAML::convert<uint32_t>::decode(entry.first, index) || index >= PhysicsLayerCount || !entry.second.IsScalar())
						{
							Warn(warnings, fmt::format("Physics.Layers: ignored invalid entry '{}'", entry.first.Scalar()));
							continue;
						}
						target.LayerNames[index] = entry.second.Scalar();
					}
				}
				if (const YAML::Node ignored = physics["IgnoredCollisions"]; ignored && ignored.IsSequence())
				{
					for (const YAML::Node& pair : ignored)
					{
						uint32_t a = 0;
						uint32_t b = 0;
						if (!pair.IsSequence() || pair.size() != 2 || !YAML::convert<uint32_t>::decode(pair[0], a) || !YAML::convert<uint32_t>::decode(pair[1], b) || a >= PhysicsLayerCount || b >= PhysicsLayerCount)
						{
							Warn(warnings, "Physics.IgnoredCollisions: ignored an invalid pair");
							continue;
						}
						target.SetLayersCollide(a, b, false);
					}
				}
			}

			if (const YAML::Node scripting = root["Scripting"]; scripting && scripting.IsMap())
			{
				for (Result<void> read : { ReadScalar(scripting, "MemoryLimitMB", settings.Scripting.MemoryLimitMB, "Scripting"),
						 ReadScalar(scripting, "InstructionBudget", settings.Scripting.InstructionBudget, "Scripting"),
						 ReadScalar(scripting, "DefinitionBudget", settings.Scripting.DefinitionBudget, "Scripting") })
				{
					if (read.IsError())
						return Error(read.GetError());
				}
				if (settings.Scripting.MemoryLimitMB > MaxScriptMemoryLimitMB)
					return Error("Scripting.MemoryLimitMB must be at most {} (got {})", MaxScriptMemoryLimitMB, settings.Scripting.MemoryLimitMB);
			}

			if (const YAML::Node network = root["Network"]; network && network.IsMap())
			{
				NetworkSettings& target = settings.Network;
				for (Result<void> read : { ReadScalar(network, "Port", target.Port, "Network"),
						 ReadScalar(network, "BindAddress", target.BindAddress, "Network"),
						 ReadScalar(network, "MaxClients", target.MaxClients, "Network"),
						 ReadScalar(network, "TickRate", target.TickRate, "Network"),
						 ReadScalar(network, "SendRate", target.SendRate, "Network"),
						 ReadScalar(network, "InterpolationDelay", target.InterpolationDelay, "Network"),
						 ReadScalar(network, "Timeout", target.Timeout, "Network"),
						 ReadScalar(network, "MaxMessageSize", target.MaxMessageSize, "Network"),
						 ReadScalar(network, "MaxMessagesPerSecond", target.MaxMessagesPerSecond, "Network") })
				{
					if (read.IsError())
						return Error(read.GetError());
				}
				if (Result<void> valid = target.Validate(); valid.IsError())
					return Error(valid.GetError());
			}

			if (const YAML::Node input = root["Input"]; input && !input.IsNull())
			{
				Result<Value> value = ReadValue(input);
				if (value.IsError())
					return Error("Input: {}", value.GetError());
				Result<InputActionSettings> actions = InputActionSettings::FromValue(*value);
				if (actions.IsError())
					return Error(actions.GetError());
				settings.Input = std::move(actions).GetValue();
			}

			if (const YAML::Node audio = root["Audio"]; audio && !audio.IsNull())
			{
				Result<Value> value = ReadValue(audio);
				if (value.IsError())
					return Error("Audio: {}", value.GetError());
				Result<AudioMixerSettings> mixer = AudioMixerSettings::FromValue(*value);
				if (mixer.IsError())
					return Error(mixer.GetError());
				settings.Audio = std::move(mixer).GetValue();
			}

			if (const YAML::Node rendering = root["Rendering"]; rendering && rendering.IsMap())
			{
				RenderingSettings& target = settings.Rendering;
				for (Result<void> read : { ReadScalar(rendering, "Instancing", target.Instancing, "Rendering"),
						 ReadScalar(rendering, "LODBias", target.LODBias, "Rendering"),
						 ReadScalar(rendering, "MaximumLODLevel", target.MaximumLODLevel, "Rendering") })
				{
					if (read.IsError())
						return Error(read.GetError());
				}
				if (Result<void> valid = target.Validate(); valid.IsError())
					return Error(valid.GetError());
			}

			if (const YAML::Node assets = root["Assets"]; assets && assets.IsMap())
			{
				std::string compression(TextureCompressionQualityToString(settings.Assets.TextureCompression));
				for (Result<void> read : { ReadScalar(assets, "TextureCompression", compression, "Assets"),
						 ReadScalar(assets, "MaxTextureSize", settings.Assets.MaxTextureSize, "Assets") })
				{
					if (read.IsError())
						return Error(read.GetError());
				}
				settings.Assets.TextureCompression = TextureCompressionQualityFromString(compression);
				if (TextureCompressionQualityToString(settings.Assets.TextureCompression) != compression)
					return Error("Assets.TextureCompression must be None, Fast, Normal or High (got '{}')", compression);
				if (Result<void> valid = settings.Assets.Validate(); valid.IsError())
					return Error(valid.GetError());
			}

			if (const YAML::Node tags = root["Tags"]; tags && tags.IsSequence())
			{
				settings.Tags.clear();
				for (const YAML::Node& tag : tags)
				{
					if (tag.IsScalar() && !tag.Scalar().empty() && std::find(settings.Tags.begin(), settings.Tags.end(), tag.Scalar()) == settings.Tags.end())
						settings.Tags.push_back(tag.Scalar());
				}
				if (std::find(settings.Tags.begin(), settings.Tags.end(), "Untagged") == settings.Tags.end())
					settings.Tags.insert(settings.Tags.begin(), "Untagged");
			}
			return settings;
		}
		catch (const YAML::Exception& exception)
		{
			return Error("invalid project data: {}", exception.what());
		}
	}

}
