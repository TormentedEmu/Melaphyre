# Audio test files

Synthesized 440 Hz sine tones (0.5 s, mono, 44100 Hz) used by `Melaphyre-Tests/src/Audio/` to test
the FLAC, MP3 and Ogg Vorbis decoders. They contain no recorded or third-party material: they are
generated from FFmpeg's `sine` source and are dedicated to the public domain (CC0 1.0). WAV files are
written by the tests themselves.

Regenerate them with FFmpeg (built with libvorbis and libmp3lame):

```sh
ffmpeg -f lavfi -i "sine=frequency=440:sample_rate=44100:duration=0.5" -ac 1 -c:a libvorbis -q:a 4 -map_metadata -1 -fflags +bitexact -flags:a +bitexact tone.ogg
ffmpeg -f lavfi -i "sine=frequency=440:sample_rate=44100:duration=0.5" -ac 1 -c:a flac -map_metadata -1 -fflags +bitexact -flags:a +bitexact tone.flac
ffmpeg -f lavfi -i "sine=frequency=440:sample_rate=44100:duration=0.5" -ac 1 -c:a libmp3lame -b:a 128k -map_metadata -1 -fflags +bitexact -flags:a +bitexact tone.mp3
```

Every file decodes to exactly 22050 frames (the MP3's encoder delay and padding are removed by
miniaudio through the LAME header).
