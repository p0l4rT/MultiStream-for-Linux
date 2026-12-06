#pragma once

#include <obs.h>
#include <map>
#include <string>
#include <vector>

namespace ms::tiktok {

// A minimal cookie as read from the embedded browser / pasted by the user.
struct Cookie {
	std::string name;
	std::string value;
};

std::string cookie_header(const std::vector<Cookie> &cookies);
std::string md5_hex(const std::string &in);
std::string form_encode(const std::map<std::string, std::string> &fields);

// Result of an HTTP call: parsed JSON (obs_data, may be null), raw body, status.
struct ApiResult {
	long http_status = 0;
	int status_code = -1; // TikTok's data-level status_code, or -1
	obs_data_t *json = nullptr; // owned by caller; release with obs_data_release
	std::string raw;
	std::string error; // non-empty on transport failure
	bool ok() const { return error.empty() && http_status >= 200 && http_status < 300; }
};

// Thin client over the TikTok LIVE Studio webcast endpoints. It sends ONLY the
// logged-in user's own cookies: no request signing, no device registration.
// It does not log in and never handles the password; see TikTokSession.
class Client {
public:
	explicit Client(std::vector<Cookie> cookies);
	~Client();

	void set_language(const std::string &lang) { language_ = lang; }

	// Pick the webcast host for this account's data centre.
	bool detect_host(std::string &err);

	// GET /webcast/room/create_info/?live_studio=1  (precheck)
	ApiResult create_info();

	// GET /webcast/room/live_podcast/  (LIVE Studio permission state)
	ApiResult studio_permission();

	// POST /webcast/room/create/  (returns room + stream_url)
	// vertical selects multi_stream_source=1.
	ApiResult create_room(const std::string &title, bool vertical,
			      long long hashtag_id = 0);

	// POST /webcast/room/ping/anchor/
	ApiResult ping_anchor(int status, const std::string &room_id,
			      const std::string &stream_id);

	const std::string &host() const { return host_; }

private:
	ApiResult request(const std::string &method, const std::string &path,
			  const std::map<std::string, std::string> &params,
			  const std::map<std::string, std::string> *form,
			  const std::string &base = "");

	std::map<std::string, std::string> common_params() const;

	std::vector<Cookie> cookies_;
	std::string cookie_hdr_;
	std::string region_;
	std::string host_ = "https://webcast.tiktokv.com";
	std::string language_ = "en";
	std::string user_agent_;
};

// Candidate webcast hosts derived from the account's idc cookie.
std::vector<std::string> candidate_hosts(const std::vector<Cookie> &cookies);

} // namespace ms::tiktok
