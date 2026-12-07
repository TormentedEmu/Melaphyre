#include "mppch.h"
#include "AudioClipLoader.h"

#include "Melaphyre/Core/FileSystem.h"
#include "Melaphyre/Core/VirtualFileSystem.h"

#include <miniaudio.h>

namespace Melaphyre {

	namespace {

		constexpr ma_uint64 DecodeChunkFrames = 4096;
		constexpr std::array<AudioFileFormat, 4> TrialOrder = { AudioFileFormat::Wav, AudioFileFormat::Flac, AudioFileFormat::Vorbis, AudioFileFormat::Mp3 };

		ma_encoding_format ToEncodingFormat(AudioFileFormat format)
		{
			switch (format)
			{
				case AudioFileFormat::Wav: return ma_encoding_format_wav;
				case AudioFileFormat::Flac: return ma_encoding_format_flac;
				case AudioFileFormat::Mp3: return ma_encoding_format_mp3;
				case AudioFileFormat::Vorbis: return ma_encoding_format_vorbis;
				case AudioFileFormat::None: break;
			}
			return ma_encoding_format_unknown;
		}

		// ma_decoder over borrowed bytes (miniaudio does not copy them: they must outlive the decoder).
		class MemoryDecoder
		{
		public:
			MemoryDecoder() = default;
			~MemoryDecoder()
			{
				if (m_Initialized)
					ma_decoder_uninit(&m_Decoder);
			}

			MemoryDecoder(const MemoryDecoder&) = delete;
			MemoryDecoder& operator=(const MemoryDecoder&) = delete;

			// Tries `hint` first, then every supported format (trial and error, so a wrong extension
			// still decodes); MP3 last because its frame-sync search is the most permissive.
			Result<AudioFileFormat> Open(std::span<const uint8_t> data, std::string_view name, AudioFileFormat hint)
			{
				MP_CORE_ASSERT(!m_Initialized, "MemoryDecoder opened twice");
				if (data.empty())
					return Error("audio clip '{}' is empty", name);

				std::vector<AudioFileFormat> candidates;
				if (hint != AudioFileFormat::None)
					candidates.push_back(hint);
				for (AudioFileFormat format : TrialOrder)
				{
					if (format != hint)
						candidates.push_back(format);
				}

				ma_result lastResult = MA_INVALID_FILE;
				for (AudioFileFormat format : candidates)
				{
					// f32 at the file's own channel count and sample rate.
					ma_decoder_config config = ma_decoder_config_init(ma_format_f32, 0, 0);
					config.encodingFormat = ToEncodingFormat(format);
					lastResult = ma_decoder_init_memory(data.data(), data.size(), &config, &m_Decoder);
					if (lastResult == MA_SUCCESS)
					{
						m_Initialized = true;
						return format;
					}
				}
				return Error("audio clip '{}' is not a readable WAV, FLAC, MP3 or Ogg Vorbis file ({})", name, ma_result_description(lastResult));
			}

			ma_decoder* Get() { return &m_Decoder; }
		private:
			ma_decoder m_Decoder{};
			bool m_Initialized = false;
		};

		struct DecodedAudio
		{
			AudioClipInfo Info;
			std::vector<float> Samples; // empty unless kept
			bool SamplesKept = false;
		};

		enum class KeepSamples
		{
			Never = 0, // count frames only
			UpToLimit, // keep while the decoded size stays within the limit, then count only
			Always     // keep everything; fail beyond MaxDecodedSizeBytes
		};

		char ToLowerASCII(char character)
		{
			return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a') : character;
		}

		Result<DecodedAudio> DecodeAll(std::span<const uint8_t> data, std::string_view name, AudioFileFormat hint, KeepSamples keep, uint64_t keepLimitBytes = 0)
		{
			MemoryDecoder decoder;
			Result<AudioFileFormat> format = decoder.Open(data, name, hint);
			if (format.IsError())
				return Error(format.GetError());

			ma_format sampleFormat = ma_format_unknown;
			ma_uint32 channels = 0;
			ma_uint32 sampleRate = 0;
			if (ma_result result = ma_decoder_get_data_format(decoder.Get(), &sampleFormat, &channels, &sampleRate, nullptr, 0); result != MA_SUCCESS)
				return Error("audio clip '{}': cannot read the data format ({})", name, ma_result_description(result));
			if (channels == 0 || channels > MA_MAX_CHANNELS || sampleRate == 0)
				return Error("audio clip '{}': unsupported layout ({} channels at {} Hz)", name, channels, sampleRate);

			DecodedAudio decoded;
			decoded.Info.Format = *format;
			decoded.Info.Channels = channels;
			decoded.Info.SampleRate = sampleRate;
			decoded.SamplesKept = keep != KeepSamples::Never;

			const uint64_t limitBytes = keep == KeepSamples::Always ? AudioClipLoader::MaxDecodedSizeBytes : std::min(keepLimitBytes, AudioClipLoader::MaxDecodedSizeBytes);
			std::vector<float> scratch;
			uint64_t frames = 0;
			while (true)
			{
				float* destination = nullptr;
				if (decoded.SamplesKept)
				{
					decoded.Samples.resize(static_cast<size_t>((frames + DecodeChunkFrames) * channels));
					destination = decoded.Samples.data() + frames * channels;
				}
				else
				{
					scratch.resize(static_cast<size_t>(DecodeChunkFrames * channels));
					destination = scratch.data();
				}

				ma_uint64 read = 0;
				const ma_result result = ma_decoder_read_pcm_frames(decoder.Get(), destination, DecodeChunkFrames, &read);
				frames += read;
				if (result != MA_SUCCESS && result != MA_AT_END)
					return Error("audio clip '{}': decoding failed after {} frames ({})", name, frames, ma_result_description(result));

				const uint64_t sizeBytes = frames * channels * sizeof(float);
				if (decoded.SamplesKept && sizeBytes > limitBytes)
				{
					if (keep == KeepSamples::Always)
						return Error("audio clip '{}' decodes to more than {} MiB; import it with the Streaming load type", name, AudioClipLoader::MaxDecodedSizeBytes / (1024 * 1024));
					// Too large to keep: count the rest only.
					decoded.SamplesKept = false;
					decoded.Samples = {};
				}
				if (result == MA_AT_END || read == 0)
					break;
			}

			if (frames == 0)
				return Error("audio clip '{}' contains no audio", name);
			decoded.Info.LengthInFrames = frames;

			if (decoded.SamplesKept)
			{
				decoded.Samples.resize(static_cast<size_t>(frames * channels));
				decoded.Samples.shrink_to_fit();
				// Float WAV files can carry NaN or infinity, which would poison the whole mix.
				size_t replaced = 0;
				for (float& sample : decoded.Samples)
				{
					if (!std::isfinite(sample))
					{
						sample = 0.0f;
						replaced++;
					}
				}
				if (replaced > 0)
					MP_CORE_WARN("Audio clip '{}': {} non-finite samples were replaced by silence", name, replaced);
			}
			return decoded;
		}

		Result<ScopedBuffer> ReadFile(const std::filesystem::path& path)
		{
			Result<ScopedBuffer> bytes = VirtualFileSystem::ReadBinary(path);
			if (bytes.IsError())
				return Error("cannot read audio clip: {}", bytes.GetError());
			return bytes;
		}

		Result<std::filesystem::path> AbsolutePath(const std::filesystem::path& path)
		{
			std::error_code error;
			std::filesystem::path absolute = std::filesystem::absolute(path, error);
			if (error)
				return Error("audio clip '{}': {}", FileSystem::ToUTF8(path), error.message());
			return absolute;
		}

	}

	Result<Ref<AudioClip>> AudioClipLoader::Decode(std::span<const uint8_t> fileData, std::string_view name, AudioFileFormat formatHint)
	{
		MP_PROFILE_FUNCTION();

		Result<DecodedAudio> decoded = DecodeAll(fileData, name, formatHint, KeepSamples::Always);
		if (decoded.IsError())
			return Error(decoded.GetError());
		const AudioClipInfo& info = decoded->Info;
		return AudioClip::CreateFromSamples(std::move(decoded->Samples), info.Channels, info.SampleRate, std::string(name), info.Format);
	}

	Result<AudioClipInfo> AudioClipLoader::ReadInfo(const std::filesystem::path& path)
	{
		Result<ScopedBuffer> bytes = ReadFile(path);
		if (bytes.IsError())
			return Error(bytes.GetError());
		return ReadInfo(bytes->GetSpan(), FileSystem::ToUTF8(path), FormatFromExtension(path));
	}

	Result<AudioClipInfo> AudioClipLoader::ReadInfo(std::span<const uint8_t> fileData, std::string_view name, AudioFileFormat formatHint)
	{
		MP_PROFILE_FUNCTION();

		Result<DecodedAudio> decoded = DecodeAll(fileData, name, formatHint, KeepSamples::Never);
		if (decoded.IsError())
			return Error(decoded.GetError());
		return decoded->Info;
	}

	Result<Ref<AudioClip>> AudioClipLoader::Load(const std::filesystem::path& path, const AudioClipLoadSettings& settings)
	{
		MP_PROFILE_FUNCTION();

		Result<ScopedBuffer> bytes = ReadFile(path);
		if (bytes.IsError())
			return Error(bytes.GetError());

		KeepSamples keep = KeepSamples::UpToLimit;
		if (settings.LoadType == AudioClipLoadType::DecompressOnLoad)
			keep = KeepSamples::Always;
		else if (settings.LoadType == AudioClipLoadType::Streaming)
			keep = KeepSamples::Never;

		const std::string name = FileSystem::ToUTF8(path);
		Result<DecodedAudio> decoded = DecodeAll(bytes->GetSpan(), name, FormatFromExtension(path), keep, settings.StreamingThresholdBytes);
		if (decoded.IsError())
			return Error(decoded.GetError());

		const AudioClipInfo& info = decoded->Info;
		if (decoded->SamplesKept)
			return AudioClip::CreateFromSamples(std::move(decoded->Samples), info.Channels, info.SampleRate, FileSystem::ToUTF8(path.filename()), info.Format);

		Result<std::filesystem::path> absolute = AbsolutePath(path);
		if (absolute.IsError())
			return Error(absolute.GetError());
		return AudioClip::CreateStreamed(std::move(absolute).GetValue(), info);
	}

	Result<Ref<AudioClip>> AudioClipLoader::Load(const std::filesystem::path& path, const AudioClipLoadSettings& settings, const AudioClipInfo& importedInfo)
	{
		MP_PROFILE_FUNCTION();

		if (ResolveLoadType(settings.LoadType, importedInfo, settings.StreamingThresholdBytes) == AudioClipLoadType::Streaming)
		{
			Result<std::filesystem::path> absolute = AbsolutePath(path);
			if (absolute.IsError())
				return Error(absolute.GetError());
			return AudioClip::CreateStreamed(std::move(absolute).GetValue(), importedInfo);
		}

		Result<ScopedBuffer> bytes = ReadFile(path);
		if (bytes.IsError())
			return Error(bytes.GetError());
		Result<Ref<AudioClip>> clip = Decode(bytes->GetSpan(), FileSystem::ToUTF8(path.filename()), FormatFromExtension(path));
		if (clip.IsError())
			return clip;

		const AudioClipInfo& actual = (*clip)->GetInfo();
		if (actual.Channels != importedInfo.Channels || actual.SampleRate != importedInfo.SampleRate || actual.LengthInFrames != importedInfo.LengthInFrames)
		{
			MP_CORE_WARN("Audio clip '{}' changed since it was imported ({} ch, {} Hz, {} frames; now {} ch, {} Hz, {} frames); re-import it", FileSystem::ToUTF8(path),
				importedInfo.Channels, importedInfo.SampleRate, importedInfo.LengthInFrames, actual.Channels, actual.SampleRate, actual.LengthInFrames);
		}
		return clip;
	}

	AudioClipLoadType AudioClipLoader::ResolveLoadType(AudioClipLoadType requested, const AudioClipInfo& info, uint64_t streamingThresholdBytes)
	{
		if (requested != AudioClipLoadType::Auto)
			return requested;
		// Never above the decoded-size limit, so editor and exported games decide alike.
		const uint64_t threshold = std::min(streamingThresholdBytes, MaxDecodedSizeBytes);
		return info.GetDecodedSizeInBytes() > threshold ? AudioClipLoadType::Streaming : AudioClipLoadType::DecompressOnLoad;
	}

	AudioFileFormat AudioClipLoader::FormatFromExtension(const std::filesystem::path& path)
	{
		std::string extension = FileSystem::ToUTF8(path.extension());
		std::transform(extension.begin(), extension.end(), extension.begin(), ToLowerASCII);
		if (extension == ".wav" || extension == ".wave")
			return AudioFileFormat::Wav;
		if (extension == ".flac")
			return AudioFileFormat::Flac;
		if (extension == ".mp3")
			return AudioFileFormat::Mp3;
		if (extension == ".ogg" || extension == ".oga")
			return AudioFileFormat::Vorbis;
		return AudioFileFormat::None;
	}

}
