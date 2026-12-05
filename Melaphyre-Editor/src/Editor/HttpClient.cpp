#include "HttpClient.h"

#include "Melaphyre/Core/CommandLine.h"
#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/Platform.h"
#include "Melaphyre/Core/Version.h"

#include <spdlog/fmt/fmt.h>

namespace Melaphyre {

	namespace {

		Result<void> CheckUrl(std::string_view url)
		{
			if (!url.starts_with("https://") || url.find_first_of(" \t\r\n\"") != std::string_view::npos)
				return Error("refusing to fetch '{}': only https:// URLs without spaces are allowed", url);
			return {};
		}

		std::vector<std::string> CommonArguments(std::chrono::seconds timeout)
		{
			// --disable (first) ignores the user's .curlrc; --globoff keeps '[' and '{' in URLs taken
			// from remote JSON from expanding into many requests.
			return { "--disable", "--globoff", "--silent", "--show-error", "--location", "--max-redirs", "5", "--proto", "=https", "--max-time", std::to_string(timeout.count()),
				"--user-agent", fmt::format("Melaphyre-Editor/{}", VersionString) };
		}

		Result<ProcessResult> RunCurl(const std::vector<std::string>& arguments, std::chrono::seconds timeout)
		{
			Result<std::filesystem::path> curl = Process::FindExecutable("curl");
			if (curl.IsError())
				return Error("the curl executable was not found on PATH (it is needed to download from the internet)");
			ProcessRunOptions options;
			// curl enforces --max-time itself; the extra margin covers its start-up.
			options.Timeout = std::chrono::duration_cast<std::chrono::milliseconds>(timeout) + std::chrono::seconds(15);
			Result<ProcessResult> result = Process::Run(*curl, arguments, options);
			if (result.IsError())
				return result;
			if (result->TimedOut)
				return Error("the request timed out after {} s", timeout.count());
			if (result->ExitCode != 0)
			{
				std::string message = result->StdErr;
				while (!message.empty() && (message.back() == '\n' || message.back() == '\r'))
					message.pop_back();
				return Error("curl failed (exit code {}): {}", result->ExitCode, message.empty() ? std::string("no details") : message);
			}
			return result;
		}

		Result<int> ParseStatus(std::string_view text)
		{
			while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
				text.remove_suffix(1);
			Result<int> status = CommandLine::ParseInteger<int>(text);
			if (status.IsError())
				return Error("curl reported no HTTP status");
			return status;
		}

	}

	Result<HttpResponse> CurlHttpClient::Get(std::string_view url)
	{
		if (Result<void> valid = CheckUrl(url); valid.IsError())
			return Error(valid.GetError());
		std::vector<std::string> arguments = CommonArguments(RequestTimeout);
		arguments.insert(arguments.end(), { "--compressed", "--write-out", "\n%{http_code}", std::string(url) });
		Result<ProcessResult> result = RunCurl(arguments, RequestTimeout);
		if (result.IsError())
			return Error(result.GetError());

		// The status follows the body on its own line.
		const std::string& output = result->StdOut;
		const size_t newline = output.rfind('\n');
		if (newline == std::string::npos)
			return Error("curl reported no HTTP status");
		Result<int> status = ParseStatus(std::string_view(output).substr(newline + 1));
		if (status.IsError())
			return Error(status.GetError());
		HttpResponse response;
		response.Status = *status;
		response.Body = output.substr(0, newline);
		return response;
	}

	Result<int> CurlHttpClient::Download(std::string_view url, const std::filesystem::path& file)
	{
		if (Result<void> valid = CheckUrl(url); valid.IsError())
			return Error(valid.GetError());
		std::vector<std::string> arguments = CommonArguments(DownloadTimeout);
		arguments.insert(arguments.end(), { "--output", FileSystem::ToUTF8(file), "--write-out", "%{http_code}", std::string(url) });
		Result<ProcessResult> result = RunCurl(arguments, DownloadTimeout);
		if (result.IsError())
			return Error(result.GetError());
		return ParseStatus(result->StdOut);
	}

}
