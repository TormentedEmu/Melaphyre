#pragma once

#include "Melaphyre/Core/Assert.h"

#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <variant>

namespace Melaphyre {

	// The failure half of a Result: a message for logs and users that names what failed and why.
	struct Error
	{
		std::string Message;

		Error() = default;
		explicit Error(std::string_view message)
			: Message(message)
		{
		}

		template<typename... Args>
			requires(sizeof...(Args) > 0)
		explicit Error(fmt::format_string<Args...> format, Args&&... args)
			: Message(fmt::format(format, std::forward<Args>(args)...))
		{
		}
	};

	// A value or an error message. Functions that can fail because of their input or environment
	// (files, scripts, processes, sockets, user data) return a Result instead of asserting:
	//
	//   Result<std::string> ReadName(const std::filesystem::path& path)
	//   {
	//       if (!FileSystem::Exists(path))
	//           return Error("'{}' does not exist", path);
	//       return std::string("name");
	//   }
	//
	// Accessing the value of an error (or the error of a value) is a programmer error and asserts.
	template<typename T>
	class [[nodiscard]] Result
	{
		static_assert(!std::is_reference_v<T>, "Result cannot hold a reference");
		static_assert(!std::is_same_v<std::remove_cv_t<T>, Error>, "Result<Error> is not meaningful");
	public:
		Result(const T& value)
			requires std::is_copy_constructible_v<T>
			: m_Storage(std::in_place_index<0>, value)
		{
		}

		Result(T&& value)
			: m_Storage(std::in_place_index<0>, std::move(value))
		{
		}

		template<typename U>
			requires(!std::is_same_v<std::remove_cvref_t<U>, T> && !std::is_same_v<std::remove_cvref_t<U>, Error> &&
				!std::is_same_v<std::remove_cvref_t<U>, Result> && std::is_constructible_v<T, U &&>)
		explicit(!std::is_convertible_v<U&&, T>) Result(U&& value)
			: m_Storage(std::in_place_index<0>, std::forward<U>(value))
		{
		}

		Result(Error error)
			: m_Storage(std::in_place_index<1>, std::move(error))
		{
		}

		bool IsOk() const { return m_Storage.index() == 0; }
		bool IsError() const { return m_Storage.index() == 1; }
		explicit operator bool() const { return IsOk(); }

		T& GetValue() &
		{
			MP_CORE_ASSERT(IsOk(), "Result::GetValue() on an error: {}", std::get<1>(m_Storage).Message);
			return std::get<0>(m_Storage);
		}

		const T& GetValue() const&
		{
			MP_CORE_ASSERT(IsOk(), "Result::GetValue() on an error: {}", std::get<1>(m_Storage).Message);
			return std::get<0>(m_Storage);
		}

		T&& GetValue() &&
		{
			MP_CORE_ASSERT(IsOk(), "Result::GetValue() on an error: {}", std::get<1>(m_Storage).Message);
			return std::get<0>(std::move(m_Storage));
		}

		T& operator*() & { return GetValue(); }
		const T& operator*() const& { return GetValue(); }
		T&& operator*() && { return std::move(*this).GetValue(); }
		T* operator->() { return &GetValue(); }
		const T* operator->() const { return &GetValue(); }

		const std::string& GetError() const
		{
			MP_CORE_ASSERT(IsError(), "Result::GetError() on a value");
			return std::get<1>(m_Storage).Message;
		}

		template<typename U>
		T ValueOr(U&& fallback) const&
		{
			return IsOk() ? std::get<0>(m_Storage) : static_cast<T>(std::forward<U>(fallback));
		}

		template<typename U>
		T ValueOr(U&& fallback) &&
		{
			return IsOk() ? std::get<0>(std::move(m_Storage)) : static_cast<T>(std::forward<U>(fallback));
		}
	private:
		std::variant<T, Error> m_Storage;
	};

	// Success or an error message, for operations without a result value.
	template<>
	class [[nodiscard]] Result<void>
	{
	public:
		Result() = default;
		Result(Error error)
			: m_Error(std::move(error))
		{
		}

		bool IsOk() const { return !m_Error.has_value(); }
		bool IsError() const { return m_Error.has_value(); }
		explicit operator bool() const { return IsOk(); }

		const std::string& GetError() const
		{
			MP_CORE_ASSERT(IsError(), "Result::GetError() on a success");
			return m_Error->Message;
		}
	private:
		std::optional<Error> m_Error;
	};

}
