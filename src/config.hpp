#pragma once

#include <string>
#include <vector>
#include <cstdint>

namespace ms {

// Which canvas feeds a channel's video encoder.
enum class Canvas {
	Horizontal, // OBS main canvas (default)
	Vertical,   // Aitum Vertical canvas, if installed
};

// How a channel authenticates / obtains its ingest endpoint.
enum class Mode {
	Manual,       // user provides server + stream key; own shared encoder
	TikTokStudio, // TikTok LIVE Studio flow (login, create room, get key)
	Relay,        // reuse OBS's main streaming output encoders (no re-encode)
};

// Known platform presets. kCustom means user-entered RTMP URL.
struct PlatformPreset {
	std::string id;        // "twitch", "youtube", ...
	std::string name;      // "Twitch"
	std::string server;    // default ingest RTMP URL ("" if per-user)
	bool server_editable;  // true for custom / ingest-selectable
	bool supports_studio;  // TikTok only (for now)
};

const std::vector<PlatformPreset> &platform_presets();
const PlatformPreset *find_preset(const std::string &id);

struct Channel {
	std::string id;        // stable uuid
	std::string platform;  // preset id, or "custom"
	std::string name;      // user-facing label
	std::string server;    // rtmp url
	std::string key;       // stream key (manual mode)
	Canvas canvas = Canvas::Horizontal;
	Mode mode = Mode::Manual;
	bool enabled = true;   // the per-channel "include in this broadcast" toggle

	// TikTok LIVE topic (hashtag), chosen in the channel dialog. id is a
	// decimal string ("" / "0" = none); name is kept for display.
	std::string hashtag_id;
	std::string hashtag_name;

	// Twitch stream category/game name (resolved to a game id at go-live).
	// The Twitch title reuses `title`.
	std::string twitch_category;

	// Kick stream category name (resolved to a category id at go-live).
	std::string kick_category;

	// Per-broadcast metadata (edited in the Go Live dialog).
	std::string title;     // overrides global title when non-empty
};

struct MultiStreamConfig {
	std::vector<Channel> channels;
	std::string global_title;      // default title applied to studio-capable chans

	// Title/category for OBS's own main output platform (edited in the
	// go-live window's "Principal (OBS)" tab; pushed via that platform's
	// API). Not tied to any multistream channel.
	std::string main_title;
	std::string main_category;

	// Vertical encoder settings (horizontal inherits the OBS profile).
	int vertical_bitrate = 6000;   // kbps

	// Dock placement, persisted by us (OBS's own dock-state restore leaves
	// late-added docks hidden and floating). Defaults to shown.
	bool dock_visible = true;
	bool dock_floating = false;
	int dock_area = 2;           // Qt::RightDockWidgetArea
	int dock_w = 0;              // docked width  (px, 0 = unset)
	int dock_h = 0;              // docked height (px, 0 = unset)
	std::string dock_geometry;   // base64 of QDockWidget::saveGeometry()

	void load();
	void save() const;
	Channel *find(const std::string &id);
};

std::string new_uuid();

} // namespace ms
