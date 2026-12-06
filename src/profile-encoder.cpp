#include "profile-encoder.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <util/config-file.h>
#include <util/platform.h>

#include <cstring>

namespace ms {

bool encoder_available(const char *id)
{
	const char *enc_id = nullptr;
	size_t i = 0;
	while (obs_enum_encoder_types(i++, &enc_id)) {
		if (enc_id && strcmp(enc_id, id) == 0)
			return true;
	}
	return false;
}

std::string resolve_simple_encoder(const char *v)
{
	if (!v)
		return "obs_x264";
	std::string s = v;
	auto pick = [](const char *hw, const char *fallback) {
		return encoder_available(hw) ? std::string(hw)
					     : std::string(fallback);
	};
	if (s == "x264" || s == "x264_lowcpu")
		return "obs_x264";
	if (s == "qsv")
		return pick("obs_qsv11_v2", "obs_x264");
	if (s == "qsv_av1")
		return pick("obs_qsv11_av1", "obs_x264");
	if (s == "amd")
		return pick("h264_texture_amf", "obs_x264");
	if (s == "amd_hevc")
		return pick("h265_texture_amf", "obs_x264");
	if (s == "amd_av1")
		return pick("av1_texture_amf", "obs_x264");
	if (s == "nvenc")
		return pick("obs_nvenc_h264_tex", "ffmpeg_nvenc");
	if (s == "nvenc_hevc")
		return pick("obs_nvenc_hevc_tex", "ffmpeg_hevc_nvenc");
	if (s == "nvenc_av1")
		return pick("obs_nvenc_av1_tex", "obs_x264");
	if (s == "apple_h264")
		return "com.apple.videotoolbox.videoencoder.ave.avc";
	if (s == "apple_hevc")
		return "com.apple.videotoolbox.videoencoder.ave.hevc";
	// Advanced mode stores the real encoder id directly.
	if (encoder_available(v))
		return v;
	return "obs_x264";
}

static obs_data_t *json_from_profile_file(const char *name)
{
	char *dir = obs_frontend_get_current_profile_path();
	if (!dir)
		return nullptr;
	std::string path = std::string(dir) + "/" + name;
	bfree(dir);
	return obs_data_create_from_json_file(path.c_str());
}

EncoderSpec build_encoder_spec_from_profile()
{
	EncoderSpec spec;
	spec.settings = obs_data_create();
	spec.audio_settings = obs_data_create();

	config_t *cfg = obs_frontend_get_profile_config();
	const char *mode = cfg ? config_get_string(cfg, "Output", "Mode") : "Simple";
	bool advanced = mode && strcmp(mode, "Advanced") == 0;

	if (!advanced) {
		// --- Simple output mode ------------------------------------
		int vb = cfg ? (int)config_get_uint(cfg, "SimpleOutput", "VBitrate") : 6000;
		int ab = cfg ? (int)config_get_uint(cfg, "SimpleOutput", "ABitrate") : 160;
		const char *enc = cfg ? config_get_string(cfg, "SimpleOutput", "StreamEncoder") : "x264";
		const char *preset = cfg ? config_get_string(cfg, "SimpleOutput", "Preset") : nullptr;
		const char *preset2 = cfg ? config_get_string(cfg, "SimpleOutput", "NVENCPreset2") : nullptr;

		if (vb <= 0)
			vb = 6000;
		if (ab <= 0)
			ab = 160;

		spec.encoder_id = resolve_simple_encoder(enc);
		spec.video_bitrate = vb;
		spec.audio_bitrate = ab;

		obs_data_set_string(spec.settings, "rate_control", "CBR");
		obs_data_set_int(spec.settings, "bitrate", vb);
		if (preset2 && *preset2)
			obs_data_set_string(spec.settings, "preset2", preset2);
		else if (preset && *preset)
			obs_data_set_string(spec.settings, "preset", preset);

		obs_data_set_string(spec.audio_settings, "rate_control", "CBR");
		obs_data_set_int(spec.audio_settings, "bitrate", ab);
	} else {
		// --- Advanced output mode ----------------------------------
		const char *enc = config_get_string(cfg, "AdvOut", "Encoder");
		spec.encoder_id = resolve_simple_encoder(enc);

		obs_data_t *js = json_from_profile_file("streamEncoder.json");
		if (js) {
			obs_data_release(spec.settings);
			spec.settings = js; // use the profile's encoder json verbatim
			spec.video_bitrate = (int)obs_data_get_int(js, "bitrate");
			if (spec.video_bitrate <= 0)
				spec.video_bitrate = 6000;
		} else {
			obs_data_set_string(spec.settings, "rate_control", "CBR");
			obs_data_set_int(spec.settings, "bitrate", 6000);
		}

		int ab = (int)config_get_uint(cfg, "AdvOut", "FFABitrate");
		if (ab <= 0)
			ab = (int)config_get_uint(cfg, "AdvOut", "Track1Bitrate");
		if (ab <= 0)
			ab = 160;
		spec.audio_bitrate = ab;
		obs_data_set_string(spec.audio_settings, "rate_control", "CBR");
		obs_data_set_int(spec.audio_settings, "bitrate", ab);
	}

	// Keyframe interval of 2 s is required by every target platform.
	obs_data_set_int(spec.settings, "keyint_sec", 2);

	// Pick an AAC encoder that exists (fdk on this build, ffmpeg elsewhere).
	if (encoder_available("libfdk_aac"))
		spec.audio_encoder_id = "libfdk_aac";
	else
		spec.audio_encoder_id = "ffmpeg_aac";

	return spec;
}

} // namespace ms
