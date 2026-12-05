#pragma once

#include "Melaphyre/Core/Result.h"

#include <chrono>
#include <filesystem>
#include <string>
#include <string_view>

namespace Melaphyre {

	struct HttpResponse
	{
		int Status = 0; // HTTP status code
		std::string Body;
	};

	// HTTPS requests for editor features that use web services (Poly Haven). Failures to reach the
	// server are errors; HTTP error statuses are returned in the response.
	class IHttpClient
	{
	public:
		virtual ~IHttpClient() = default;

		virtual Result<HttpResponse> Get(std::string_view url) = 0;
		// Streams the body into `file` (created or replaced); returns the HTTP status. The file's
		// content is meaningful only for 2xx statuses.
		virtual Result<int> Download(std::string_view url, const std::filesystem::path& file) = 0;
	};

	// Runs the `curl` executable (part of Windows 10+, macOS and most Linux distributions), so the
	// editor needs no HTTP or TLS library. Only https:// URLs are accepted.
	class CurlHttpClient : public IHttpClient
	{
	public:
		Result<HttpResponse> Get(std::string_view url) override;
		Result<int> Download(std::string_view url, const std::filesystem::path& file) override;

		static constexpr std::chrono::seconds RequestTimeout{ 60 };
		static constexpr std::chrono::seconds DownloadTimeout{ 1800 };
	};

}
