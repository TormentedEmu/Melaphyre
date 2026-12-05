#pragma once

#include "TestUtils.h"

#include "Commands/CommandRegistry.h"
#include "Editor/EditorContext.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace Melaphyre::Tests {

	// An editor with the built-in commands and (optionally) a fresh project in a temporary folder.
	// Call() runs a command through the registry, requires success and checks the result against the
	// command's result schema; Fail() requires a specific error code.
	class EditorFixture
	{
	public:
		explicit EditorFixture(bool withProject = true, std::string_view projectTemplate = "Empty");
		~EditorFixture();

		EditorFixture(const EditorFixture&) = delete;
		EditorFixture& operator=(const EditorFixture&) = delete;

		EditorContext& GetEditor() { return *m_Editor; }
		CommandRegistry& GetRegistry() { return *m_Registry; }
		const std::filesystem::path& GetProjectDirectory() const { return m_ProjectDirectory; }
		const TemporaryDirectory& GetTemporaryDirectory() const { return m_Directory; }

		Json Call(std::string_view command, const Json& params = Json::object(), const CommandOptions& options = {});
		CommandError Fail(std::string_view command, const Json& params, ErrorCode expected, const CommandOptions& options = {});
		CommandResult Run(std::string_view command, const Json& params = Json::object(), const CommandOptions& options = {});

		// The id of a new entity created with entity.create.
		std::string CreateEntity(const Json& params);
		// The entity's component values (component.get).
		Json Component(std::string_view entity, std::string_view component);
		// The edit scene as YAML (exact state comparisons).
		std::string SerializeScene();
		// Writes a file into the project and registers it (asset.write).
		void WriteAsset(std::string_view path, std::string_view content);
	private:
		TemporaryDirectory m_Directory;
		std::filesystem::path m_ProjectDirectory;
		Scope<EditorContext> m_Editor;
		Scope<CommandRegistry> m_Registry;
	};

	// The directory holding the test executable (the editor and the CLI are built next to it).
	std::filesystem::path GetBinaryDirectory();
	std::filesystem::path GetEditorExecutable();
	std::filesystem::path GetCliExecutable();

}
