#pragma once

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace Melaphyre {

	// File-level dependencies between project files ("Assets/Models/Helmet.gltf" depends on
	// "Assets/Models/Helmet.bin" and its images). When a dependency changes, its dependents are
	// re-imported (Docs/Design/Assets.md §9.2). Paths are project-relative.
	class AssetDependencyGraph
	{
	public:
		// Replaces the dependencies of `dependent`.
		void SetDependencies(const std::string& dependent, const std::vector<std::string>& dependencies);
		// Adds to the dependencies of `dependent` (sub-asset imports read different files).
		void AddDependencies(const std::string& dependent, const std::vector<std::string>& dependencies);
		void RemoveDependent(const std::string& dependent);
		// Renames a file in both roles.
		void Rename(const std::string& from, const std::string& to);
		void Clear();

		std::vector<std::string> GetDependencies(std::string_view dependent) const;
		std::vector<std::string> GetDependents(std::string_view dependency) const;
	private:
		std::map<std::string, std::set<std::string>, std::less<>> m_Dependencies; // dependent -> dependencies
		std::map<std::string, std::set<std::string>, std::less<>> m_Dependents;   // dependency -> dependents
	};

}
