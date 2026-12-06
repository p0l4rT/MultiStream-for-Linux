#include "tiktok-browser.hpp"
#include "tiktok-login.hpp" // read_cef_cookies() reused for Chromium stores

#include <obs.h>
#include <obs-module.h>

#include <QDesktopServices>
#include <QUrl>

#include <sqlite3.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace ms::tiktok {

static std::string home()
{
	const char *h = getenv("HOME");
	return h ? h : "";
}

static bool has_session(const std::vector<Cookie> &c)
{
	for (auto &k : c)
		if ((k.name == "sessionid" || k.name == "sessionid_ss") &&
		    !k.value.empty())
			return true;
	return false;
}

// --- Firefox: plaintext cookies.sqlite --------------------------------------

static std::vector<Cookie> read_firefox_db(const std::string &db)
{
	std::vector<Cookie> out;
	std::string uri = "file:" + db + "?mode=ro&immutable=1";
	sqlite3 *conn = nullptr;
	if (sqlite3_open_v2(uri.c_str(), &conn,
			    SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, nullptr) !=
	    SQLITE_OK) {
		if (conn)
			sqlite3_close(conn);
		return out;
	}
	const char *sql = "SELECT name, value, host FROM moz_cookies "
			  "WHERE host LIKE '%tiktok%'";
	sqlite3_stmt *st = nullptr;
	if (sqlite3_prepare_v2(conn, sql, -1, &st, nullptr) == SQLITE_OK) {
		while (sqlite3_step(st) == SQLITE_ROW) {
			const unsigned char *n = sqlite3_column_text(st, 0);
			const unsigned char *v = sqlite3_column_text(st, 1);
			if (n && v)
				out.push_back({(const char *)n,
					       (const char *)v});
		}
	}
	if (st)
		sqlite3_finalize(st);
	sqlite3_close(conn);
	return out;
}

static std::vector<Cookie> read_firefox()
{
	std::vector<std::string> bases = {
		home() + "/snap/firefox/common/.mozilla/firefox",
		home() + "/.var/app/org.mozilla.firefox/.mozilla/firefox",
		home() + "/.mozilla/firefox",
	};
	// Collect candidate cookies.sqlite paths, newest first.
	std::vector<std::pair<fs::file_time_type, std::string>> dbs;
	for (auto &base : bases) {
		std::error_code ec;
		if (!fs::is_directory(base, ec))
			continue;
		for (auto &p : fs::directory_iterator(base, ec)) {
			fs::path db = p.path() / "cookies.sqlite";
			if (fs::exists(db, ec)) {
				auto t = fs::last_write_time(db, ec);
				dbs.push_back({t, db.string()});
			}
		}
	}
	std::sort(dbs.begin(), dbs.end(),
		  [](auto &a, auto &b) { return a.first > b.first; });

	for (auto &d : dbs) {
		auto c = read_firefox_db(d.second);
		if (has_session(c)) {
			blog(LOG_INFO,
			     "[multistream] sesión TikTok importada de Firefox: %s",
			     d.second.c_str());
			return c;
		}
	}
	return {};
}

// --- Chromium family: reuse the v10 decryptor from tiktok-login -------------

static std::vector<Cookie> read_chromium()
{
	// base dir -> profiles to try
	std::vector<std::string> bases = {
		home() + "/.config/google-chrome",
		home() + "/.config/chromium",
		home() + "/.config/BraveSoftware/Brave-Browser",
		home() + "/.config/microsoft-edge",
		home() + "/.var/app/com.google.Chrome/config/google-chrome",
		home() + "/.var/app/com.brave.Browser/config/BraveSoftware/Brave-Browser",
		home() + "/.var/app/org.chromium.Chromium/config/chromium",
	};
	std::vector<std::string> profiles = {"Default", "Profile 1", "Profile 2"};
	for (auto &base : bases) {
		std::error_code ec;
		if (!fs::is_directory(base, ec))
			continue;
		for (auto &prof : profiles) {
			std::string dir = base + "/" + prof;
			if (!fs::exists(dir + "/Cookies", ec))
				continue;
			auto c = read_cef_cookies(dir);
			if (has_session(c)) {
				blog(LOG_INFO,
				     "[multistream] sesión TikTok importada de Chromium: %s",
				     dir.c_str());
				return c;
			}
		}
	}
	return {};
}

std::vector<Cookie> import_browser_session(std::string &browser_out,
					   std::string &err)
{
	auto ff = read_firefox();
	if (has_session(ff)) {
		browser_out = "Firefox";
		return ff;
	}
	auto cr = read_chromium();
	if (has_session(cr)) {
		browser_out = "Chromium/Chrome";
		return cr;
	}
	err = "No encontré una sesión de TikTok en tu navegador. Inicia sesión "
	      "en tiktok.com y vuelve a pulsar el botón.";
	return {};
}

void open_tiktok_login()
{
	QDesktopServices::openUrl(QUrl("https://www.tiktok.com/login"));
}

} // namespace ms::tiktok
