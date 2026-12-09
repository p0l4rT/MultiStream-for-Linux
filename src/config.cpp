#include "config.hpp"

#include <obs.h>
#include <obs-module.h>
#include <util/config-file.h>
#include <util/platform.h>

#include <memory>

namespace ms {

const std::vector<PlatformPreset> &platform_presets()
{
	// server "" means the ingest URL is per-user (the user pastes it) or the
	// platform assigns it. server_editable lets the user override the field.
	static const std::vector<PlatformPreset> presets = {
		{"twitch", "Twitch", "rtmp://live.twitch.tv/app", true, false},
		{"kick", "Kick", "rtmps://fa723fc1b171.global-contribute.live-video.net", true, false},
		{"youtube", "YouTube", "rtmp://a.rtmp.youtube.com/live2", true, false},
		{"facebook", "Facebook", "rtmps://live-api-s.facebook.com:443/rtmp", true, false},
		{"tiktok", "TikTok", "", true, true},
		{"x", "X (Twitter)", "", true, false},
		{"instagram", "Instagram", "", true, false},
		{"trovo", "Trovo", "rtmp://livepush.trovo.live/live", true, false},
		{"custom", "Custom RTMP", "", true, false},
	};
	return presets;
}

const PlatformPreset *find_preset(const std::string &id)
{
	for (const auto &p : platform_presets())
		if (p.id == id)
			return &p;
	return nullptr;
}

std::string new_uuid()
{
	// Lightweight uuid-ish token; uniqueness within a config is all we need.
	char buf[40];
	uint64_t a = (uint64_t)os_gettime_ns();
	uint64_t b = (uint64_t)os_gettime_ns() ^ (a << 17) ^ (uintptr_t)&a;
	snprintf(buf, sizeof(buf), "%016llx%016llx", (unsigned long long)a,
		 (unsigned long long)b);
	return std::string(buf);
}

static std::string config_path()
{
	char *p = obs_module_config_path("multistream.json");
	std::string s = p ? p : "";
	bfree(p);
	return s;
}

static const char *canvas_to_str(Canvas c)
{
	return c == Canvas::Vertical ? "vertical" : "horizontal";
}
static Canvas canvas_from_str(const char *s)
{
	return (s && std::string(s) == "vertical") ? Canvas::Vertical
						   : Canvas::Horizontal;
}
static const char *mode_to_str(Mode m)
{
	switch (m) {
	case Mode::TikTokStudio: return "tiktok_studio";
	case Mode::Relay: return "relay";
	default: return "manual";
	}
}
static Mode mode_from_str(const char *s)
{
	std::string v = s ? s : "";
	if (v == "tiktok_studio")
		return Mode::TikTokStudio;
	if (v == "relay")
		return Mode::Relay;
	return Mode::Manual;
}

void MultiStreamConfig::load()
{
	channels.clear();
	std::string path = config_path();
	obs_data_t *root = obs_data_create_from_json_file(path.c_str());
	if (!root)
		return;

	global_title = obs_data_get_string(root, "global_title");
	main_title = obs_data_get_string(root, "main_title");
	main_category = obs_data_get_string(root, "main_category");
	if (obs_data_has_user_value(root, "vertical_bitrate"))
		vertical_bitrate = (int)obs_data_get_int(root, "vertical_bitrate");
	if (obs_data_has_user_value(root, "dock_visible"))
		dock_visible = obs_data_get_bool(root, "dock_visible");
	if (obs_data_has_user_value(root, "dock_floating"))
		dock_floating = obs_data_get_bool(root, "dock_floating");
	if (obs_data_has_user_value(root, "dock_area"))
		dock_area = (int)obs_data_get_int(root, "dock_area");
	if (obs_data_has_user_value(root, "dock_w"))
		dock_w = (int)obs_data_get_int(root, "dock_w");
	if (obs_data_has_user_value(root, "dock_h"))
		dock_h = (int)obs_data_get_int(root, "dock_h");
	dock_geometry = obs_data_get_string(root, "dock_geometry");

	obs_data_array_t *arr = obs_data_get_array(root, "channels");
	size_t n = arr ? obs_data_array_count(arr) : 0;
	for (size_t i = 0; i < n; i++) {
		obs_data_t *c = obs_data_array_item(arr, i);
		Channel ch;
		ch.id = obs_data_get_string(c, "id");
		if (ch.id.empty())
			ch.id = new_uuid();
		ch.platform = obs_data_get_string(c, "platform");
		ch.name = obs_data_get_string(c, "name");
		ch.server = obs_data_get_string(c, "server");
		ch.key = obs_data_get_string(c, "key");
		ch.canvas = canvas_from_str(obs_data_get_string(c, "canvas"));
		ch.mode = mode_from_str(obs_data_get_string(c, "mode"));
		ch.enabled = obs_data_get_bool(c, "enabled");
		ch.title = obs_data_get_string(c, "title");
		ch.hashtag_id = obs_data_get_string(c, "hashtag_id");
		ch.hashtag_name = obs_data_get_string(c, "hashtag_name");
		ch.twitch_category = obs_data_get_string(c, "twitch_category");
		ch.kick_category = obs_data_get_string(c, "kick_category");
		channels.push_back(std::move(ch));
		obs_data_release(c);
	}
	obs_data_array_release(arr);
	obs_data_release(root);
}

void MultiStreamConfig::save() const
{
	obs_data_t *root = obs_data_create();
	obs_data_set_string(root, "global_title", global_title.c_str());
	obs_data_set_string(root, "main_title", main_title.c_str());
	obs_data_set_string(root, "main_category", main_category.c_str());
	obs_data_set_int(root, "vertical_bitrate", vertical_bitrate);
	obs_data_set_bool(root, "dock_visible", dock_visible);
	obs_data_set_bool(root, "dock_floating", dock_floating);
	obs_data_set_int(root, "dock_area", dock_area);
	obs_data_set_int(root, "dock_w", dock_w);
	obs_data_set_int(root, "dock_h", dock_h);
	obs_data_set_string(root, "dock_geometry", dock_geometry.c_str());

	obs_data_array_t *arr = obs_data_array_create();
	for (const auto &ch : channels) {
		obs_data_t *c = obs_data_create();
		obs_data_set_string(c, "id", ch.id.c_str());
		obs_data_set_string(c, "platform", ch.platform.c_str());
		obs_data_set_string(c, "name", ch.name.c_str());
		obs_data_set_string(c, "server", ch.server.c_str());
		obs_data_set_string(c, "key", ch.key.c_str());
		obs_data_set_string(c, "canvas", canvas_to_str(ch.canvas));
		obs_data_set_string(c, "mode", mode_to_str(ch.mode));
		obs_data_set_bool(c, "enabled", ch.enabled);
		obs_data_set_string(c, "title", ch.title.c_str());
		obs_data_set_string(c, "hashtag_id", ch.hashtag_id.c_str());
		obs_data_set_string(c, "hashtag_name", ch.hashtag_name.c_str());
		obs_data_set_string(c, "twitch_category", ch.twitch_category.c_str());
		obs_data_set_string(c, "kick_category", ch.kick_category.c_str());
		obs_data_array_push_back(arr, c);
		obs_data_release(c);
	}
	obs_data_set_array(root, "channels", arr);
	obs_data_array_release(arr);

	// Ensure the module config directory exists.
	char *dir = obs_module_config_path("");
	if (dir) {
		os_mkdirs(dir);
		bfree(dir);
	}
	std::string path = config_path();
	obs_data_save_json_safe(root, path.c_str(), "tmp", "bak");
	obs_data_release(root);
}

Channel *MultiStreamConfig::find(const std::string &id)
{
	for (auto &c : channels)
		if (c.id == id)
			return &c;
	return nullptr;
}

} // namespace ms
