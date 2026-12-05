#include "EditorTestUtils.h"

#include "Commands/Builtin/BuiltinCommands.h"
#include "Commands/JsonSchema.h"

#include "Melaphyre/Scene/SceneSerializer.h"

#include <doctest/doctest.h>

namespace Melaphyre::Tests {

	EditorFixture::EditorFixture(bool withProject, std::string_view projectTemplate)
		: m_Directory("MelaphyreEditorTest")
	{
		m_Editor = CreateScope<EditorContext>(EditorMode::Headless);
		m_Registry = CreateScope<CommandRegistry>(m_Editor.get());
		RegisterBuiltinCommands(*m_Registry);
		if (withProject)
		{
			m_ProjectDirectory = m_Directory / "Game";
			Call("project.create", Json{ { "path", m_ProjectDirectory.generic_string() }, { "name", "Game" }, { "template", std::string(projectTemplate) } });
		}
	}

	EditorFixture::~EditorFixture()
	{
		// The project closes (and the engine's asset manager resets) before the folder is deleted.
		m_Registry.reset();
		m_Editor.reset();
	}

	CommandResult EditorFixture::Run(std::string_view command, const Json& params, const CommandOptions& options)
	{
		CommandOptions effective = options;
		if (options.Source == CommandSource::UI)
			effective.Source = CommandSource::Test;
		return m_Registry->Execute(command, params, effective);
	}

	Json EditorFixture::Call(std::string_view command, const Json& params, const CommandOptions& options)
	{
		CommandResult result = Run(command, params, options);
		INFO(command, " ", JsonUtils::Dump(params));
		if (!result.IsOk())
		{
			FAIL_CHECK(result.GetError().Describe());
			return Json::object();
		}
		if (const CommandSpec* specification = m_Registry->Find(command))
		{
			const std::vector<SchemaViolation> violations = SchemaValidator::Validate(specification->Result.ToJson(), result.GetValue());
			for (const SchemaViolation& violation : violations)
				FAIL_CHECK("result of ", command, " does not match its schema at '", violation.Pointer, "': ", violation.Message, "\n", JsonUtils::Dump(result.GetValue()).substr(0, 2000));
		}
		return result.GetValue();
	}

	CommandError EditorFixture::Fail(std::string_view command, const Json& params, ErrorCode expected, const CommandOptions& options)
	{
		CommandResult result = Run(command, params, options);
		INFO(command, " ", JsonUtils::Dump(params));
		if (result.IsOk())
		{
			FAIL_CHECK("expected ", ErrorCodeName(expected), ", got success: ", JsonUtils::Dump(result.GetValue()).substr(0, 1000));
			return CommandError();
		}
		CHECK_MESSAGE(result.GetError().Code == expected, "expected ", ErrorCodeName(expected), ", got ", result.GetError().Describe());
		// Every error names itself.
		CHECK(JsonUtils::GetString(result.GetError().Data, "name").has_value());
		return result.GetError();
	}

	std::string EditorFixture::CreateEntity(const Json& params)
	{
		const Json result = Call("entity.create", params);
		return result.value("id", std::string());
	}

	Json EditorFixture::Component(std::string_view entity, std::string_view component)
	{
		return Call("component.get", Json{ { "entity", std::string(entity) }, { "component", std::string(component) } }).value("values", Json::object());
	}

	std::string EditorFixture::SerializeScene()
	{
		return SceneSerializer::Serialize(m_Editor->GetEditScene());
	}

	void EditorFixture::WriteAsset(std::string_view path, std::string_view content)
	{
		Call("asset.write", Json{ { "path", std::string(path) }, { "content", std::string(content) } });
	}

	std::filesystem::path GetBinaryDirectory()
	{
		return GetExecutablePath().parent_path();
	}

	std::filesystem::path GetEditorExecutable()
	{
#if defined(MP_PLATFORM_WINDOWS)
		return GetBinaryDirectory() / "Melaphyre-Editor.exe";
#else
		return GetBinaryDirectory() / "Melaphyre-Editor";
#endif
	}

	std::filesystem::path GetCliExecutable()
	{
#if defined(MP_PLATFORM_WINDOWS)
		return GetBinaryDirectory() / "melaphyre.exe";
#else
		return GetBinaryDirectory() / "melaphyre";
#endif
	}

}
