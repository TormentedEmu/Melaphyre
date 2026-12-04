#include "mppch.h"
#include "AssetDependencyGraph.h"

namespace Melaphyre {

	void AssetDependencyGraph::SetDependencies(const std::string& dependent, const std::vector<std::string>& dependencies)
	{
		RemoveDependent(dependent);
		AddDependencies(dependent, dependencies);
	}

	void AssetDependencyGraph::AddDependencies(const std::string& dependent, const std::vector<std::string>& dependencies)
	{
		for (const std::string& dependency : dependencies)
		{
			if (dependency == dependent)
				continue;
			m_Dependencies[dependent].insert(dependency);
			m_Dependents[dependency].insert(dependent);
		}
	}

	void AssetDependencyGraph::RemoveDependent(const std::string& dependent)
	{
		const auto it = m_Dependencies.find(dependent);
		if (it == m_Dependencies.end())
			return;
		for (const std::string& dependency : it->second)
		{
			const auto reverse = m_Dependents.find(dependency);
			if (reverse == m_Dependents.end())
				continue;
			reverse->second.erase(dependent);
			if (reverse->second.empty())
				m_Dependents.erase(reverse);
		}
		m_Dependencies.erase(it);
	}

	void AssetDependencyGraph::Rename(const std::string& from, const std::string& to)
	{
		const std::vector<std::string> dependencies = GetDependencies(from);
		const std::vector<std::string> dependents = GetDependents(from);
		RemoveDependent(from);
		for (const std::string& dependent : dependents)
		{
			std::vector<std::string> updated = GetDependencies(dependent);
			std::replace(updated.begin(), updated.end(), from, to);
			SetDependencies(dependent, updated);
		}
		AddDependencies(to, dependencies);
	}

	void AssetDependencyGraph::Clear()
	{
		m_Dependencies.clear();
		m_Dependents.clear();
	}

	std::vector<std::string> AssetDependencyGraph::GetDependencies(std::string_view dependent) const
	{
		const auto it = m_Dependencies.find(dependent);
		return it == m_Dependencies.end() ? std::vector<std::string>() : std::vector<std::string>(it->second.begin(), it->second.end());
	}

	std::vector<std::string> AssetDependencyGraph::GetDependents(std::string_view dependency) const
	{
		const auto it = m_Dependents.find(dependency);
		return it == m_Dependents.end() ? std::vector<std::string>() : std::vector<std::string>(it->second.begin(), it->second.end());
	}

}
