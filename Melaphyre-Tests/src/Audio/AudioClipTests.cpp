#include <doctest/doctest.h>

#include "Audio/AudioTestUtils.h"
#include "TestUtils.h"

#include "Melaphyre/Audio/AudioClip.h"
#include "Melaphyre/Audio/AudioClipLoader.h"
#include "Melaphyre/Audio/AudioClipProvider.h"
#include "Melaphyre/Core/FileSystem.h"

#include <cmath>
#include <limits>

using namespace Melaphyre;
using namespace Melaphyre::Tests;

TEST_SUITE("Audio")
{
	TEST_CASE("AudioClipLoader: WAV files decode with exact metadata and samples")
	{
		TemporaryDirectory directory("AudioClip");
		const std::vector<int16_t> mono = MakeSine16(22050, 1, 44100);
		WriteWav16(directory / "mono.wav", mono, 1, 44100);
		const std::vector<int16_t> stereo = MakeSine16(4800, 2, 48000, 1000.0f);
		WriteWav16(directory / "stereo.wav", stereo, 2, 48000);

		Result<Ref<AudioClip>> clip = AudioClipLoader::Load(directory / "mono.wav");
		REQUIRE_MESSAGE(clip.IsOk(), (clip.IsOk() ? "" : clip.GetError()));
		CHECK_FALSE((*clip)->IsStreamed());
		CHECK((*clip)->GetInfo().Format == AudioFileFormat::Wav);
		CHECK((*clip)->GetChannels() == 1);
		CHECK((*clip)->GetSampleRate() == 44100);
		CHECK((*clip)->GetLengthInFrames() == 22050);
		CHECK((*clip)->GetLength() == doctest::Approx(0.5));
		CHECK((*clip)->GetName() == "mono.wav");
		REQUIRE((*clip)->GetSamples().size() == mono.size());
		for (size_t i = 0; i < mono.size(); i += 997)
			CHECK((*clip)->GetSamples()[i] == doctest::Approx(mono[i] / 32768.0f).epsilon(1e-4));

		Result<AudioClipInfo> info = AudioClipLoader::ReadInfo(directory / "stereo.wav");
		REQUIRE(info.IsOk());
		CHECK(info->Format == AudioFileFormat::Wav);
		CHECK(info->Channels == 2);
		CHECK(info->SampleRate == 48000);
		CHECK(info->LengthInFrames == 4800);
		CHECK(info->GetDecodedSizeInBytes() == 4800u * 2u * sizeof(float));
	}

	TEST_CASE("AudioClipLoader: FLAC, MP3 and Ogg Vorbis decode to their exact length")
	{
		struct Expected
		{
			const char* File;
			AudioFileFormat Format;
		};
		const Expected files[] = { { "tone.flac", AudioFileFormat::Flac }, { "tone.mp3", AudioFileFormat::Mp3 }, { "tone.ogg", AudioFileFormat::Vorbis } };
		for (const Expected& expected : files)
		{
			CAPTURE(expected.File);
			Result<Ref<AudioClip>> clip = AudioClipLoader::Load(GetAudioAssetPath(expected.File), { AudioClipLoadType::DecompressOnLoad });
			REQUIRE_MESSAGE(clip.IsOk(), (clip.IsOk() ? "" : clip.GetError()));
			CHECK((*clip)->GetInfo().Format == expected.Format);
			CHECK((*clip)->GetChannels() == 1);
			CHECK((*clip)->GetSampleRate() == 44100);
			CHECK((*clip)->GetLengthInFrames() == 22050);
			// FFmpeg's sine source has an amplitude of 1/8.
			CHECK(Peak((*clip)->GetSamples()) == doctest::Approx(0.125).epsilon(0.1));

			Result<AudioClipInfo> info = AudioClipLoader::ReadInfo(GetAudioAssetPath(expected.File));
			REQUIRE(info.IsOk());
			CHECK(info->LengthInFrames == 22050);
		}
	}

	TEST_CASE("AudioClipLoader: the format is detected from the data, not the extension")
	{
		TemporaryDirectory directory("AudioClip");
		std::filesystem::copy_file(GetAudioAssetPath("tone.ogg"), directory / "actually-vorbis.wav");
		Result<Ref<AudioClip>> clip = AudioClipLoader::Load(directory / "actually-vorbis.wav");
		REQUIRE_MESSAGE(clip.IsOk(), (clip.IsOk() ? "" : clip.GetError()));
		CHECK((*clip)->GetInfo().Format == AudioFileFormat::Vorbis);
		CHECK((*clip)->GetLengthInFrames() == 22050);

		CHECK(AudioClipLoader::FormatFromExtension("a/b/Music.OGG") == AudioFileFormat::Vorbis);
		CHECK(AudioClipLoader::FormatFromExtension("x.flac") == AudioFileFormat::Flac);
		CHECK(AudioClipLoader::FormatFromExtension("x.mp3") == AudioFileFormat::Mp3);
		CHECK(AudioClipLoader::FormatFromExtension("x.Wav") == AudioFileFormat::Wav);
		CHECK(AudioClipLoader::FormatFromExtension("x.txt") == AudioFileFormat::None);
		CHECK(AudioClipLoader::FormatFromExtension("noextension") == AudioFileFormat::None);
	}

	TEST_CASE("AudioClipLoader: empty, corrupt, truncated and missing files are errors")
	{
		TemporaryDirectory directory("AudioClip");
		REQUIRE(FileSystem::WriteText(directory / "empty.wav", "").IsOk());
		REQUIRE(FileSystem::WriteText(directory / "text.ogg", "This is not audio, just some text that is long enough to be read.").IsOk());
		const std::vector<int16_t> samples = MakeSine16(1000, 1, 48000);
		WriteWav16(directory / "full.wav", samples, 1, 48000);
		Result<ScopedBuffer> full = FileSystem::ReadBinary(directory / "full.wav");
		REQUIRE(full.IsOk());
		REQUIRE(FileSystem::WriteBinary(directory / "truncated.wav", full->GetSpan().subspan(0, 30)).IsOk());

		for (const char* name : { "empty.wav", "text.ogg", "truncated.wav", "missing.wav" })
		{
			CAPTURE(name);
			Result<Ref<AudioClip>> clip = AudioClipLoader::Load(directory / name);
			REQUIRE(clip.IsError());
			CHECK(clip.GetError().find(name) != std::string::npos);
			CHECK(AudioClipLoader::ReadInfo(directory / name).IsError());
		}

		const uint8_t garbage[] = { 0xFF, 0xFB, 0x00, 0x01, 0x02, 0x03 };
		CHECK(AudioClipLoader::Decode(garbage, "garbage").IsError());
		CHECK(AudioClipLoader::Decode({}, "nothing").IsError());
	}

	TEST_CASE("AudioClipLoader: Auto streams clips above the threshold and decodes the others")
	{
		TemporaryDirectory directory("AudioClip");
		const std::vector<int16_t> samples = MakeSine16(48000, 1, 48000); // 192000 bytes decoded
		WriteWav16(directory / "second.wav", samples, 1, 48000);

		AudioClipLoadSettings settings;
		settings.StreamingThresholdBytes = 100000;
		Result<Ref<AudioClip>> streamed = AudioClipLoader::Load(directory / "second.wav", settings);
		REQUIRE(streamed.IsOk());
		CHECK((*streamed)->IsStreamed());
		CHECK((*streamed)->GetSamples().empty());
		CHECK((*streamed)->GetSourcePath().is_absolute());
		CHECK((*streamed)->GetLengthInFrames() == 48000);
		CHECK((*streamed)->GetInfo().Format == AudioFileFormat::Wav);

		settings.StreamingThresholdBytes = 1024 * 1024;
		Result<Ref<AudioClip>> decoded = AudioClipLoader::Load(directory / "second.wav", settings);
		REQUIRE(decoded.IsOk());
		CHECK_FALSE((*decoded)->IsStreamed());
		CHECK((*decoded)->GetSamples().size() == 48000);

		Result<Ref<AudioClip>> forcedStream = AudioClipLoader::Load(directory / "second.wav", { AudioClipLoadType::Streaming });
		REQUIRE(forcedStream.IsOk());
		CHECK((*forcedStream)->IsStreamed());
		Result<Ref<AudioClip>> forcedDecode = AudioClipLoader::Load(directory / "second.wav", { AudioClipLoadType::DecompressOnLoad, 1 });
		REQUIRE(forcedDecode.IsOk());
		CHECK_FALSE((*forcedDecode)->IsStreamed());

		AudioClipInfo info;
		info.Channels = 2;
		info.SampleRate = 48000;
		info.LengthInFrames = 48000 * 2; // 768000 bytes
		CHECK(AudioClipLoader::ResolveLoadType(AudioClipLoadType::Auto, info, 1024 * 1024) == AudioClipLoadType::DecompressOnLoad);
		CHECK(AudioClipLoader::ResolveLoadType(AudioClipLoadType::Auto, info, 500000) == AudioClipLoadType::Streaming);
		CHECK(AudioClipLoader::ResolveLoadType(AudioClipLoadType::Streaming, info, 1024 * 1024) == AudioClipLoadType::Streaming);
		CHECK(AudioClipLoader::ResolveLoadType(AudioClipLoadType::DecompressOnLoad, info, 1) == AudioClipLoadType::DecompressOnLoad);
		// Auto never decodes more than the decoded-size limit, whatever the threshold.
		info.LengthInFrames = AudioClipLoader::MaxDecodedSizeBytes; // 8 GiB of stereo floats
		CHECK(AudioClipLoader::ResolveLoadType(AudioClipLoadType::Auto, info, std::numeric_limits<uint64_t>::max()) == AudioClipLoadType::Streaming);
	}

	TEST_CASE("AudioClipLoader: loading with imported metadata")
	{
		TemporaryDirectory directory("AudioClip");
		AudioClipInfo imported;
		imported.Format = AudioFileFormat::Vorbis;
		imported.Channels = 2;
		imported.SampleRate = 48000;
		imported.LengthInFrames = 480000;

		// Streamed clips are created from the metadata alone; the file is opened when a voice plays.
		Result<Ref<AudioClip>> streamed = AudioClipLoader::Load(directory / "not-yet-there.ogg", { AudioClipLoadType::Streaming }, imported);
		REQUIRE(streamed.IsOk());
		CHECK((*streamed)->IsStreamed());
		CHECK((*streamed)->GetLength() == doctest::Approx(10.0));

		// Decoded clips are checked against the metadata (a changed file asks for a re-import).
		const std::vector<int16_t> samples = MakeSine16(4800, 1, 48000);
		WriteWav16(directory / "changed.wav", samples, 1, 48000);
		LogWatcher log;
		Result<Ref<AudioClip>> decoded = AudioClipLoader::Load(directory / "changed.wav", { AudioClipLoadType::DecompressOnLoad }, imported);
		REQUIRE(decoded.IsOk());
		CHECK((*decoded)->GetChannels() == 1);
		CHECK(log.Contains("re-import"));

		CHECK(AudioClipLoader::Load(directory / "missing.wav", { AudioClipLoadType::DecompressOnLoad }, imported).IsError());
	}

	TEST_CASE("AudioClip: factories validate their input")
	{
		Result<Ref<AudioClip>> clip = AudioClip::CreateFromSamples({ 0.0f, 0.5f, 1.0f, -1.0f }, 2, 22050, "Memory");
		REQUIRE(clip.IsOk());
		CHECK((*clip)->GetLengthInFrames() == 2);
		CHECK((*clip)->GetLength() == doctest::Approx(2.0 / 22050.0));
		CHECK((*clip)->GetInfo().Format == AudioFileFormat::None);

		CHECK(AudioClip::CreateFromSamples({}, 1, 48000).IsError());
		CHECK(AudioClip::CreateFromSamples({ 0.0f, 0.0f, 0.0f }, 2, 48000).IsError());
		CHECK(AudioClip::CreateFromSamples({ 0.0f }, 0, 48000).IsError());
		CHECK(AudioClip::CreateFromSamples({ 0.0f }, 1, 0).IsError());
		CHECK(AudioClip::CreateFromSamples(std::vector<float>(300, 0.0f), 300, 48000).IsError());
		CHECK(AudioClip::CreateFromSamples({ 0.0f, std::numeric_limits<float>::quiet_NaN() }, 1, 48000).IsError());
		CHECK(AudioClip::CreateFromSamples({ std::numeric_limits<float>::infinity() }, 1, 48000).IsError());

		AudioClipInfo info;
		info.Channels = 1;
		info.SampleRate = 48000;
		info.LengthInFrames = 100;
		CHECK(AudioClip::CreateStreamed("relative/clip.ogg", info).IsError());
		CHECK(AudioClip::CreateStreamed(std::filesystem::temp_directory_path() / "clip.ogg", AudioClipInfo()).IsError());
		CHECK(AudioClip::CreateStreamed(std::filesystem::temp_directory_path() / "clip.ogg", info).IsOk());
	}

	TEST_CASE("AudioClipLibrary: memory clips, files loaded once, failures reported once")
	{
		TemporaryDirectory directory("AudioClip");
		const std::vector<int16_t> samples = MakeSine16(4800, 1, 48000);
		WriteWav16(directory / "clip.wav", samples, 1, 48000);

		AudioClipLibrary library;
		const Ref<AudioClip> memory = MakeConstantClip(0.5f, 100);
		library.Add(AssetHandle(5000), memory);
		library.AddFile(AssetHandle(5001), directory / "clip.wav");
		library.AddFile(AssetHandle(5002), directory / "missing.wav");

		CHECK(library.GetAudioClip(AssetHandle(5000)) == memory);
		const Ref<AudioClip> file = library.GetAudioClip(AssetHandle(5001));
		REQUIRE(file);
		CHECK(file->GetLengthInFrames() == 4800);
		CHECK(library.GetAudioClip(AssetHandle(5001)) == file); // cached
		CHECK(library.GetAudioClip(AssetHandle(4999)) == nullptr);

		LogWatcher log;
		CHECK(library.GetAudioClip(AssetHandle(5002)) == nullptr);
		CHECK(library.GetAudioClip(AssetHandle(5002)) == nullptr);
		CHECK(log.CountContaining("missing.wav") == 1);

		CHECK(library.Contains(AssetHandle(5000)));
		library.Remove(AssetHandle(5000));
		CHECK_FALSE(library.Contains(AssetHandle(5000)));
		library.Clear();
		CHECK(library.GetAudioClip(AssetHandle(5001)) == nullptr);
	}
}
