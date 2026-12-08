#include "tiktok-live.hpp"

#include <obs.h>
#include <obs-module.h>

#include <chrono>

namespace ms::tiktok {

Live::Live(std::vector<Cookie> cookies, Callbacks cb)
	: cookies_(std::move(cookies)), cb_(std::move(cb))
{
}

Live::~Live()
{
	stop();
	if (thread_.joinable())
		thread_.join();
}

void Live::start(const std::string &title, bool vertical,
		 const std::string &hashtag_id)
{
	if (running_.load())
		return;
	stop_ = false;
	running_ = true;
	if (thread_.joinable())
		thread_.join();
	thread_ = std::thread(&Live::run, this, title, vertical, hashtag_id);
}

void Live::stop()
{
	stop_ = true;
}

static std::string json_str(obs_data_t *d, const char *k)
{
	const char *v = d ? obs_data_get_string(d, k) : nullptr;
	return v ? v : "";
}

void Live::run(std::string title, bool vertical, std::string hashtag_id)
{
	auto fail = [&](const std::string &m) {
		running_ = false;
		if (cb_.on_error)
			cb_.on_error(m);
	};

	client_ = std::make_unique<Client>(cookies_);

	if (cb_.on_info)
		cb_.on_info("Detectando servidor de TikTok...");
	std::string err;
	if (!client_->detect_host(err))
		return fail(err);

	// Precheck permission / LIVE Studio access.
	ApiResult info = client_->create_info();
	if (info.status_code != 0) {
		std::string m = json_str(info.json, "message");
		if (m.empty() && info.json) {
			obs_data_t *data = obs_data_get_obj(info.json, "data");
			m = json_str(data, "message");
			obs_data_release(data);
		}
		if (info.json)
			obs_data_release(info.json);
		return fail(m.empty()
				    ? "TikTok rechazó el inicio (¿tu cuenta tiene acceso a LIVE Studio?)"
				    : m);
	}
	if (info.json)
		obs_data_release(info.json);

	if (cb_.on_info)
		cb_.on_info("Creando sala en TikTok...");
	ApiResult room = client_->create_room(title, vertical, hashtag_id);
	if (!room.ok() || room.status_code != 0) {
		std::string m = json_str(room.json, "message");
		if (room.json)
			obs_data_release(room.json);
		return fail(m.empty() ? "No se pudo crear la sala de TikTok" : m);
	}

	// Parse the room payload.
	obs_data_t *data = obs_data_get_obj(room.json, "data");
	std::string server, key;
	if (data) {
		obs_data_t *su = obs_data_get_obj(data, "stream_url");
		std::string push = json_str(su, "rtmp_push_url");
		if (su)
			obs_data_release(su);
		// Split at the last '/': server = up to and including it.
		size_t slash = push.find_last_of('/');
		if (slash != std::string::npos) {
			server = push.substr(0, slash + 1);
			key = push.substr(slash + 1);
		}
		stream_id_ = json_str(data, "stream_id_str");
		obs_data_t *attrs = obs_data_get_obj(data, "living_room_attrs");
		room_id_ = json_str(attrs, "room_id_str");
		if (attrs)
			obs_data_release(attrs);
		obs_data_release(data);
	}
	obs_data_release(room.json);

	if (server.empty() || key.empty())
		return fail("TikTok no devolvió una URL RTMP utilizable");

	if (cb_.on_ready)
		cb_.on_ready(server, key);

	// Heartbeat loop: status=2 (living) every 5 s until asked to stop.
	while (!stop_.load()) {
		ApiResult p = client_->ping_anchor(2, room_id_, stream_id_);
		if (p.json)
			obs_data_release(p.json);
		for (int i = 0; i < 50 && !stop_.load(); i++)
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}

	// Finish: one last ping with status=4.
	ApiResult fin = client_->ping_anchor(4, room_id_, stream_id_);
	if (fin.json)
		obs_data_release(fin.json);

	running_ = false;
	if (cb_.on_info)
		cb_.on_info("Sala de TikTok finalizada");
}

} // namespace ms::tiktok
