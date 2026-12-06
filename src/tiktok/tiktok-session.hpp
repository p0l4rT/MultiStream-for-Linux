#pragma once

#include "tiktok-api.hpp"

#include <string>
#include <vector>

namespace ms::tiktok {

// Stores the TikTok session (cookies) for a channel, on disk under the module
// config dir, separate from the main config. The session is the user's own
// login cookies; this plugin never sees or handles the password.
class Session {
public:
	explicit Session(std::string channel_id);

	// Parse a pasted cookie string. Accepts either a full "Cookie:" header
	// ("sessionid=abc; tt-target-idc=useast5; ...") or a bare sessionid
	// value. Returns the parsed cookies (also stored).
	std::vector<Cookie> set_from_string(const std::string &raw);

	std::vector<Cookie> cookies() const { return cookies_; }
	bool has_session() const;      // a sessionid is present
	std::string sessionid() const; // for display (masked by caller)

	void load();
	void save() const;
	void clear();

private:
	std::string path() const;
	std::string channel_id_;
	std::vector<Cookie> cookies_;
};

// Parse a cookie string into cookies. Public for reuse/testing.
std::vector<Cookie> parse_cookie_string(const std::string &raw);

} // namespace ms::tiktok
