#include "stream-engine.hpp"
#include "profile-encoder.hpp"
#include "vertical.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <callback/calldata.h>
#include <callback/signal.h>

#include <QMetaObject>
#include <QCoreApplication>

#include <cctype>

namespace ms {

const char *state_label(ChannelState s)
{
	switch (s) {
	case ChannelState::Idle: return obs_module_text("State.Idle");
	case ChannelState::Connecting: return obs_module_text("State.Connecting");
	case ChannelState::Live: return obs_module_text("State.Live");
	case ChannelState::Reconnecting:
		return obs_module_text("State.Reconnecting");
	case ChannelState::Error: return obs_module_text("State.Error");
	}
	return "?";
}

// Context passed to the libobs signal callbacks.
struct CbCtx {
	StreamEngine *eng;
	std::string id;
};

StreamEngine::StreamEngine(StatusCb cb) : status_(std::move(cb)) {}

StreamEngine::~StreamEngine()
{
	stop_all();
	// Encoders should already be released by stop_all via refcounts, but be
	// defensive in case something is lingering.
	if (h_video_) obs_encoder_release(h_video_);
	if (v_video_) obs_encoder_release(v_video_);
	if (audio_) obs_encoder_release(audio_);
	if (v_canvas_ref_) obs_canvas_release(v_canvas_ref_);
}

void StreamEngine::set_state(const std::string &id, ChannelState s,
			     const std::string &msg)
{
	{
		std::lock_guard<std::mutex> lk(mtx_);
		auto it = outs_.find(id);
		if (it != outs_.end())
			it->second.state = s;
	}
	if (!status_)
		return;
	// Marshal to the GUI thread.
	StatusCb cb = status_;
	std::string id_copy = id, msg_copy = msg;
	QMetaObject::invokeMethod(
		QCoreApplication::instance(),
		[cb, id_copy, s, msg_copy]() { cb(id_copy, s, msg_copy); },
		Qt::QueuedConnection);
}

obs_encoder_t *StreamEngine::ensure_audio()
{
	if (audio_)
		return audio_;
	EncoderSpec spec = build_encoder_spec_from_profile();
	audio_ = obs_audio_encoder_create(spec.audio_encoder_id.c_str(),
					  "multistream_audio",
					  spec.audio_settings, 0, nullptr);
	obs_encoder_set_audio(audio_, obs_get_audio());
	obs_data_release(spec.settings);
	obs_data_release(spec.audio_settings);
	return audio_;
}

bool StreamEngine::ensure_horizontal_encoders(std::string &err)
{
	if (h_video_) {
		h_users_++;
		return true;
	}
	EncoderSpec spec = build_encoder_spec_from_profile();
	h_bitrate_ = spec.video_bitrate;
	h_video_ = obs_video_encoder_create(spec.encoder_id.c_str(),
					    "multistream_h_video",
					    spec.settings, nullptr);
	obs_data_release(spec.settings);
	obs_data_release(spec.audio_settings);
	if (!h_video_) {
		err = "No se pudo crear el encoder horizontal";
		return false;
	}
	obs_encoder_set_video(h_video_, obs_get_video());
	ensure_audio();
	h_users_++;
	return true;
}

bool StreamEngine::ensure_vertical_encoders(std::string &err)
{
	if (v_video_) {
		v_users_++;
		return true;
	}
	obs_canvas_t *canvas = nullptr;
	video_t *vvideo = VerticalCanvas::video(&canvas);
	if (!vvideo || !canvas) {
		if (canvas) obs_canvas_release(canvas);
		err = obs_module_text("Engine.VerticalUnavailable");
		return false;
	}
	v_canvas_ref_ = canvas; // hold the ref while vertical encoder lives

	// Vertical inherits the profile encoder id/preset but uses its own
	// bitrate and is bound to the vertical canvas video.
	EncoderSpec spec = build_encoder_spec_from_profile();
	obs_data_set_int(spec.settings, "bitrate", v_bitrate_);
	v_video_ = obs_video_encoder_create(spec.encoder_id.c_str(),
					    "multistream_v_video",
					    spec.settings, nullptr);
	obs_data_release(spec.settings);
	obs_data_release(spec.audio_settings);
	if (!v_video_) {
		obs_canvas_release(v_canvas_ref_);
		v_canvas_ref_ = nullptr;
		err = "No se pudo crear el encoder vertical";
		return false;
	}
	obs_encoder_set_video(v_video_, vvideo);
	ensure_audio();
	v_users_++;
	return true;
}

void StreamEngine::release_horizontal_if_unused()
{
	if (h_users_ > 0)
		h_users_--;
	if (h_users_ == 0 && h_video_) {
		obs_encoder_release(h_video_);
		h_video_ = nullptr;
	}
}

void StreamEngine::release_vertical_if_unused()
{
	if (v_users_ > 0)
		v_users_--;
	if (v_users_ == 0 && v_video_) {
		obs_encoder_release(v_video_);
		v_video_ = nullptr;
		if (v_canvas_ref_) {
			obs_canvas_release(v_canvas_ref_);
			v_canvas_ref_ = nullptr;
		}
	}
}

bool StreamEngine::start(const Channel &ch)
{
	if (is_active(ch.id))
		return true;

	if (ch.mode == Mode::Relay)
		return start_relay(ch);

	if (ch.server.empty() || ch.key.empty()) {
		set_state(ch.id, ChannelState::Error,
			  "Falta el servidor o la clave");
		return false;
	}

	std::string err;
	obs_encoder_t *venc = nullptr;
	if (ch.canvas == Canvas::Vertical) {
		if (!ensure_vertical_encoders(err)) {
			set_state(ch.id, ChannelState::Error, err);
			return false;
		}
		venc = v_video_;
	} else {
		if (!ensure_horizontal_encoders(err)) {
			set_state(ch.id, ChannelState::Error, err);
			return false;
		}
		venc = h_video_;
	}

	// Service: custom RTMP/RTMPS with the channel's server + key.
	obs_data_t *svc_settings = obs_data_create();
	obs_data_set_string(svc_settings, "server", ch.server.c_str());
	obs_data_set_string(svc_settings, "key", ch.key.c_str());
	obs_service_t *service = obs_service_create(
		"rtmp_custom", ("ms_svc_" + ch.id).c_str(), svc_settings, nullptr);
	obs_data_release(svc_settings);

	obs_output_t *output = obs_output_create(
		"rtmp_output", ("ms_out_" + ch.id).c_str(), nullptr, nullptr);
	if (!output || !service) {
		if (output) obs_output_release(output);
		if (service) obs_service_release(service);
		if (ch.canvas == Canvas::Vertical) release_vertical_if_unused();
		else release_horizontal_if_unused();
		set_state(ch.id, ChannelState::Error,
			  "No se pudo crear la salida RTMP");
		return false;
	}

	obs_output_set_service(output, service);
	obs_output_set_video_encoder(output, venc);
	obs_output_set_audio_encoder(output, ensure_audio(), 0);
	// Auto-reconnect: 20 retries, 2 s apart, independent of other channels.
	obs_output_set_reconnect_settings(output, 20, 2);

	CbCtx *ctx = new CbCtx{this, ch.id};
	signal_handler_t *sh = obs_output_get_signal_handler(output);
	signal_handler_connect(sh, "start", on_output_start, ctx);
	signal_handler_connect(sh, "stop", on_output_stop, ctx);
	signal_handler_connect(sh, "reconnect", on_output_reconnect, ctx);
	signal_handler_connect(sh, "reconnect_success",
			       on_output_reconnect_success, ctx);

	{
		std::lock_guard<std::mutex> lk(mtx_);
		Out o;
		o.output = output;
		o.service = service;
		o.canvas = ch.canvas;
		o.state = ChannelState::Connecting;
		o.name = ch.name;
		o.cb = ctx;
		outs_[ch.id] = o;
	}
	set_state(ch.id, ChannelState::Connecting, "");

	if (!obs_output_start(output)) {
		const char *le = obs_output_get_last_error(output);
		set_state(ch.id, ChannelState::Error,
			  le ? le : obs_module_text("Engine.StartFailed"));
		stop(ch.id);
		return false;
	}
	return true;
}

bool StreamEngine::obs_main_output_active()
{
	obs_output_t *main = obs_frontend_get_streaming_output();
	bool active = main && obs_output_active(main);
	if (main)
		obs_output_release(main);
	return active;
}

std::string StreamEngine::obs_main_platform()
{
	obs_service_t *svc = obs_frontend_get_streaming_service();
	if (!svc)
		return "";
	// obs_frontend_get_streaming_service() does not transfer ownership, so
	// we only release the settings we fetch below.
	obs_data_t *s = obs_service_get_settings(svc);
	std::string blob;
	if (s) {
		const char *service = obs_data_get_string(s, "service");
		const char *server = obs_data_get_string(s, "server");
		if (service)
			blob += service;
		blob += ' ';
		if (server)
			blob += server;
		obs_data_release(s);
	}
	for (char &c : blob)
		c = (char)tolower((unsigned char)c);

	auto has = [&](const char *n) {
		return blob.find(n) != std::string::npos;
	};
	if (has("twitch"))
		return "twitch";
	if (has("youtube") || has("googleapis") || has("youtu.be"))
		return "youtube";
	if (has("kick") || has("live-video.net") || has("global-contribute"))
		return "kick";
	return "";
}

// Attach a channel to OBS's main-output encoders and fan the already-encoded
// stream out to this channel's RTMP destination. No second encode happens.
bool StreamEngine::start_relay(const Channel &ch)
{
	if (ch.server.empty() || ch.key.empty()) {
		set_state(ch.id, ChannelState::Error,
			  "Falta el servidor o la clave");
		return false;
	}

	obs_output_t *main = obs_frontend_get_streaming_output();
	if (!main || !obs_output_active(main)) {
		if (main)
			obs_output_release(main);
		set_state(ch.id, ChannelState::Error,
			  obs_module_text("Engine.ObsNotLive"));
		return false;
	}

	obs_encoder_t *venc = obs_output_get_video_encoder(main);
	obs_encoder_t *aenc = obs_output_get_audio_encoder(main, 0);
	if (!venc || !aenc) {
		obs_output_release(main);
		set_state(ch.id, ChannelState::Error,
			  obs_module_text("Engine.NoObsEncoder"));
		return false;
	}

	// Hold our own refs so the encoders survive even if OBS tears its main
	// output down before we finish stopping this relay.
	venc = obs_encoder_get_ref(venc);
	aenc = obs_encoder_get_ref(aenc);

	// Read the OBS video bitrate for the upload estimate.
	int br = 0;
	obs_data_t *vs = obs_encoder_get_settings(venc);
	if (vs) {
		br = (int)obs_data_get_int(vs, "bitrate");
		obs_data_release(vs);
	}

	obs_output_release(main);

	obs_data_t *svc_settings = obs_data_create();
	obs_data_set_string(svc_settings, "server", ch.server.c_str());
	obs_data_set_string(svc_settings, "key", ch.key.c_str());
	obs_service_t *service = obs_service_create(
		"rtmp_custom", ("ms_svc_" + ch.id).c_str(), svc_settings, nullptr);
	obs_data_release(svc_settings);

	obs_output_t *output = obs_output_create(
		"rtmp_output", ("ms_out_" + ch.id).c_str(), nullptr, nullptr);
	if (!output || !service) {
		if (output) obs_output_release(output);
		if (service) obs_service_release(service);
		obs_encoder_release(venc);
		obs_encoder_release(aenc);
		set_state(ch.id, ChannelState::Error,
			  "No se pudo crear la salida RTMP");
		return false;
	}

	obs_output_set_service(output, service);
	obs_output_set_video_encoder(output, venc);
	obs_output_set_audio_encoder(output, aenc, 0);
	obs_output_set_reconnect_settings(output, 20, 2);

	CbCtx *ctx = new CbCtx{this, ch.id};
	signal_handler_t *sh = obs_output_get_signal_handler(output);
	signal_handler_connect(sh, "start", on_output_start, ctx);
	signal_handler_connect(sh, "stop", on_output_stop, ctx);
	signal_handler_connect(sh, "reconnect", on_output_reconnect, ctx);
	signal_handler_connect(sh, "reconnect_success",
			       on_output_reconnect_success, ctx);

	{
		std::lock_guard<std::mutex> lk(mtx_);
		Out o;
		o.output = output;
		o.service = service;
		o.canvas = ch.canvas;
		o.state = ChannelState::Connecting;
		o.name = ch.name;
		o.cb = ctx;
		o.relay = true;
		o.relay_venc = venc;
		o.relay_aenc = aenc;
		o.bitrate = br;
		outs_[ch.id] = o;
	}
	set_state(ch.id, ChannelState::Connecting, "");

	if (!obs_output_start(output)) {
		const char *le = obs_output_get_last_error(output);
		set_state(ch.id, ChannelState::Error,
			  le ? le : obs_module_text("Engine.StartFailed"));
		stop(ch.id);
		return false;
	}
	return true;
}

void StreamEngine::stop_relays()
{
	std::vector<std::string> ids;
	{
		std::lock_guard<std::mutex> lk(mtx_);
		for (auto &kv : outs_)
			if (kv.second.relay)
				ids.push_back(kv.first);
	}
	for (auto &id : ids)
		stop(id);
}

void StreamEngine::stop(const std::string &id)
{
	Out o;
	{
		std::lock_guard<std::mutex> lk(mtx_);
		auto it = outs_.find(id);
		if (it == outs_.end())
			return;
		o = it->second;
		outs_.erase(it);
	}

	if (o.output) {
		signal_handler_t *sh = obs_output_get_signal_handler(o.output);
		CbCtx *ctx = static_cast<CbCtx *>(o.cb);
		signal_handler_disconnect(sh, "start", on_output_start, ctx);
		signal_handler_disconnect(sh, "stop", on_output_stop, ctx);
		signal_handler_disconnect(sh, "reconnect", on_output_reconnect, ctx);
		signal_handler_disconnect(sh, "reconnect_success",
					  on_output_reconnect_success, ctx);
		if (obs_output_active(o.output))
			obs_output_stop(o.output);
		obs_output_release(o.output);
		delete ctx;
	}
	if (o.service)
		obs_service_release(o.service);

	if (o.relay) {
		// Relay channels never touched the engine's shared encoders;
		// release only the refs we took on OBS's main-output encoders.
		if (o.relay_venc)
			obs_encoder_release(o.relay_venc);
		if (o.relay_aenc)
			obs_encoder_release(o.relay_aenc);
	} else if (o.canvas == Canvas::Vertical) {
		release_vertical_if_unused();
	} else {
		release_horizontal_if_unused();
	}

	set_state(id, ChannelState::Idle, "");
}

void StreamEngine::stop_all()
{
	std::vector<std::string> ids;
	{
		std::lock_guard<std::mutex> lk(mtx_);
		for (auto &kv : outs_)
			ids.push_back(kv.first);
	}
	for (auto &id : ids)
		stop(id);
}

bool StreamEngine::is_active(const std::string &id) const
{
	std::lock_guard<std::mutex> lk(mtx_);
	return outs_.count(id) > 0;
}

bool StreamEngine::any_active() const
{
	std::lock_guard<std::mutex> lk(mtx_);
	return !outs_.empty();
}

ChannelState StreamEngine::state(const std::string &id) const
{
	std::lock_guard<std::mutex> lk(mtx_);
	auto it = outs_.find(id);
	return it == outs_.end() ? ChannelState::Idle : it->second.state;
}

int StreamEngine::active_upload_kbps() const
{
	std::lock_guard<std::mutex> lk(mtx_);
	int total = 0;
	for (auto &kv : outs_) {
		if (kv.second.relay)
			total += kv.second.bitrate;
		else
			total += (kv.second.canvas == Canvas::Vertical)
					 ? v_bitrate_
					 : h_bitrate_;
	}
	return total;
}

// --- libobs signal callbacks (called on the output thread) ------------------

void StreamEngine::on_output_start(void *data, calldata_t *)
{
	auto *ctx = static_cast<CbCtx *>(data);
	ctx->eng->set_state(ctx->id, ChannelState::Live, "");
}

void StreamEngine::on_output_stop(void *data, calldata_t *cd)
{
	auto *ctx = static_cast<CbCtx *>(data);
	long long code = calldata_int(cd, "code");
	const char *last = calldata_string(cd, "last_error");
	if (code == OBS_OUTPUT_SUCCESS) {
		ctx->eng->set_state(ctx->id, ChannelState::Idle, "");
	} else {
		std::string msg = last ? last : obs_module_text("Engine.Disconnected");
		ctx->eng->set_state(ctx->id, ChannelState::Error, msg);
	}
}

void StreamEngine::on_output_reconnect(void *data, calldata_t *)
{
	auto *ctx = static_cast<CbCtx *>(data);
	ctx->eng->set_state(ctx->id, ChannelState::Reconnecting, "");
}

void StreamEngine::on_output_reconnect_success(void *data, calldata_t *)
{
	auto *ctx = static_cast<CbCtx *>(data);
	ctx->eng->set_state(ctx->id, ChannelState::Live, "");
}

} // namespace ms
