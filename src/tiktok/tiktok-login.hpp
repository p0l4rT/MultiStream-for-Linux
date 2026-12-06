#pragma once

#include "tiktok-api.hpp"

#include <QDialog>
#include <string>
#include <vector>

class QLabel;

namespace ms::tiktok {

// True when OBS's embedded browser (QCef) is usable in this session. This is
// the case under X11/XWayland; on native Wayland OBS disables QCef and this
// returns false (callers then fall back to pasting the session).
bool login_available();

// Decrypt + read the cookies TikTok set in a CEF cookie store at the given
// absolute storage path (the directory containing the "Cookies" SQLite file).
// Handles Linux os_crypt "v10" (basic/peanuts key). Returns the TikTok session
// cookies, or empty on failure (e.g. keyring-encrypted "v11" store).
std::vector<Cookie> read_cef_cookies(const std::string &storage_dir);

// Modal dialog that embeds the TikTok login page in OBS's browser. On success
// (user logged in and a sessionid cookie is present) result() returns the
// captured cookies and exec() returns QDialog::Accepted.
class LoginDialog : public QDialog {
	Q_OBJECT
public:
	explicit LoginDialog(const std::string &channel_id,
			     QWidget *parent = nullptr);
	~LoginDialog() override;

	std::vector<Cookie> result() const { return cookies_; }

private slots:
	// Connected to QCefWidget's urlChanged via the string-based SIGNAL form
	// (QCefWidget's moc lives in obs-browser, so a pointer-to-member connect
	// would need link symbols it does not export).
	void onCefUrl(const QString &url);

private:
	void tryCapture();

	std::string channel_id_;
	std::string storage_dir_;
	std::vector<Cookie> cookies_;
	QLabel *status_ = nullptr;
	void *cef_widget_ = nullptr;   // QCefWidget*
	void *cookie_mgr_ = nullptr;   // QCefCookieManager*
	void *qcef_ = nullptr;         // QCef*
	int attempts_ = 0;
};

} // namespace ms::tiktok
