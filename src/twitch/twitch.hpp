#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ms::twitch {

// Embedded OAuth app Client ID (public value). All users of the plugin share
// this app and only authorize via login; nobody registers their own app.
extern const char *CLIENT_ID;

// Result of starting the device-code flow.
struct DeviceCode {
	std::string device_code;
	std::string user_code;        // the user types this at the verify URL
	std::string verification_uri; // where to enter the code
	int interval = 5;             // seconds between polls
	int expires_in = 0;           // lifetime of the device code
	std::string error;            // non-empty on failure
};

// A connected Twitch account for one channel: stores the token on disk (under
// the module config dir) and runs the Helix calls needed to set the stream
// title and category. Device-code flow means no client secret is needed.
class Account {
public:
	explicit Account(std::string channel_id);

	bool connected() const;          // a non-expired token is stored
	std::string login() const { return login_; } // cached display login
	void clear();                    // forget the token

	// --- device-code login (blocking network; call off the GUI thread) ---
	DeviceCode begin_device();
	// Poll until the user authorizes. Returns true on success. `cancelled`
	// is checked between polls so the caller can abort.
	bool poll_device(const DeviceCode &dc,
			 const std::function<bool()> &cancelled, std::string &err);

	// --- Helix (blocking; call off the GUI thread) ---
	// {id, name} category matches for a search query.
	std::vector<std::pair<std::string, std::string>>
	search_categories(const std::string &query, std::string &err);
	// Set the channel title and/or category. game_id "" leaves category
	// unchanged; title "" leaves the title unchanged.
	bool update_channel(const std::string &title, const std::string &game_id,
			    std::string &err);

private:
	bool ensure_broadcaster_id(std::string &err); // GET /helix/users
	void load();
	void save() const;
	std::string path() const;

	std::string channel_id_;
	std::string access_;
	std::string refresh_;
	std::string login_;
	std::string broadcaster_id_;
	long long expiry_ = 0; // epoch seconds; token invalid once past
};

} // namespace ms::twitch
