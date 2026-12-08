#include "tiktok-api.hpp"

#include <obs-module.h>
#include <curl/curl.h>

#include <cstdint>
#include <cstring>
#include <sstream>
#include <utility>

namespace ms::tiktok {

// ---------------------------------------------------------------------------
// Tiny MD5 (RFC 1321) for the x-ss-stub body checksum the official app sends.
// This is a plain body hash, NOT a request signature.
// ---------------------------------------------------------------------------
namespace {
struct MD5 {
	uint32_t a0 = 0x67452301, b0 = 0xefcdab89, c0 = 0x98badcfe, d0 = 0x10325476;
	static uint32_t rol(uint32_t x, int c) { return (x << c) | (x >> (32 - c)); }

	std::string hex(const std::string &msg)
	{
		static const uint32_t K[64] = {
			0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
			0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
			0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
			0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
			0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
			0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
			0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
			0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391};
		static const int S[64] = {7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
			5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
			4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
			6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21};
		std::string data = msg;
		uint64_t ml = (uint64_t)data.size() * 8;
		data.push_back((char)0x80);
		while (data.size() % 64 != 56)
			data.push_back(0);
		for (int i = 0; i < 8; i++)
			data.push_back((char)((ml >> (8 * i)) & 0xff));

		for (size_t off = 0; off < data.size(); off += 64) {
			uint32_t M[16];
			for (int i = 0; i < 16; i++)
				M[i] = (uint8_t)data[off + i * 4] |
				       ((uint8_t)data[off + i * 4 + 1] << 8) |
				       ((uint8_t)data[off + i * 4 + 2] << 16) |
				       ((uint8_t)data[off + i * 4 + 3] << 24);
			uint32_t A = a0, B = b0, C = c0, D = d0;
			for (int i = 0; i < 64; i++) {
				uint32_t F;
				int g;
				if (i < 16) { F = (B & C) | (~B & D); g = i; }
				else if (i < 32) { F = (D & B) | (~D & C); g = (5 * i + 1) % 16; }
				else if (i < 48) { F = B ^ C ^ D; g = (3 * i + 5) % 16; }
				else { F = C ^ (B | ~D); g = (7 * i) % 16; }
				F = F + A + K[i] + M[g];
				A = D; D = C; C = B;
				B = B + rol(F, S[i]);
			}
			a0 += A; b0 += B; c0 += C; d0 += D;
		}
		uint8_t out[16];
		uint32_t vals[4] = {a0, b0, c0, d0};
		for (int i = 0; i < 4; i++)
			for (int j = 0; j < 4; j++)
				out[i * 4 + j] = (vals[i] >> (8 * j)) & 0xff;
		static const char *hx = "0123456789abcdef";
		std::string r;
		for (int i = 0; i < 16; i++) {
			r.push_back(hx[out[i] >> 4]);
			r.push_back(hx[out[i] & 0xf]);
		}
		return r;
	}
};

std::string url_encode(const std::string &s)
{
	static const char *hx = "0123456789ABCDEF";
	std::string out;
	for (unsigned char c : s) {
		if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~')
			out.push_back(c);
		else {
			out.push_back('%');
			out.push_back(hx[c >> 4]);
			out.push_back(hx[c & 0xf]);
		}
	}
	return out;
}

size_t write_cb(char *ptr, size_t size, size_t nmemb, void *userdata)
{
	auto *s = static_cast<std::string *>(userdata);
	s->append(ptr, size * nmemb);
	return size * nmemb;
}
} // namespace

std::string md5_hex(const std::string &in)
{
	MD5 m;
	return m.hex(in);
}

std::string form_encode(const std::map<std::string, std::string> &fields)
{
	std::string out;
	for (auto &kv : fields) {
		if (!out.empty())
			out.push_back('&');
		out += url_encode(kv.first) + "=" + url_encode(kv.second);
	}
	return out;
}

std::string cookie_header(const std::vector<Cookie> &cookies)
{
	std::string out;
	for (auto &c : cookies) {
		if (!out.empty())
			out += "; ";
		out += c.name + "=" + c.value;
	}
	return out;
}

std::vector<std::string> candidate_hosts(const std::vector<Cookie> &cookies)
{
	std::string idc;
	for (auto &c : cookies)
		if (c.name == "tt-target-idc" || c.name == "store-idc")
			idc = c.value;

	std::vector<std::string> hosts;
	auto add = [&](const char *h) { hosts.push_back(std::string("https://") + h); };
	if (idc.find("useast5") != std::string::npos)
		add("webcast16-normal-useast5.tiktokv.us");
	else if (idc.find("useast8") != std::string::npos)
		add("webcast16-normal-useast8.tiktokv.us");
	else if (idc.find("alisg") != std::string::npos)
		add("webcast16-normal-c-alisg.tiktokv.com");
	else if (idc.find("useast1a") != std::string::npos || idc.find("maliva") != std::string::npos)
		add("webcast16-normal-c-useast1a.tiktokv.com");
	else if (idc.find("no1a") != std::string::npos || idc.find("useast2a") != std::string::npos)
		add("webcast16-normal-no1a.tiktokv.eu");
	// Always try the generic hosts as fallbacks.
	add("webcast.tiktokv.com");
	add("webcast16-normal-useast5.tiktokv.us");
	add("webcast16-normal-c-useast1a.tiktokv.com");
	return hosts;
}

Client::Client(std::vector<Cookie> cookies) : cookies_(std::move(cookies))
{
	cookie_hdr_ = cookie_header(cookies_);
	for (auto &c : cookies_)
		if (c.name == "store-country-code")
			region_ = c.value;
	user_agent_ =
		"Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) "
		"AppleWebKit/537.36 (KHTML, like Gecko) "
		"TikTokLIVEStudio/1.38.0 Chrome/140.0.0.0 "
		"Electron/38.0.0 Safari/537.36";
}

Client::~Client() {}

std::map<std::string, std::string> Client::common_params() const
{
	std::map<std::string, std::string> p = {
		{"aid", "8311"},
		{"app_name", "tiktok_live_studio"},
		{"channel", "studio"},
		{"device_platform", "mac"},
		{"version_code", "1.38.0"},
		{"webcast_sdk_version", "1380"},
		{"live_mode", "6"},
		{"language", language_},
		{"app_language", language_},
		{"webcast_language", language_},
		{"device_id", "0"},
		{"install_id", "0"},
		{"browser_language", language_},
		{"browser_platform", "MacIntel"},
		{"browser_name", "Mozilla"},
	};
	if (!region_.empty())
		p["priority_region"] = region_;
	return p;
}

ApiResult Client::request(const std::string &method, const std::string &path,
			  const std::map<std::string, std::string> &params,
			  const std::map<std::string, std::string> *form,
			  const std::string &base)
{
	ApiResult res;
	CURL *curl = curl_easy_init();
	if (!curl) {
		res.error = "curl init failed";
		return res;
	}

	std::string url = (base.empty() ? host_ : base) + path;
	std::string qs = form_encode(params);
	if (!qs.empty())
		url += (url.find('?') == std::string::npos ? "?" : "&") + qs;

	std::string body;
	struct curl_slist *hdrs = nullptr;
	std::string ua = "user-agent: " + user_agent_;
	hdrs = curl_slist_append(hdrs, ua.c_str());
	hdrs = curl_slist_append(hdrs, "accept: application/json, text/plain, */*");
	hdrs = curl_slist_append(hdrs, "referer: https://www.tiktok.com/");
	hdrs = curl_slist_append(hdrs, "sdk_aid: 8311");
	if (!region_.empty()) {
		std::string h = "x-tt-store-region: " + region_;
		hdrs = curl_slist_append(hdrs, h.c_str());
	}
	if (!cookie_hdr_.empty()) {
		std::string h = "cookie: " + cookie_hdr_;
		hdrs = curl_slist_append(hdrs, h.c_str());
	}

	if (method == "POST") {
		body = form ? form_encode(*form) : "";
		std::string stub = "x-ss-stub: " + md5_hex(body);
		hdrs = curl_slist_append(hdrs, stub.c_str());
		hdrs = curl_slist_append(
			hdrs,
			"content-type: application/x-www-form-urlencoded; charset=UTF-8");
		curl_easy_setopt(curl, CURLOPT_POST, 1L);
		curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
		curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)body.size());
	}

	curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
	curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
	curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_cb);
	curl_easy_setopt(curl, CURLOPT_WRITEDATA, &res.raw);
	curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
	curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
	curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");

	CURLcode rc = curl_easy_perform(curl);
	if (rc != CURLE_OK) {
		res.error = curl_easy_strerror(rc);
	} else {
		curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &res.http_status);
		if (!res.raw.empty()) {
			res.json = obs_data_create_from_json(res.raw.c_str());
			if (res.json && obs_data_has_user_value(res.json, "status_code"))
				res.status_code =
					(int)obs_data_get_int(res.json, "status_code");
		}
	}
	curl_slist_free_all(hdrs);
	curl_easy_cleanup(curl);
	return res;
}

bool Client::detect_host(std::string &err)
{
	for (auto &base : candidate_hosts(cookies_)) {
		auto params = common_params();
		params["live_studio"] = "1";
		ApiResult r = request("GET", "/webcast/room/create_info/", params,
				      nullptr, base);
		if (r.ok() && r.status_code != 20003) {
			host_ = base;
			if (r.json)
				obs_data_release(r.json);
			return true;
		}
		if (r.json)
			obs_data_release(r.json);
	}
	err = "Ningún host de TikTok aceptó la sesión (¿iniciaste sesión?)";
	return false;
}

ApiResult Client::create_info()
{
	auto p = common_params();
	p["live_studio"] = "1";
	return request("GET", "/webcast/room/create_info/", p, nullptr);
}

ApiResult Client::studio_permission()
{
	return request("GET", "/webcast/room/live_podcast/", common_params(),
		       nullptr);
}

ApiResult Client::hashtag_list()
{
	auto p = common_params();
	p["live_studio"] = "1";
	return request("GET", "/webcast/room/hashtag/list/", p, nullptr);
}

ApiResult Client::create_room(const std::string &title, bool vertical,
			      const std::string &hashtag_id)
{
	std::map<std::string, std::string> form = {
		{"title", title},
		{"live_studio", "1"},
		{"gen_replay", "true"},
		{"chat_auth", "1"},
		{"gift_auth", "1"},
		{"chat_l2", "1"},
		{"star_comment_switch", "true"},
		{"cover_uri", ""},
		{"close_room_when_close_stream", "false"},
		{"hashtag_id", hashtag_id.empty() ? "0" : hashtag_id},
		{"game_tag_id", "0"},
		{"multi_stream_scene", "0"},
		{"multi_stream_source", vertical ? "1" : "0"},
	};
	return request("POST", "/webcast/room/create/", common_params(), &form);
}

ApiResult Client::ping_anchor(int status, const std::string &room_id,
			      const std::string &stream_id)
{
	std::map<std::string, std::string> form = {
		{"status", std::to_string(status)},
		{"room_id", room_id},
		{"stream_id", stream_id},
	};
	return request("POST", "/webcast/room/ping/anchor/", common_params(),
		       &form);
}

// The topic list shape isn't documented, so (like the reference project) walk
// the response's "data" recursively and keep every object that looks like a
// hashtag: it has an id (id_str, else id) and a name (title/show_name/full_name).
static void walk_topics(obs_data_t *node, int depth,
			std::vector<std::pair<std::string, std::string>> &out,
			std::map<std::string, bool> &seen)
{
	if (!node || depth > 6)
		return;

	std::string id = obs_data_get_string(node, "id_str");
	if (id.empty() && obs_data_has_user_value(node, "id")) {
		long long v = obs_data_get_int(node, "id");
		if (v != 0)
			id = std::to_string(v);
	}
	std::string name = obs_data_get_string(node, "title");
	if (name.empty())
		name = obs_data_get_string(node, "show_name");
	if (name.empty())
		name = obs_data_get_string(node, "full_name");
	if (!id.empty() && id != "0" && !name.empty() && !seen.count(id)) {
		seen[id] = true;
		out.push_back({id, name});
	}

	for (obs_data_item_t *it = obs_data_first(node); it;
	     obs_data_item_next(&it)) {
		enum obs_data_type t = obs_data_item_gettype(it);
		if (t == OBS_DATA_OBJECT) {
			obs_data_t *child = obs_data_item_get_obj(it);
			walk_topics(child, depth + 1, out, seen);
			obs_data_release(child);
		} else if (t == OBS_DATA_ARRAY) {
			obs_data_array_t *arr = obs_data_item_get_array(it);
			size_t n = obs_data_array_count(arr);
			for (size_t i = 0; i < n; i++) {
				obs_data_t *e = obs_data_array_item(arr, i);
				walk_topics(e, depth + 1, out, seen);
				obs_data_release(e);
			}
			obs_data_array_release(arr);
		}
	}
}

static void collect_from(ApiResult &r,
			 std::vector<std::pair<std::string, std::string>> &out,
			 std::map<std::string, bool> &seen)
{
	if (!r.json)
		return;
	obs_data_t *data = obs_data_get_obj(r.json, "data");
	walk_topics(data ? data : r.json, 0, out, seen);
	if (data)
		obs_data_release(data);
}

std::vector<std::pair<std::string, std::string>>
fetch_topics(const std::vector<Cookie> &cookies, std::string &err)
{
	std::vector<std::pair<std::string, std::string>> out;
	std::map<std::string, bool> seen;

	Client c(cookies);
	if (!c.detect_host(err))
		return out;

	ApiResult tags = c.hashtag_list();
	collect_from(tags, out, seen);
	if (tags.json)
		obs_data_release(tags.json);

	// Merge in anything exposed by create_info (topics live there too).
	ApiResult info = c.create_info();
	collect_from(info, out, seen);
	if (info.json)
		obs_data_release(info.json);

	if (out.empty() && err.empty())
		err = "TikTok no devolvió temas.";
	return out;
}

} // namespace ms::tiktok
