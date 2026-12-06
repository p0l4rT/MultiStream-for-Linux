#pragma once

#include <obs.h>
#include <string>

namespace ms {

// Describes a video encoder spec derived from the user's OBS profile so our
// shared streaming encoder matches what they'd use for their normal stream.
struct EncoderSpec {
	std::string encoder_id;   // e.g. "obs_nvenc_h264_tex", "obs_x264"
	obs_data_t *settings;     // owned; release with obs_data_release
	int video_bitrate = 6000; // kbps (for display/warnings)

	std::string audio_encoder_id = "ffmpeg_aac";
	obs_data_t *audio_settings; // owned
	int audio_bitrate = 160;
};

// Build a video+audio encoder spec from the current OBS profile's stream
// settings (both Simple and Advanced output modes). Caller owns the returned
// settings objects (release both). Always returns a usable spec (falls back to
// x264/aac CBR at a safe bitrate).
EncoderSpec build_encoder_spec_from_profile();

// Map a SimpleOutput "StreamEncoder" value to a concrete encoder id,
// preferring hardware encoders that are actually available on this machine.
std::string resolve_simple_encoder(const char *simple_value);

// True if an encoder id is registered on this OBS install.
bool encoder_available(const char *id);

} // namespace ms
