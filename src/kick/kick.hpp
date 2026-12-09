#pragma once

#include <string>
#include <utility>
#include <vector>

namespace ms::kick {

// The OAuth app credentials, read from the local file kick-app.json in the
// module config dir (never committed). Each user supplies their own.
struct AppCreds {
	std::string client_id;
	std::string client_secret;
	std::string redirect_uri;
	bool ok = false; // client_id + client_secret + redirect_uri all present
};

AppCreds load_app_creds();

// Write the Kick OAuth credentials to the local kick-app.json (redirect_uri is
// fixed to the loopback the plugin listens on). Returns false on write error.
bool save_app_creds(const std::string &client_id,
		    const std::string &client_secret, std::string &err);

// What onConnect needs to start the PKCE authorization-code flow.
struct AuthStart {
	std::string authorize_url; // open this in the browser
	std::string verifier;      // PKCE code_verifier (keep for the exchange)
	std::string state;         // CSRF state to match on the redirect
	std::string redirect_uri;  // echoed from the creds
	std::string error;         // non-empty on failure (e.g. missing creds)
};

// Build the authorize URL + PKCE material. Does no network.
AuthStart begin_auth();

// A connected Kick account for one channel: token stored on disk under the
// module config dir. Sets the stream title and category via the public API.
class Account {
public:
	explicit Account(std::string channel_id);

	bool connected() const;          // a non-expired token is stored
	std::string login() const { return login_; }
	void clear();

	// Exchange the authorization code for tokens (blocking; off the GUI).
	bool exchange_code(const std::string &code, const std::string &verifier,
			   std::string &err);

	// --- API (blocking; off the GUI thread) ---
	// {id, name} category matches (id is the integer category id as text).
	std::vector<std::pair<std::string, std::string>>
	search_categories(const std::string &query, std::string &err);
	// Set title and/or category. category_id "" leaves the category
	// unchanged; title "" leaves the title unchanged.
	bool update_channel(const std::string &title,
			    const std::string &category_id, std::string &err);

private:
	bool refresh_if_needed(std::string &err);
	void fetch_login(); // best-effort cache of the channel slug
	void load();
	void save() const;
	std::string path() const;

	std::string channel_id_;
	std::string access_;
	std::string refresh_;
	std::string login_;
	long long expiry_ = 0; // epoch seconds
};

} // namespace ms::kick
