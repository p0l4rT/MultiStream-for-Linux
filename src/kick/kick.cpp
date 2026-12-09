#include "kick.hpp"

#include <obs.h>
#include <obs-module.h>
#include <util/platform.h>
#include <util/bmem.h>
#include <curl/curl.h>

#include <cstdint>
#include <cstring>
#include <ctime>
#include <random>

namespace ms::kick {

static const char *ID_HOST = "https://id.kick.com";
static const char *API_HOST = "https://api.kick.com";
static const char *SCOPES = "channel:write channel:read user:read";

namespace {

// ---------------------------------------------------------------- SHA-256 ---
// Compact public-domain SHA-256 (enough for PKCE S256 challenges).
struct Sha256 {
	uint32_t s[8];
	uint64_t len = 0;
	uint8_t buf[64];
	size_t n = 0;

	static uint32_t ror(uint32_t x, int r)
	{
		return (x >> r) | (x << (32 - r));
	}

	Sha256()
	{
		static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85,
					       0x3c6ef372, 0xa54ff53a,
					       0x510e527f, 0x9b05688c,
					       0x1f83d9ab, 0x5be0cd19};
		memcpy(s, iv, sizeof(iv));
	}

	void block(const uint8_t *p)
	{
		static const uint32_t k[64] = {
			0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5,
			0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
			0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
			0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
			0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc,
			0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
			0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7,
			0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
			0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
			0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
			0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
			0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
			0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5,
			0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
			0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
			0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
		uint32_t w[64];
		for (int i = 0; i < 16; i++)
			w[i] = (p[i * 4] << 24) | (p[i * 4 + 1] << 16) |
			       (p[i * 4 + 2] << 8) | p[i * 4 + 3];
		for (int i = 16; i < 64; i++) {
			uint32_t s0 = ror(w[i - 15], 7) ^ ror(w[i - 15], 18) ^
				      (w[i - 15] >> 3);
			uint32_t s1 = ror(w[i - 2], 17) ^ ror(w[i - 2], 19) ^
				      (w[i - 2] >> 10);
			w[i] = w[i - 16] + s0 + w[i - 7] + s1;
		}
		uint32_t a = s[0], b = s[1], c = s[2], d = s[3], e = s[4],
			 f = s[5], g = s[6], h = s[7];
		for (int i = 0; i < 64; i++) {
			uint32_t S1 = ror(e, 6) ^ ror(e, 11) ^ ror(e, 25);
			uint32_t ch = (e & f) ^ (~e & g);
			uint32_t t1 = h + S1 + ch + k[i] + w[i];
			uint32_t S0 = ror(a, 2) ^ ror(a, 13) ^ ror(a, 22);
			uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
			uint32_t t2 = S0 + mj;
			h = g; g = f; f = e; e = d + t1;
			d = c; c = b; b = a; a = t1 + t2;
		}
		s[0] += a; s[1] += b; s[2] += c; s[3] += d;
		s[4] += e; s[5] += f; s[6] += g; s[7] += h;
	}

	void update(const uint8_t *p, size_t l)
	{
		len += l;
		while (l) {
			size_t take = 64 - n < l ? 64 - n : l;
			memcpy(buf + n, p, take);
			n += take; p += take; l -= take;
			if (n == 64) { block(buf); n = 0; }
		}
	}

	void final(uint8_t out[32])
	{
		uint64_t bits = len * 8;
		uint8_t pad = 0x80;
		update(&pad, 1);
		uint8_t zero = 0;
		while (n != 56)
			update(&zero, 1);
		uint8_t lenb[8];
		for (int i = 0; i < 8; i++)
			lenb[i] = (uint8_t)(bits >> (56 - i * 8));
		update(lenb, 8);
		for (int i = 0; i < 8; i++) {
			out[i * 4] = (uint8_t)(s[i] >> 24);
			out[i * 4 + 1] = (uint8_t)(s[i] >> 16);
			out[i * 4 + 2] = (uint8_t)(s[i] >> 8);
			out[i * 4 + 3] = (uint8_t)s[i];
		}
	}
};

std::string base64url(const uint8_t *data, size_t len)
{
	static const char *tbl =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
	std::string out;
	for (size_t i = 0; i < len; i += 3) {
		uint32_t n = data[i] << 16;
		if (i + 1 < len) n |= data[i + 1] << 8;
		if (i + 2 < len) n |= data[i + 2];
		out += tbl[(n >> 18) & 63];
		out += tbl[(n >> 12) & 63];
		if (i + 1 < len) out += tbl[(n >> 6) & 63];
		if (i + 2 < len) out += tbl[n & 63];
	}
	return out; // no padding (URL-safe)
}

std::string rand_bytes_b64url(size_t n)
{
	std::random_device rd;
	std::vector<uint8_t> b(n);
	for (auto &x : b)
		x = (uint8_t)(rd() & 0xff);
	return base64url(b.data(), b.size());
}

std::string pkce_challenge(const std::string &verifier)
{
	Sha256 h;
	h.update((const uint8_t *)verifier.data(), verifier.size());
	uint8_t digest[32];
	h.final(digest);
	return base64url(digest, 32);
}

// ------------------------------------------------------------------- HTTP ---
struct Http {
	long status = 0;
	std::string body;
	std::string error;
};

size_t write_cb(char *ptr, size_t size, size_t nmemb, void *ud)
{
	static_cast<std::string *>(ud)->append(ptr, size * nmemb);
	return size * nmemb;
}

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

long long now_s() { return (long long)time(nullptr); }

} // namespace

// ----------------------------------------------------------- app creds ---
AppCreds load_app_creds()
{
	AppCreds a;
	char *p = obs_module_config_path("kick-app.json");
	obs_data_t *root = p ? obs_data_create_from_json_file(p) : nullptr;
	bfree(p);
	if (!root)
		return a;
	a.client_id = jstr(root, "client_id");
	a.client_secret = jstr(root, "client_secret");
	a.redirect_uri = jstr(root, "redirect_uri");
	obs_data_release(root);
	// Treat the placeholder as "not set".
	if (a.client_secret == "PEGA_AQUI_TU_CLIENT_SECRET")
		a.client_secret.clear();
	a.ok = !a.client_id.empty() && !a.client_secret.empty() &&
	       !a.redirect_uri.empty();
	return a;
}

bool save_app_creds(const std::string &client_id,
		    const std::string &client_secret, std::string &err)
{
	char *dir = obs_module_config_path("");
	if (dir) {
		os_mkdirs(dir);
		bfree(dir);
	}
	char *p = obs_module_config_path("kick-app.json");
	obs_data_t *root = obs_data_create();
	obs_data_set_string(root, "client_id", client_id.c_str());
	obs_data_set_string(root, "client_secret", client_secret.c_str());
	obs_data_set_string(root, "redirect_uri",
			    "http://localhost:3474/callback");
	bool ok = p && obs_data_save_json_safe(root, p, "tmp", "bak");
	obs_data_release(root);
	bfree(p);
	if (!ok)
		err = "No se pudo guardar kick-app.json";
	return ok;
}

AuthStart begin_auth()
{
	AuthStart s;
	AppCreds creds = load_app_creds();
	if (!creds.ok) {
		s.error = "Faltan credenciales de Kick en kick-app.json "
			  "(client_id / client_secret / redirect_uri).";
		return s;
	}
	s.verifier = rand_bytes_b64url(48); // ~64 chars, within 43..128
	s.state = rand_bytes_b64url(16);
	s.redirect_uri = creds.redirect_uri;
	std::string challenge = pkce_challenge(s.verifier);
	s.authorize_url = std::string(ID_HOST) + "/oauth/authorize" +
			  "?response_type=code" +
			  "&client_id=" + url_escape(creds.client_id) +
			  "&redirect_uri=" + url_escape(creds.redirect_uri) +
			  "&scope=" + url_escape(SCOPES) +
			  "&state=" + url_escape(s.state) +
			  "&code_challenge=" + url_escape(challenge) +
			  "&code_challenge_method=S256";
	return s;
}

// -------------------------------------------------------------- Account ---
Account::Account(std::string channel_id) : channel_id_(std::move(channel_id))
{
	load();
}

std::string Account::path() const
{
	std::string file = "kick-" + channel_id_ + ".json";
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
	obs_data_set_int(root, "expiry", expiry_);
	obs_data_save_json_safe(root, path().c_str(), "tmp", "bak");
	obs_data_release(root);
}

void Account::clear()
{
	access_.clear();
	refresh_.clear();
	login_.clear();
	expiry_ = 0;
	os_unlink(path().c_str());
}

bool Account::connected() const
{
	return !access_.empty() && expiry_ > now_s() + 30;
}

bool Account::exchange_code(const std::string &code,
			    const std::string &verifier, std::string &err)
{
	AppCreds creds = load_app_creds();
	if (!creds.ok) {
		err = "Faltan credenciales de Kick en kick-app.json.";
		return false;
	}
	std::string body =
		"grant_type=authorization_code" +
		std::string("&client_id=") + url_escape(creds.client_id) +
		"&client_secret=" + url_escape(creds.client_secret) +
		"&redirect_uri=" + url_escape(creds.redirect_uri) +
		"&code_verifier=" + url_escape(verifier) +
		"&code=" + url_escape(code);
	Http r = request("POST", std::string(ID_HOST) + "/oauth/token", body,
			 "application/x-www-form-urlencoded", "");
	if (!r.error.empty()) {
		err = r.error;
		return false;
	}
	obs_data_t *j = obs_data_create_from_json(r.body.c_str());
	if (!j || !obs_data_has_user_value(j, "access_token")) {
		err = j ? jstr(j, "message") : "";
		if (err.empty())
			err = "Kick rechazó el token (código " +
			      std::to_string(r.status) + ").";
		if (j)
			obs_data_release(j);
		return false;
	}
	access_ = jstr(j, "access_token");
	refresh_ = jstr(j, "refresh_token");
	int ttl = (int)obs_data_get_int(j, "expires_in");
	expiry_ = now_s() + (ttl > 0 ? ttl : 3600);
	obs_data_release(j);
	fetch_login();
	save();
	return true;
}

bool Account::refresh_if_needed(std::string &err)
{
	if (connected())
		return true;
	if (refresh_.empty()) {
		err = "Sesión de Kick expirada; reconecta.";
		return false;
	}
	AppCreds creds = load_app_creds();
	if (!creds.ok) {
		err = "Faltan credenciales de Kick en kick-app.json.";
		return false;
	}
	std::string body =
		"grant_type=refresh_token" +
		std::string("&client_id=") + url_escape(creds.client_id) +
		"&client_secret=" + url_escape(creds.client_secret) +
		"&refresh_token=" + url_escape(refresh_);
	Http r = request("POST", std::string(ID_HOST) + "/oauth/token", body,
			 "application/x-www-form-urlencoded", "");
	obs_data_t *j = obs_data_create_from_json(r.body.c_str());
	if (j && obs_data_has_user_value(j, "access_token")) {
		access_ = jstr(j, "access_token");
		std::string nr = jstr(j, "refresh_token");
		if (!nr.empty())
			refresh_ = nr;
		int ttl = (int)obs_data_get_int(j, "expires_in");
		expiry_ = now_s() + (ttl > 0 ? ttl : 3600);
		obs_data_release(j);
		save();
		return true;
	}
	err = j ? jstr(j, "message") : "";
	if (j)
		obs_data_release(j);
	if (err.empty())
		err = "No se pudo refrescar la sesión de Kick; reconecta.";
	return false;
}

void Account::fetch_login()
{
	Http r = request("GET", std::string(API_HOST) + "/public/v1/channels",
			 "", "", access_);
	obs_data_t *j = obs_data_create_from_json(r.body.c_str());
	obs_data_array_t *data = j ? obs_data_get_array(j, "data") : nullptr;
	if (data && obs_data_array_count(data) > 0) {
		obs_data_t *ch = obs_data_array_item(data, 0);
		login_ = jstr(ch, "slug");
		obs_data_release(ch);
	}
	if (data)
		obs_data_array_release(data);
	if (j)
		obs_data_release(j);
}

std::vector<std::pair<std::string, std::string>>
Account::search_categories(const std::string &query, std::string &err)
{
	std::vector<std::pair<std::string, std::string>> out;
	if (!refresh_if_needed(err))
		return out;
	std::string url = std::string(API_HOST) +
			  "/public/v2/categories?name=" + url_escape(query);
	Http r = request("GET", url, "", "", access_);
	obs_data_t *j = obs_data_create_from_json(r.body.c_str());
	obs_data_array_t *data = j ? obs_data_get_array(j, "data") : nullptr;
	size_t n = data ? obs_data_array_count(data) : 0;
	for (size_t i = 0; i < n; i++) {
		obs_data_t *e = obs_data_array_item(data, i);
		long long id = obs_data_get_int(e, "id");
		std::string name = jstr(e, "name");
		if (id > 0 && !name.empty())
			out.push_back({std::to_string(id), name});
		obs_data_release(e);
	}
	if (data)
		obs_data_array_release(data);
	if (j)
		obs_data_release(j);
	if (out.empty() && err.empty() && r.status == 401)
		err = "Sesión de Kick expirada; reconecta.";
	return out;
}

bool Account::update_channel(const std::string &title,
			     const std::string &category_id, std::string &err)
{
	if (!refresh_if_needed(err))
		return false;
	if (title.empty() && category_id.empty())
		return true; // nothing to do

	obs_data_t *b = obs_data_create();
	if (!title.empty())
		obs_data_set_string(b, "stream_title", title.c_str());
	if (!category_id.empty()) {
		long long cid = atoll(category_id.c_str());
		if (cid > 0)
			obs_data_set_int(b, "category_id", cid);
	}
	const char *json = obs_data_get_json(b);
	std::string body = json ? json : "{}";
	obs_data_release(b);

	Http r = request("PATCH",
			 std::string(API_HOST) + "/public/v1/channels", body,
			 "application/json", access_);
	if (!r.error.empty()) {
		err = r.error;
		return false;
	}
	if (r.status == 204 || r.status == 200)
		return true;
	if (r.status == 401) {
		err = "Sesión de Kick expirada; reconecta.";
		return false;
	}
	obs_data_t *j = obs_data_create_from_json(r.body.c_str());
	err = j ? jstr(j, "message") : "";
	if (j)
		obs_data_release(j);
	if (err.empty())
		err = "Kick rechazó la actualización (código " +
		      std::to_string(r.status) + ").";
	return false;
}

} // namespace ms::kick
