#include "tiktok-session.hpp"

#include <obs-module.h>
#include <util/platform.h>

#include <algorithm>
#include <cctype>

namespace ms::tiktok {

static std::string trim(const std::string &s)
{
	size_t a = s.find_first_not_of(" \t\r\n");
	size_t b = s.find_last_not_of(" \t\r\n");
	return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

std::vector<Cookie> parse_cookie_string(const std::string &raw)
{
	std::string s = trim(raw);
	// Drop a leading "Cookie:" if the user pasted the whole header.
	if (s.rfind("Cookie:", 0) == 0)
		s = trim(s.substr(7));
	if (s.rfind("cookie:", 0) == 0)
		s = trim(s.substr(7));

	std::vector<Cookie> out;
	// Bare sessionid value (no "=" and no ";").
	if (s.find('=') == std::string::npos && s.find(';') == std::string::npos) {
		if (!s.empty())
			out.push_back({"sessionid", s});
		return out;
	}

	size_t pos = 0;
	while (pos < s.size()) {
		size_t semi = s.find(';', pos);
		std::string pair = s.substr(pos, semi == std::string::npos
							 ? std::string::npos
							 : semi - pos);
		pos = semi == std::string::npos ? s.size() : semi + 1;
		size_t eq = pair.find('=');
		if (eq == std::string::npos)
			continue;
		std::string name = trim(pair.substr(0, eq));
		std::string val = trim(pair.substr(eq + 1));
		if (!name.empty())
			out.push_back({name, val});
	}
	return out;
}

Session::Session(std::string channel_id) : channel_id_(std::move(channel_id))
{
	load();
}

std::string Session::path() const
{
	std::string file = "tiktok-" + channel_id_ + ".json";
	char *p = obs_module_config_path(file.c_str());
	std::string s = p ? p : "";
	bfree(p);
	return s;
}

std::vector<Cookie> Session::set_from_string(const std::string &raw)
{
	cookies_ = parse_cookie_string(raw);
	save();
	return cookies_;
}

bool Session::has_session() const
{
	for (auto &c : cookies_)
		if (c.name == "sessionid" || c.name == "sessionid_ss")
			return !c.value.empty();
	return false;
}

std::string Session::sessionid() const
{
	for (auto &c : cookies_)
		if (c.name == "sessionid")
			return c.value;
	for (auto &c : cookies_)
		if (c.name == "sessionid_ss")
			return c.value;
	return "";
}

void Session::load()
{
	cookies_.clear();
	obs_data_t *root = obs_data_create_from_json_file(path().c_str());
	if (!root)
		return;
	obs_data_array_t *arr = obs_data_get_array(root, "cookies");
	size_t n = arr ? obs_data_array_count(arr) : 0;
	for (size_t i = 0; i < n; i++) {
		obs_data_t *c = obs_data_array_item(arr, i);
		cookies_.push_back({obs_data_get_string(c, "name"),
				    obs_data_get_string(c, "value")});
		obs_data_release(c);
	}
	obs_data_array_release(arr);
	obs_data_release(root);
}

void Session::save() const
{
	char *dir = obs_module_config_path("");
	if (dir) {
		os_mkdirs(dir);
		bfree(dir);
	}
	obs_data_t *root = obs_data_create();
	obs_data_array_t *arr = obs_data_array_create();
	for (auto &c : cookies_) {
		obs_data_t *o = obs_data_create();
		obs_data_set_string(o, "name", c.name.c_str());
		obs_data_set_string(o, "value", c.value.c_str());
		obs_data_array_push_back(arr, o);
		obs_data_release(o);
	}
	obs_data_set_array(root, "cookies", arr);
	obs_data_array_release(arr);
	obs_data_save_json_safe(root, path().c_str(), "tmp", "bak");
	obs_data_release(root);
}

void Session::clear()
{
	cookies_.clear();
	os_unlink(path().c_str());
}

} // namespace ms::tiktok
