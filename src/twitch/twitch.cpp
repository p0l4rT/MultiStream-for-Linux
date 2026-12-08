#include "twitch.hpp"

#include <obs.h>
#include <obs-module.h>
#include <util/platform.h>
#include <util/bmem.h>
#include <curl/curl.h>

#include <chrono>
#include <ctime>
#include <thread>

namespace ms::twitch {

// Public OAuth app Client ID shipped with the plugin (Client IDs are public).
const char *CLIENT_ID = "jzko7cxnjd9tj3t88qq499cnrgt9uu";

static const char *ID_HOST = "https://id.twitch.tv";
static const char *API_HOST = "https://api.twitch.tv";
static const char *SCOPES = "channel:manage:broadcast";

namespace {

struct Http {
	long status = 0;
	std::string body;
	std::string error;
};

size_t write_cb(char *ptr, size_t size, size_t nmemb, void *ud)
{
	auto *s = static_cast<std::string *>(ud);
	s->append(ptr, size * nmemb);
	return size * nmemb;
}

// One HTTP request. `bearer` adds Authorization + Client-Id (Helix); when empty
// only Client-Id is sent (the OAuth endpoints ignore it harmlessly).
Http request(const std::string &method, const std::string &url,
	     const std::string &body, const std::string &content_type,
	     const std::string &bearer)
{
	Http r;
	CURL *c = curl_easy_init();
	if (!c) {
		r.error = "curl init failed";
		return r;
	}
	struct curl_slist *h = nullptr;
	std::string cid = std::string("Client-Id: ") + CLIENT_ID;
	h = curl_slist_append(h, cid.c_str());
	if (!bearer.empty()) {
		std::string a = "Authorization: Bearer " + bearer;
		h = curl_slist_append(h, a.c_str());
	}
	if (!content_type.empty()) {
		std::string ct = "Content-Type: " + content_type;
		h = curl_slist_append(h, ct.c_str());
	}
	h = curl_slist_append(h, "Accept: application/json");

	curl_easy_setopt(c, CURLOPT_URL, url.c_str());
	curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
	curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write_cb);
	curl_easy_setopt(c, CURLOPT_WRITEDATA, &r.body);
	curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
	curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");
	if (method == "POST") {
		curl_easy_setopt(c, CURLOPT_POST, 1L);
		curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.c_str());
		curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)body.size());
	} else if (method != "GET") {
		curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, method.c_str());
		if (!body.empty()) {
			curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.c_str());
			curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE,
					 (long)body.size());
		}
	}

	CURLcode rc = curl_easy_perform(c);
	if (rc != CURLE_OK)
		r.error = curl_easy_strerror(rc);
	else
		curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r.status);
	curl_slist_free_all(h);
	curl_easy_cleanup(c);
	return r;
}

std::string url_escape(const std::string &s)
{
	CURL *c = curl_easy_init();
	char *e = curl_easy_escape(c, s.c_str(), (int)s.size());
	std::string out = e ? e : "";
	if (e)
		curl_free(e);
	curl_easy_cleanup(c);
	return out;
}

std::string jstr(obs_data_t *d, const char *k)
{
	const char *v = d ? obs_data_get_string(d, k) : nullptr;
	return v ? v : "";
}

long long now_s()
{
	return (long long)time(nullptr);
}

} // namespace

Account::Account(std::string channel_id) : channel_id_(std::move(channel_id))
{
	load();
}

std::string Account::path() const
{
	std::string file = "twitch-" + channel_id_ + ".json";
	char *p = obs_module_config_path(file.c_str());
	std::string s = p ? p : "";
	bfree(p);
	return s;
}

void Account::load()
{
	obs_data_t *root = obs_data_create_from_json_file(path().c_str());
	if (!root)
		return;
	access_ = jstr(root, "access");
	refresh_ = jstr(root, "refresh");
	login_ = jstr(root, "login");
	broadcaster_id_ = jstr(root, "broadcaster_id");
	expiry_ = obs_data_get_int(root, "expiry");
	obs_data_release(root);
}

void Account::save() const
{
	char *dir = obs_module_config_path("");
	if (dir) {
		os_mkdirs(dir);
		bfree(dir);
	}
	obs_data_t *root = obs_data_create();
	obs_data_set_string(root, "access", access_.c_str());
	obs_data_set_string(root, "refresh", refresh_.c_str());
	obs_data_set_string(root, "login", login_.c_str());
	obs_data_set_string(root, "broadcaster_id", broadcaster_id_.c_str());
	obs_data_set_int(root, "expiry", expiry_);
	obs_data_save_json_safe(root, path().c_str(), "tmp", "bak");
	obs_data_release(root);
}

void Account::clear()
{
	access_.clear();
	refresh_.clear();
	login_.clear();
	broadcaster_id_.clear();
	expiry_ = 0;
	os_unlink(path().c_str());
}

bool Account::connected() const
{
	return !access_.empty() && expiry_ > now_s() + 30;
}

DeviceCode Account::begin_device()
{
	DeviceCode dc;
	std::string body = std::string("client_id=") + CLIENT_ID +
			   "&scopes=" + url_escape(SCOPES);
	Http r = request("POST", std::string(ID_HOST) + "/oauth2/device", body,
			 "application/x-www-form-urlencoded", "");
	if (!r.error.empty()) {
		dc.error = r.error;
		return dc;
	}
	obs_data_t *j = obs_data_create_from_json(r.body.c_str());
	if (!j || !obs_data_has_user_value(j, "device_code")) {
		dc.error = r.body.empty() ? "Twitch no respondió" : r.body;
		if (j)
			obs_data_release(j);
		return dc;
	}
	dc.device_code = jstr(j, "device_code");
	dc.user_code = jstr(j, "user_code");
	dc.verification_uri = jstr(j, "verification_uri");
	if (dc.verification_uri.empty())
		dc.verification_uri = jstr(j, "verification_uri_complete");
	dc.interval = (int)obs_data_get_int(j, "interval");
	if (dc.interval <= 0)
		dc.interval = 5;
	dc.expires_in = (int)obs_data_get_int(j, "expires_in");
	obs_data_release(j);
	return dc;
}

bool Account::poll_device(const DeviceCode &dc,
			  const std::function<bool()> &cancelled, std::string &err)
{
	int interval = dc.interval;
	long long deadline = now_s() + (dc.expires_in > 0 ? dc.expires_in : 300);
	std::string body = std::string("client_id=") + CLIENT_ID +
			   "&scopes=" + url_escape(SCOPES) +
			   "&device_code=" + dc.device_code +
			   "&grant_type=urn:ietf:params:oauth:grant-type:device_code";

	while (now_s() < deadline) {
		for (int i = 0; i < interval; i++) {
			if (cancelled && cancelled()) {
				err = "cancelado";
				return false;
			}
			std::this_thread::sleep_for(std::chrono::seconds(1));
		}
		Http r = request("POST", std::string(ID_HOST) + "/oauth2/token",
				 body, "application/x-www-form-urlencoded", "");
		if (!r.error.empty()) {
			err = r.error;
			return false;
		}
		obs_data_t *j = obs_data_create_from_json(r.body.c_str());
		if (j && obs_data_has_user_value(j, "access_token")) {
			access_ = jstr(j, "access_token");
			refresh_ = jstr(j, "refresh_token");
			int ttl = (int)obs_data_get_int(j, "expires_in");
			expiry_ = now_s() + (ttl > 0 ? ttl : 3600);
			obs_data_release(j);
			std::string e2;
			ensure_broadcaster_id(e2); // also caches login_
			save();
			return true;
		}
		std::string msg = j ? jstr(j, "message") : "";
		if (j)
			obs_data_release(j);
		if (msg == "authorization_pending" || msg.empty())
			continue; // keep waiting
		if (msg == "slow_down") {
			interval += 5;
			continue;
		}
		err = msg; // expired / access_denied / etc.
		return false;
	}
	err = "El código expiró. Intenta conectar de nuevo.";
	return false;
}

bool Account::ensure_broadcaster_id(std::string &err)
{
	if (!broadcaster_id_.empty())
		return true;
	if (access_.empty()) {
		err = "No conectado";
		return false;
	}
	Http r = request("GET", std::string(API_HOST) + "/helix/users", "", "",
			 access_);
	obs_data_t *j = obs_data_create_from_json(r.body.c_str());
	obs_data_array_t *data = j ? obs_data_get_array(j, "data") : nullptr;
	if (data && obs_data_array_count(data) > 0) {
		obs_data_t *u = obs_data_array_item(data, 0);
		broadcaster_id_ = jstr(u, "id");
		login_ = jstr(u, "display_name");
		if (login_.empty())
			login_ = jstr(u, "login");
		obs_data_release(u);
	} else {
		err = r.status == 401 ? "Sesión de Twitch expirada; reconecta."
				      : "No se pudo leer tu cuenta de Twitch.";
	}
	if (data)
		obs_data_array_release(data);
	if (j)
		obs_data_release(j);
	return !broadcaster_id_.empty();
}

std::vector<std::pair<std::string, std::string>>
Account::search_categories(const std::string &query, std::string &err)
{
	std::vector<std::pair<std::string, std::string>> out;
	if (!connected()) {
		err = "No conectado";
		return out;
	}
	std::string url = std::string(API_HOST) +
			  "/helix/search/categories?first=20&query=" +
			  url_escape(query);
	Http r = request("GET", url, "", "", access_);
	obs_data_t *j = obs_data_create_from_json(r.body.c_str());
	obs_data_array_t *data = j ? obs_data_get_array(j, "data") : nullptr;
	size_t n = data ? obs_data_array_count(data) : 0;
	for (size_t i = 0; i < n; i++) {
		obs_data_t *e = obs_data_array_item(data, i);
		std::string id = jstr(e, "id");
		std::string name = jstr(e, "name");
		if (!id.empty() && !name.empty())
			out.push_back({id, name});
		obs_data_release(e);
	}
	if (data)
		obs_data_array_release(data);
	if (j)
		obs_data_release(j);
	if (out.empty() && err.empty() && r.status == 401)
		err = "Sesión de Twitch expirada; reconecta.";
	return out;
}

bool Account::update_channel(const std::string &title,
			     const std::string &game_id, std::string &err)
{
	if (!connected()) {
		err = "No conectado a Twitch (o la sesión expiró).";
		return false;
	}
	if (!ensure_broadcaster_id(err))
		return false;

	obs_data_t *b = obs_data_create();
	if (!title.empty())
		obs_data_set_string(b, "title", title.c_str());
	if (!game_id.empty())
		obs_data_set_string(b, "game_id", game_id.c_str());
	const char *json = obs_data_get_json(b);
	std::string body = json ? json : "{}";
	obs_data_release(b);

	std::string url = std::string(API_HOST) +
			  "/helix/channels?broadcaster_id=" + broadcaster_id_;
	Http r = request("PATCH", url, body, "application/json", access_);
	if (!r.error.empty()) {
		err = r.error;
		return false;
	}
	if (r.status == 204)
		return true;
	if (r.status == 401) {
		err = "Sesión de Twitch expirada; reconecta.";
		return false;
	}
	obs_data_t *j = obs_data_create_from_json(r.body.c_str());
	err = j ? jstr(j, "message") : "";
	if (j)
		obs_data_release(j);
	if (err.empty())
		err = "Twitch rechazó la actualización (código " +
		      std::to_string(r.status) + ").";
	return false;
}

} // namespace ms::twitch
