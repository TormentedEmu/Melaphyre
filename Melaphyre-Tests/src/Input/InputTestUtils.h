#pragma once

#include "TestUtils.h"

#include "Melaphyre/Core/InputState.h"
#include "Melaphyre/Input/InputActionSet.h"
#include "Melaphyre/Input/InputBindingOverrides.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <optional>
#include <string_view>

namespace Melaphyre::Tests {

	// Points InputBindingOverrides at a file of its own for one test and restores the previous file after.
	class ScopedInputOverrides
	{
	public:
		ScopedInputOverrides()
			: m_Directory("MelaphyreInputOverrides"), m_Previous(InputBindingOverrides::GetFile())
		{
			InputBindingOverrides::SetFile(GetFile());
		}

		~ScopedInputOverrides() { InputBindingOverrides::SetFile(m_Previous); }

		ScopedInputOverrides(const ScopedInputOverrides&) = delete;
		ScopedInputOverrides& operator=(const ScopedInputOverrides&) = delete;

		std::filesystem::path GetFile() const { return m_Directory / "Test.input.yaml"; }
	private:
		TemporaryDirectory m_Directory;
		std::filesystem::path m_Previous;
	};

	// One application frame: the input state latches what was injected, the actions read it.
	inline void RunInputFrame(InputState& state, InputActionSet& actions)
	{
		state.BeginFrame();
		actions.Update(&state);
		state.EndFrame();
	}

	inline const InputActionValue& ActionValue(const InputActionSet& actions, std::string_view name)
	{
		const std::optional<uint32_t> action = actions.FindAction(name);
		REQUIRE_MESSAGE(action.has_value(), "no action " << name);
		return actions.GetValue(*action);
	}

}
