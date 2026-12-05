#include "PolyHaven.h"

#include "Editor/HttpClient.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/StringUtils.h"

#include <spdlog/fmt/fmt.h>

#include <algorithm>
#include <chrono>
#include <cstring>

namespace Melaphyre {

	namespace {

		constexpr int64_t CatalogMaxAgeSeconds = 12 * 60 * 60;

		std::string ToLower(std::string_view text)
		{
			std::string lower(text);
			for (char& character : lower)
				character = StringUtils::ToLowerASCII(character);
			return lower;
		}

		std::vector<std::string> Strings(const Json& array)
		{
			std::vector<std::string> strings;
			if (!array.is_array())
				return strings;
			for (const Json& element : array)
			{
				if (element.is_string())
					strings.push_back(element.get<std::string>());
			}
			return strings;
		}

		int64_t ResolutionValue(std::string_view resolution)
		{
			// "2k" -> 2, "16k" -> 16; unknown spellings sort last.
			int64_t value = 0;
			for (char character : resolution)
			{
				if (character < '0' || character > '9')
					break;
				value = value * 10 + (character - '0');
			}
			return value == 0 ? 1000000 : value;
		}

		int64_t NowUnix()
		{
			return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
		}

		// --- MD5 (RFC 1321) ------------------------------------------------------------------------

		uint32_t RotateLeft(uint32_t value, uint32_t count)
		{
			return (value << count) | (value >> (32 - count));
		}

		void Md5Block(std::array<uint32_t, 4>& state, const uint8_t* block)
		{
			static constexpr uint32_t Shifts[64] = { 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20,
				4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21 };
			static constexpr uint32_t Constants[64] = { 0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8, 0x8b44f7af,
				0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681,
				0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
				0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665, 0xf4292244,
				0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235,
				0x2ad7d2bb, 0xeb86d391 };

			uint32_t words[16];
			for (int i = 0; i < 16; i++)
				words[i] = static_cast<uint32_t>(block[i * 4]) | (static_cast<uint32_t>(block[i * 4 + 1]) << 8) | (static_cast<uint32_t>(block[i * 4 + 2]) << 16) | (static_cast<uint32_t>(block[i * 4 + 3]) << 24);

			uint32_t a = state[0];
			uint32_t b = state[1];
			uint32_t c = state[2];
			uint32_t d = state[3];
			for (uint32_t i = 0; i < 64; i++)
			{
				uint32_t f = 0;
				uint32_t g = 0;
				if (i < 16)
				{
					f = (b & c) | (~b & d);
					g = i;
				}
				else if (i < 32)
				{
					f = (d & b) | (~d & c);
					g = (5 * i + 1) % 16;
				}
				else if (i < 48)
				{
					f = b ^ c ^ d;
					g = (3 * i + 5) % 16;
				}
				else
				{
					f = c ^ (b | ~d);
					g = (7 * i) % 16;
				}
				const uint32_t next = d;
				d = c;
				c = b;
				b = b + RotateLeft(a + f + Constants[i] + words[g], Shifts[i]);
				a = next;
			}
			state[0] += a;
			state[1] += b;
			state[2] += c;
			state[3] += d;
		}

	}

	std::string Md5Hex(std::string_view bytes)
	{
		std::array<uint32_t, 4> state = { 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 };
		const uint64_t bitLength = static_cast<uint64_t>(bytes.size()) * 8;
		size_t offset = 0;
		for (; offset + 64 <= bytes.size(); offset += 64)
			Md5Block(state, reinterpret_cast<const uint8_t*>(bytes.data()) + offset);

		// Padding: 0x80, zeros, then the bit length (little-endian), to a multiple of 64 bytes.
		uint8_t tail[128] = {};
		const size_t remaining = bytes.size() - offset;
		if (remaining > 0)
			std::memcpy(tail, bytes.data() + offset, remaining);
		tail[remaining] = 0x80;
		const size_t tailSize = remaining < 56 ? 64 : 128;
		for (int i = 0; i < 8; i++)
			tail[tailSize - 8 + i] = static_cast<uint8_t>(bitLength >> (8 * i));
		for (size_t block = 0; block < tailSize; block += 64)
			Md5Block(state, tail + block);

		std::string hex;
		for (uint32_t word : state)
		{
			for (int i = 0; i < 4; i++)
				hex += fmt::format("{:02x}", (word >> (8 * i)) & 0xFF);
		}
		return hex;
	}

	Result<PolyHavenCatalog> PolyHavenCatalog::Parse(std::string_view assetsJson)
	{
		Result<Json> document = JsonUtils::Parse(assetsJson);
		if (document.IsError())
			return Error("the Poly Haven catalogue is not valid JSON: {}", document.GetError());
		if (!document->is_object())
			return Error("the Poly Haven catalogue is not a JSON object");

		PolyHavenCatalog catalog;
		for (const auto& [id, entry] : document->items())
		{
			// Ids become file names and URL parts: only plain identifiers are accepted from the
			// network or the cache file ("../x" would write outside the project).
			const bool plainID = !id.empty() && id.size() <= 128 && std::all_of(id.begin(), id.end(), [](char character) {
				return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || (character >= '0' && character <= '9') || character == '_' || character == '-';
			});
			if (!entry.is_object() || !plainID)
				continue;
			PolyHavenAsset asset;
			asset.ID = id;
			asset.Name = JsonUtils::GetString(entry, "name").value_or(id);
			asset.Categories = Strings(entry.value("categories", Json::array()));
			asset.Tags = Strings(entry.value("tags", Json::array()));
			if (const Json* authors = JsonUtils::Find(entry, "authors"); authors && authors->is_object())
			{
				for (const auto& [author, role] : authors->items())
					asset.Authors.push_back(author);
			}
			asset.DatePublished = JsonUtils::GetInteger(entry, "date_published").value_or(0);
			asset.DownloadCount = JsonUtils::GetInteger(entry, "download_count").value_or(0);
			if (const Json* resolution = JsonUtils::Find(entry, "max_resolution"); resolution && resolution->is_array() && resolution->size() == 2 && (*resolution)[0].is_number_integer() && (*resolution)[1].is_number_integer())
				asset.MaxResolution = { (*resolution)[0].get<int64_t>(), (*resolution)[1].get<int64_t>() };
			asset.ThumbnailUrl = RewriteThumbnailUrl(JsonUtils::GetString(entry, "thumbnail_url").value_or(""), 256);
			catalog.m_Assets.push_back(std::move(asset));
		}
		std::sort(catalog.m_Assets.begin(), catalog.m_Assets.end(), [](const PolyHavenAsset& left, const PolyHavenAsset& right) { return left.ID < right.ID; });
		return catalog;
	}

	Result<std::vector<PolyHavenFile>> PolyHavenCatalog::ParseHdrFiles(std::string_view filesJson)
	{
		Result<Json> document = JsonUtils::Parse(filesJson);
		if (document.IsError())
			return Error("the Poly Haven file list is not valid JSON: {}", document.GetError());
		const Json* hdri = JsonUtils::Find(*document, "hdri");
		if (!hdri || !hdri->is_object())
			return Error("the Poly Haven file list has no \"hdri\" section");
		std::vector<PolyHavenFile> files;
		for (const auto& [resolution, formats] : hdri->items())
		{
			const Json* hdr = JsonUtils::Find(formats, "hdr");
			if (!hdr)
				continue;
			PolyHavenFile file;
			file.Resolution = resolution;
			file.Url = JsonUtils::GetString(*hdr, "url").value_or("");
			file.Size = static_cast<uint64_t>(std::max<int64_t>(0, JsonUtils::GetInteger(*hdr, "size").value_or(0)));
			file.Md5 = ToLower(JsonUtils::GetString(*hdr, "md5").value_or(""));
			if (!file.Url.empty())
				files.push_back(std::move(file));
		}
		std::sort(files.begin(), files.end(), [](const PolyHavenFile& left, const PolyHavenFile& right) { return ResolutionValue(left.Resolution) < ResolutionValue(right.Resolution); });
		return files;
	}

	std::string PolyHavenCatalog::RewriteThumbnailUrl(std::string_view url, uint32_t width)
	{
		if (url.empty())
			return {};
		const size_t query = url.find('?');
		std::string base(url.substr(0, query));
		std::string version;
		if (query != std::string_view::npos)
		{
			// Keep the cache-busting version parameter.
			const std::string_view parameters = url.substr(query + 1);
			size_t start = 0;
			while (start < parameters.size())
			{
				const size_t end = std::min(parameters.find('&', start), parameters.size());
				const std::string_view parameter = parameters.substr(start, end - start);
				if (parameter.starts_with("v="))
					version = "&" + std::string(parameter);
				start = end + 1;
			}
		}
		return fmt::format("{}?width={}&format=jpg{}", base, width, version);
	}

	std::vector<const PolyHavenAsset*> PolyHavenCatalog::Query(const PolyHavenQuery& query) const
	{
		std::vector<std::string> words;
		const std::string text = ToLower(query.Text);
		for (size_t start = 0; start < text.size();)
		{
			const size_t end = std::min(text.find(' ', start), text.size());
			if (end > start)
				words.push_back(text.substr(start, end - start));
			start = end + 1;
		}

		std::vector<const PolyHavenAsset*> results;
		for (const PolyHavenAsset& asset : m_Assets)
		{
			if (!query.Category.empty() && std::find(asset.Categories.begin(), asset.Categories.end(), query.Category) == asset.Categories.end())
				continue;
			std::string haystack = ToLower(asset.ID + " " + asset.Name);
			for (const std::string& tag : asset.Tags)
				haystack += " " + ToLower(tag);
			for (const std::string& category : asset.Categories)
				haystack += " " + ToLower(category);
			if (std::all_of(words.begin(), words.end(), [&](const std::string& word) { return haystack.find(word) != std::string::npos; }))
				results.push_back(&asset);
		}
		std::stable_sort(results.begin(), results.end(), [&](const PolyHavenAsset* left, const PolyHavenAsset* right) {
			if (query.Sort == "newest")
				return left->DatePublished > right->DatePublished;
			if (query.Sort == "name")
				return ToLower(left->Name) < ToLower(right->Name);
			return left->DownloadCount > right->DownloadCount;
		});
		return results;
	}

	const PolyHavenAsset* PolyHavenCatalog::Find(std::string_view id) const
	{
		const auto it = std::lower_bound(m_Assets.begin(), m_Assets.end(), id, [](const PolyHavenAsset& asset, std::string_view key) { return asset.ID < key; });
		return it != m_Assets.end() && it->ID == id ? &*it : nullptr;
	}

	std::vector<std::pair<std::string, size_t>> PolyHavenCatalog::GetCategories() const
	{
		std::vector<std::pair<std::string, size_t>> categories;
		for (const PolyHavenAsset& asset : m_Assets)
		{
			for (const std::string& category : asset.Categories)
			{
				auto it = std::find_if(categories.begin(), categories.end(), [&](const auto& entry) { return entry.first == category; });
				if (it == categories.end())
					categories.emplace_back(category, 1);
				else
					it->second++;
			}
		}
		std::sort(categories.begin(), categories.end());
		return categories;
	}

	PolyHavenClient::PolyHavenClient(IHttpClient& http, std::filesystem::path cacheDirectory)
		: m_Http(http), m_CacheDirectory(std::move(cacheDirectory))
	{
	}

	Expected<std::string> PolyHavenClient::Fetch(const std::string& url)
	{
		Result<HttpResponse> response = m_Http.Get(url);
		if (response.IsError())
			return CommandError::Make(ErrorCode::NetworkError, fmt::format("Cannot reach Poly Haven: {}", response.GetError()), "Check the internet connection.").WithData("url", url);
		if (response->Status < 200 || response->Status >= 300)
			return CommandError::Make(ErrorCode::HttpError, fmt::format("Poly Haven answered HTTP {} for {}", response->Status, url)).WithData("url", url).WithData("status", response->Status);
		return std::move(response->Body);
	}

	Expected<PolyHavenClient::CatalogResult> PolyHavenClient::GetCatalog(bool refresh)
	{
		const std::filesystem::path cacheFile = m_CacheDirectory / "assets.json";
		const std::filesystem::path infoFile = m_CacheDirectory / "assets.info.json";

		std::optional<std::string> cached;
		std::string fetchedAt;
		int64_t fetchedUnix = 0;
		if (Result<std::string> info = FileSystem::ReadText(infoFile); info.IsOk())
		{
			if (Result<Json> parsed = JsonUtils::Parse(*info); parsed.IsOk())
			{
				fetchedAt = JsonUtils::GetString(*parsed, "fetchedAt").value_or("");
				fetchedUnix = JsonUtils::GetInteger(*parsed, "fetchedAtUnix").value_or(0);
			}
		}
		if (Result<std::string> text = FileSystem::ReadText(cacheFile); text.IsOk())
			cached = std::move(*text);

		const bool fresh = cached && !refresh && NowUnix() - fetchedUnix < CatalogMaxAgeSeconds;
		bool offline = false;
		if (!fresh)
		{
			Expected<std::string> body = Fetch(fmt::format("{}/assets?type=hdris", ApiUrl));
			if (body)
			{
				if (Result<PolyHavenCatalog> catalog = PolyHavenCatalog::Parse(*body); catalog.IsError())
					return CommandError::Make(ErrorCode::InvalidFile, catalog.GetError());
				cached = std::move(*body);
				fetchedAt = FormatUtcTimestamp();
				if (Result<void> folder = FileSystem::CreateDirectories(m_CacheDirectory); folder.IsOk())
				{
					static_cast<void>(FileSystem::WriteTextAtomic(cacheFile, *cached));
					static_cast<void>(FileSystem::WriteTextAtomic(infoFile, JsonUtils::Dump(Json{ { "fetchedAt", fetchedAt }, { "fetchedAtUnix", NowUnix() } })));
				}
			}
			else if (!cached)
				return body.GetError();
			else
				offline = true;
		}

		Result<PolyHavenCatalog> catalog = PolyHavenCatalog::Parse(*cached);
		if (catalog.IsError())
			return CommandError::Make(ErrorCode::InvalidFile, fmt::format("The cached Poly Haven catalogue is damaged: {}", catalog.GetError()), "Pass \"refresh\": true.");
		return CatalogResult{ std::move(*catalog), fetchedAt, offline };
	}

	Expected<std::vector<PolyHavenFile>> PolyHavenClient::GetHdrFiles(std::string_view id)
	{
		Expected<std::string> body = Fetch(fmt::format("{}/files/{}", ApiUrl, id));
		if (!body)
			return body.GetError();
		Result<std::vector<PolyHavenFile>> files = PolyHavenCatalog::ParseHdrFiles(*body);
		if (files.IsError())
			return CommandError::Make(ErrorCode::InvalidFile, files.GetError());
		return std::move(*files);
	}

	std::optional<CommandError> PolyHavenClient::Download(const PolyHavenFile& file, const std::filesystem::path& target)
	{
		std::filesystem::path temporary = target;
		temporary += ".part";
		if (Result<void> folder = FileSystem::CreateDirectories(target.parent_path()); folder.IsError())
			return CommandError::Make(ErrorCode::IoError, folder.GetError());
		auto discard = [&temporary] {
			std::error_code error;
			std::filesystem::remove(temporary, error);
		};

		Result<int> status = m_Http.Download(file.Url, temporary);
		if (status.IsError())
		{
			discard();
			return CommandError::Make(ErrorCode::NetworkError, fmt::format("Cannot download {}: {}", file.Url, status.GetError())).WithData("url", file.Url);
		}
		if (*status < 200 || *status >= 300)
		{
			discard();
			return CommandError::Make(ErrorCode::HttpError, fmt::format("HTTP {} for {}", *status, file.Url)).WithData("url", file.Url).WithData("status", *status);
		}
		Result<ScopedBuffer> bytes = FileSystem::ReadBinary(temporary);
		if (bytes.IsError())
		{
			discard();
			return CommandError::Make(ErrorCode::IoError, bytes.GetError());
		}
		if (file.Size != 0 && bytes->Size() != file.Size)
		{
			discard();
			return CommandError::Make(ErrorCode::IntegrityError, fmt::format("The download has {} bytes, expected {}", bytes->Size(), file.Size)).WithData("expected", file.Size).WithData("actual", bytes->Size());
		}
		if (!file.Md5.empty())
		{
			const std::string md5 = Md5Hex(std::string_view(reinterpret_cast<const char*>(bytes->Data()), bytes->Size()));
			if (md5 != file.Md5)
			{
				discard();
				return CommandError::Make(ErrorCode::IntegrityError, fmt::format("The download's MD5 is {}, expected {}", md5, file.Md5)).WithData("expected", file.Md5).WithData("actual", md5);
			}
		}
		std::error_code error;
		std::filesystem::rename(temporary, target, error);
		if (error)
		{
			discard();
			return CommandError::Make(ErrorCode::IoError, fmt::format("Cannot move the download into place: {}", error.message()));
		}
		return std::nullopt;
	}

}
