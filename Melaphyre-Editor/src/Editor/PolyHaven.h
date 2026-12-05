#pragma once

#include "Commands/CommandError.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Melaphyre {

	class IHttpClient;

	// Poly Haven's public API (https://api.polyhaven.com), HDRIs only (Docs/Design/Editor.md §13.10).
	// The assets are CC0; the API terms ask for a "Powered by Poly Haven" credit near the content and a
	// User-Agent naming the software (CurlHttpClient sends "Melaphyre-Editor/<version>").
	struct PolyHavenAsset
	{
		std::string ID;
		std::string Name;
		std::vector<std::string> Categories;
		std::vector<std::string> Tags;
		std::vector<std::string> Authors;
		int64_t DatePublished = 0; // Unix seconds
		int64_t DownloadCount = 0;
		std::array<int64_t, 2> MaxResolution{ 0, 0 };
		std::string ThumbnailUrl; // rewritten to JPEG
	};

	struct PolyHavenFile
	{
		std::string Resolution; // "1k", "2k", ...
		std::string Url;
		uint64_t Size = 0;
		std::string Md5;
	};

	struct PolyHavenQuery
	{
		std::string Text;     // matches the id, name, tags and categories (case-insensitive, every word)
		std::string Category; // exact category name; empty: all
		std::string Sort = "popular"; // popular | newest | name
	};

	// Pure parsing and querying (unit-tested with recorded JSON).
	class PolyHavenCatalog
	{
	public:
		static Result<PolyHavenCatalog> Parse(std::string_view assetsJson);
		// The .hdr files of /files/{id}, sorted by resolution (1k first).
		static Result<std::vector<PolyHavenFile>> ParseHdrFiles(std::string_view filesJson);
		// "...?width=256&height=256&format=webp" -> JPEG of `width` pixels (stb_image cannot decode WebP).
		static std::string RewriteThumbnailUrl(std::string_view url, uint32_t width);

		std::vector<const PolyHavenAsset*> Query(const PolyHavenQuery& query) const;
		const PolyHavenAsset* Find(std::string_view id) const;
		// Category -> number of assets, sorted by name.
		std::vector<std::pair<std::string, size_t>> GetCategories() const;
		size_t GetCount() const { return m_Assets.size(); }
	private:
		std::vector<PolyHavenAsset> m_Assets; // sorted by id
	};

	// Fetches the catalogue (cached for 12 hours in the cache directory, used offline when the network
	// fails) and downloads files with size and MD5 verification.
	class PolyHavenClient
	{
	public:
		static constexpr std::string_view ApiUrl = "https://api.polyhaven.com";

		PolyHavenClient(IHttpClient& http, std::filesystem::path cacheDirectory);

		struct CatalogResult
		{
			PolyHavenCatalog Catalog;
			std::string FetchedAt; // ISO 8601
			bool Offline = false;  // the network failed and the cache was used
		};

		Expected<CatalogResult> GetCatalog(bool refresh);
		Expected<std::vector<PolyHavenFile>> GetHdrFiles(std::string_view id);
		// Downloads `file` to `target` (atomically: a temporary file, verified, then renamed).
		std::optional<CommandError> Download(const PolyHavenFile& file, const std::filesystem::path& target);
	private:
		Expected<std::string> Fetch(const std::string& url);
	private:
		IHttpClient& m_Http;
		std::filesystem::path m_CacheDirectory;
	};

	// RFC 1321 MD5 as 32 lowercase hex digits (download integrity checks; not for security).
	std::string Md5Hex(std::string_view bytes);

}
