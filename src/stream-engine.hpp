#pragma once

#include "config.hpp"

#include <obs.h>
#include <functional>
#include <map>
#include <mutex>
#include <string>

namespace ms {

enum class ChannelState {
	Idle,
	Connecting,
	Live,
	Reconnecting,
	Error,
};

const char *state_label(ChannelState s);

// The streaming engine owns the shared encoders and one output per active
// channel. Design goal: a single horizontal video encode (inheriting the OBS
// profile) and, when needed, a single vertical video encode (Aitum canvas),
// both fanned out to every channel of the matching canvas. Audio is encoded
// once and shared by all.
class StreamEngine {
public:
	// status(channel_id, state, message) is always delivered on the Qt GUI
	// thread (marshalled internally).
	using StatusCb = std::function<void(const std::string &, ChannelState,
					    const std::string &)>;

	explicit StreamEngine(StatusCb cb);
	~StreamEngine();

	// Start one channel. Returns false (with a message via status) if it
	// could not be set up (e.g. vertical requested but Aitum absent).
	bool start(const Channel &ch);

	// Stop one channel.
	void stop(const std::string &id);

	// Stop every active channel.
	void stop_all();

	bool is_active(const std::string &id) const;
	bool any_active() const;
	ChannelState state(const std::string &id) const;

	// True when OBS's own main streaming output is currently live. Relay
	// channels can only attach while this is true.
	static bool obs_main_output_active();

	// Platform id ("twitch", "kick", "youtube") that OBS's own main output
	// is configured to stream to, inferred from the streaming service; ""
	// if unknown. Used to avoid double-streaming to that same platform.
	static std::string obs_main_platform();

	// Stop every active relay channel (used when OBS stops streaming, since
	// the shared encoders go away with it).
	void stop_relays();

	// Rough total upload estimate (kbps) across currently active channels.
	int active_upload_kbps() const;

private:
	struct Out {
		obs_output_t *output = nullptr;
		obs_service_t *service = nullptr;
		Canvas canvas = Canvas::Horizontal;
		ChannelState state = ChannelState::Idle;
		std::string name;
		void *cb = nullptr; // CbCtx*, freed on stop
		// Relay channels borrow OBS's main-output encoders instead of the
		// engine's shared ones. We hold our own refs and release them on stop.
		bool relay = false;
		obs_encoder_t *relay_venc = nullptr;
		obs_encoder_t *relay_aenc = nullptr;
		int bitrate = 0; // kbps, for the upload estimate (relay only)
	};

	// Shared encoders, created lazily and refcounted by canvas.
	obs_encoder_t *h_video_ = nullptr;
	obs_encoder_t *v_video_ = nullptr;
	obs_encoder_t *audio_ = nullptr;
	obs_canvas_t *v_canvas_ref_ = nullptr; // keeps the vertical canvas alive
	int h_users_ = 0;
	int v_users_ = 0;
	int h_bitrate_ = 6000;
	int v_bitrate_ = 6000;

	bool start_relay(const Channel &ch);
	bool ensure_horizontal_encoders(std::string &err);
	bool ensure_vertical_encoders(std::string &err);
	void release_horizontal_if_unused();
	void release_vertical_if_unused();
	obs_encoder_t *ensure_audio();

	void set_state(const std::string &id, ChannelState s,
		       const std::string &msg);

	static void on_output_start(void *data, calldata_t *cd);
	static void on_output_stop(void *data, calldata_t *cd);
	static void on_output_reconnect(void *data, calldata_t *cd);
	static void on_output_reconnect_success(void *data, calldata_t *cd);

	mutable std::mutex mtx_;
	std::map<std::string, Out> outs_;
	StatusCb status_;
};

} // namespace ms
