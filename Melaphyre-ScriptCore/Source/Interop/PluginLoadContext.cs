using System;
using System.IO;
using System.Reflection;
using System.Runtime.Loader;

namespace Melaphyre.Interop
{
	/// <summary>
	/// The collectible load context of one plugin. Dependencies resolve next to the plugin (its
	/// .deps.json); Melaphyre.ScriptCore always resolves to the engine's copy so plugin classes derive
	/// from this assembly's <see cref="Plugin"/>; framework assemblies come from the default context.
	/// </summary>
	internal sealed class PluginLoadContext : AssemblyLoadContext
	{
		private static readonly string s_ScriptCoreName = typeof(Plugin).Assembly.GetName().Name!;

		private readonly string m_AssemblyPath;
		private readonly AssemblyDependencyResolver m_Resolver;

		public PluginLoadContext(string pluginName, string assemblyPath)
			: base($"Plugin '{pluginName}'", isCollectible: true)
		{
			m_AssemblyPath = assemblyPath;
			m_Resolver = new AssemblyDependencyResolver(assemblyPath);
		}

		public Assembly LoadPluginAssembly() => LoadFromFileBytes(m_AssemblyPath);

		protected override Assembly? Load(AssemblyName assemblyName)
		{
			if (string.Equals(assemblyName.Name, s_ScriptCoreName, StringComparison.OrdinalIgnoreCase))
				return typeof(Plugin).Assembly;
			string? path = m_Resolver.ResolveAssemblyToPath(assemblyName);
			return path is null ? null : LoadFromFileBytes(path);
		}

		protected override IntPtr LoadUnmanagedDll(string unmanagedDllName)
		{
			string? path = m_Resolver.ResolveUnmanagedDllToPath(unmanagedDllName);
			return path is null ? IntPtr.Zero : LoadUnmanagedDllFromPath(path);
		}

		// From memory, so the files stay unlocked: the editor rebuilds a plugin while it is loaded.
		private Assembly LoadFromFileBytes(string path)
		{
			using var image = new MemoryStream(File.ReadAllBytes(path), writable: false);
			string symbolsPath = Path.ChangeExtension(path, ".pdb");
			if (!File.Exists(symbolsPath))
				return LoadFromStream(image);
			using var symbols = new MemoryStream(File.ReadAllBytes(symbolsPath), writable: false);
			return LoadFromStream(image, symbols);
		}
	}
}
