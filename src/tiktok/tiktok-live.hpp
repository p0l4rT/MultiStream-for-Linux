#pragma once

#include "tiktok-api.hpp"

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace ms::tiktok {

// Orchestrates a TikTok LIVE Studio broadcast for one channel:
//   detect host -> precheck permission -> create room -> hand back the
//   RTMP server+key -> heartbeat every 5 s -> on stop, send finish ping.
//
// It does NOT push video itself; the caller (StreamEngine) starts an ordinary
// RTMP output with the server+key this delivers via on_ready.
class Live {
public:
	struct Callbacks {
		// Delivered on a worker thread; marshal to GUI as needed.
		std::function<void(const std::string &server, const std::string &key)> on_ready;
		std::function<void(const std::string &msg)> on_error;
		std::function<void(const std::string &msg)> on_info;
	};

	Live(std::vector<Cookie> cookies, Callbacks cb);
	~Live();

	// Begin the go-live sequence asynchronously.
	void start(const std::string &title, bool vertical,
		   const std::string &hashtag_id = "0");

	// Stop: sends the finish ping and ends the heartbeat.
	void stop();

	bool running() const { return running_.load(); }

private:
	void run(std::string title, bool vertical, std::string hashtag_id);

	std::vector<Cookie> cookies_;
	Callbacks cb_;
	std::unique_ptr<Client> client_;
	std::thread thread_;
	std::atomic<bool> running_{false};
	std::atomic<bool> stop_{false};

	std::string room_id_;
	std::string stream_id_;
};

} // namespace ms::tiktok
