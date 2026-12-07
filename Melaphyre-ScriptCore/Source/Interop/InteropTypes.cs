global using unsafe WriteStringFn = delegate* unmanaged[Cdecl]<void*, byte*, int, void>;

using System;
using System.Runtime.InteropServices;
using System.Text;

namespace Melaphyre.Interop
{
	// The managed half of Melaphyre/src/Melaphyre/Plugins/PluginInterop.h. Keep the layouts identical.

	/// <summary>UTF-8 text crossing the native boundary (not null-terminated).</summary>
	[StructLayout(LayoutKind.Sequential)]
	internal readonly unsafe struct InteropString
	{
		public readonly byte* Data;
		public readonly int Length;

		public InteropString(byte* data, int length)
		{
			Data = data;
			Length = length;
		}

		/// <summary>The text; invalid lengths or a null pointer read as empty.</summary>
		public string ToManaged() => Data == null || Length <= 0 ? string.Empty : Encoding.UTF8.GetString(Data, Length);
	}

	/// <summary>Status codes of the native functions (the Status... constants of PluginInterop.h).</summary>
	internal static class Status
	{
		public const int Ok = 1;
		public const int Failed = 0;
		public const int InvalidEntity = -1;
		public const int UnknownComponent = -2;
		public const int NoScene = -3;
		public const int InvalidArgument = -4;
	}

	/// <summary>
	/// UTF-8 bytes of a string in unmanaged memory, valid until disposed. Native calls get the text
	/// without pinning managed objects.
	/// </summary>
	internal unsafe struct Utf8Buffer : IDisposable
	{
		private byte* m_Data;

		public Utf8Buffer(string? text)
		{
			text ??= string.Empty;
			int capacity = Encoding.UTF8.GetMaxByteCount(text.Length);
			m_Data = (byte*)NativeMemory.Alloc((nuint)Math.Max(capacity, 1));
			int length = Encoding.UTF8.GetBytes(text, new Span<byte>(m_Data, capacity));
			Value = new InteropString(m_Data, length);
		}

		public InteropString Value { get; private set; }

		public void Dispose()
		{
			if (m_Data == null)
				return;
			NativeMemory.Free(m_Data);
			m_Data = null;
			Value = default;
		}
	}

	/// <summary>
	/// Receives a string written by native code through a WriteStringFn: pass <see cref="Context"/> and
	/// <see cref="Writer"/>, then read <see cref="Value"/>.
	/// </summary>
	internal unsafe sealed class StringReceiver : IDisposable
	{
		private readonly StringBuilder m_Text = new();
		private GCHandle m_Handle;

		public StringReceiver()
		{
			m_Handle = GCHandle.Alloc(this);
		}

		public void* Context => (void*)GCHandle.ToIntPtr(m_Handle);
		public static WriteStringFn Writer => &Write;
		public string Value => m_Text.ToString();
		public bool IsEmpty => m_Text.Length == 0;

		public void Dispose()
		{
			if (m_Handle.IsAllocated)
				m_Handle.Free();
		}

		[UnmanagedCallersOnly(CallConvs = new[] { typeof(System.Runtime.CompilerServices.CallConvCdecl) })]
		private static void Write(void* context, byte* data, int length)
		{
			try
			{
				if (context == null || data == null || length <= 0)
					return;
				if (GCHandle.FromIntPtr((IntPtr)context).Target is StringReceiver receiver)
					receiver.m_Text.Append(Encoding.UTF8.GetString(data, length));
			}
			catch (Exception exception)
			{
				Native.ReportInternalError("receiving a string from the engine", exception);
			}
		}
	}

	/// <summary>Functions of the engine (NativeApi in PluginInterop.h), in the same order.</summary>
	[StructLayout(LayoutKind.Sequential)]
	internal unsafe struct NativeApi
	{
		public uint Version;
		public uint Size;

		public delegate* unmanaged[Cdecl]<int, InteropString, void> Log;

		public delegate* unmanaged[Cdecl]<InteropString, ulong, void*, WriteStringFn, ulong> CreateEntity;
		public delegate* unmanaged[Cdecl]<ulong, int> DestroyEntity;
		public delegate* unmanaged[Cdecl]<InteropString, ulong> FindEntityByName;
		public delegate* unmanaged[Cdecl]<ulong, int> IsEntityValid;
		public delegate* unmanaged[Cdecl]<ulong, void*, WriteStringFn, int> GetEntityName;

		public delegate* unmanaged[Cdecl]<ulong, float*, int> GetPosition;
		public delegate* unmanaged[Cdecl]<ulong, float*, int> SetPosition;
		public delegate* unmanaged[Cdecl]<ulong, float*, int> GetRotation;
		public delegate* unmanaged[Cdecl]<ulong, float*, int> SetRotation;

		public delegate* unmanaged[Cdecl]<ulong, InteropString, int> HasComponent;
		public delegate* unmanaged[Cdecl]<ulong, InteropString, void*, WriteStringFn, int> AddComponent;
		public delegate* unmanaged[Cdecl]<ulong, InteropString, void*, WriteStringFn, int> RemoveComponent;
		public delegate* unmanaged[Cdecl]<ulong, InteropString, void*, WriteStringFn, int> GetComponentJson;
		public delegate* unmanaged[Cdecl]<ulong, InteropString, InteropString, void*, WriteStringFn, int> SetComponentFieldsJson;
		public delegate* unmanaged[Cdecl]<ulong, InteropString, InteropString, InteropString, void*, WriteStringFn, int> InvokeComponentMethodJson;

		public delegate* unmanaged[Cdecl]<int, int, int> GetKey;
		public delegate* unmanaged[Cdecl]<double*, float*, float*, void> GetTime;
		public delegate* unmanaged[Cdecl]<float*, float*, float, uint, ulong*, float*, int> Raycast;

		public delegate* unmanaged[Cdecl]<int, InteropString, InteropString, InteropString, int, void*, WriteStringFn, int> RegisterEditorCommand;
		public delegate* unmanaged[Cdecl]<int, InteropString, InteropString, int, void*, WriteStringFn, int> RegisterScriptFunction;
		public delegate* unmanaged[Cdecl]<int, int> UnregisterPlugin;

		public delegate* unmanaged[Cdecl]<InteropString, InteropString, void*, WriteStringFn, int> InvokeNetworkJson;

		public delegate* unmanaged[Cdecl]<InteropString, InteropString, void*, WriteStringFn, int> InvokeEngineJson;

		public delegate* unmanaged[Cdecl]<InteropString, int, uint> ProfilerRegisterScope;
		public delegate* unmanaged[Cdecl]<uint, ulong> ProfilerBeginCallback;
		public delegate* unmanaged[Cdecl]<uint, ulong, ulong> ProfilerEndCallback;
		public delegate* unmanaged[Cdecl]<ulong, InteropString, void> ProfilerReportUnclosed;
		public delegate* unmanaged[Cdecl]<uint, int> ProfilerBeginSample;
		public delegate* unmanaged[Cdecl]<uint, int> ProfilerEndSample;
		public delegate* unmanaged[Cdecl]<int, void*, WriteStringFn, void> ProfilerDescribeSampleStatus;
		public delegate* unmanaged[Cdecl]<uint> ProfilerGetSampleDepth;
		public delegate* unmanaged[Cdecl]<uint, uint> ProfilerCloseSamples;
		public delegate* unmanaged[Cdecl]<int*, double*, double*, int> ProfilerGetState;
		public delegate* unmanaged[Cdecl]<int, int> ProfilerSetEnabled;
	}

	/// <summary>Functions of this assembly the engine calls (ManagedApi in PluginInterop.h).</summary>
	[StructLayout(LayoutKind.Sequential)]
	internal unsafe struct ManagedApi
	{
		public uint Version;
		public uint Size;

		public delegate* unmanaged[Cdecl]<int, InteropString, InteropString, void*, WriteStringFn, int> LoadPlugin;
		public delegate* unmanaged[Cdecl]<int, int> UnloadPlugin;
		public delegate* unmanaged[Cdecl]<int> UnloadAllPlugins;
		public delegate* unmanaged[Cdecl]<void> OnSceneStart;
		public delegate* unmanaged[Cdecl]<void> OnSceneStop;
		public delegate* unmanaged[Cdecl]<float, void> OnUpdate;
		public delegate* unmanaged[Cdecl]<float, void> OnFixedUpdate;
		public delegate* unmanaged[Cdecl]<int, InteropString, void*, WriteStringFn, int> InvokeHandler;
		public delegate* unmanaged[Cdecl]<int, uint, InteropString, InteropString, ulong, void> OnNetworkEvent;
		public delegate* unmanaged[Cdecl]<InteropString, InteropString, void> OnEngineEvent;
	}
}
