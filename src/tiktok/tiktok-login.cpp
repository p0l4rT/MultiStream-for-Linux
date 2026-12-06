#include "tiktok-login.hpp"
#include "tiktok-session.hpp"
#include "../browser-panel.hpp"

#include <obs-module.h>

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>

#include <sqlite3.h>
#include <mbedtls/aes.h>
#include <mbedtls/pkcs5.h>
#include <mbedtls/md.h>
#include <mbedtls/sha256.h>

#include <cstring>

namespace ms::tiktok {

bool login_available()
{
	return obs_browser_qcef_version() > 0;
}

// --- Chromium cookie decryption (Linux os_crypt v10 / basic "peanuts") ------
namespace {
bool pbkdf2_peanuts(unsigned char out[16])
{
	const char *pw = "peanuts";
	const char *salt = "saltysalt";
	int rc = mbedtls_pkcs5_pbkdf2_hmac_ext(
		MBEDTLS_MD_SHA1, (const unsigned char *)pw, strlen(pw),
		(const unsigned char *)salt, strlen(salt), 1, 16, out);
	return rc == 0;
}

// Decrypt one Chromium encrypted_value. host_key is used to strip the
// SHA256(domain) prefix that Chromium 130+ prepends to the plaintext.
bool decrypt_value(const std::string &enc, const std::string &host_key,
		   std::string &out)
{
	if (enc.size() < 3)
		return false;
	std::string prefix = enc.substr(0, 3);
	if (prefix == "v11") {
		// Keyring-encrypted; we cannot derive the key from a plugin.
		return false;
	}
	if (prefix != "v10") {
		// No known prefix: assume plaintext (older stores).
		out = enc;
		return true;
	}

	std::string cipher = enc.substr(3);
	if (cipher.empty() || (cipher.size() % 16) != 0)
		return false;

	unsigned char key[16];
	if (!pbkdf2_peanuts(key))
		return false;

	unsigned char iv[16];
	memset(iv, ' ', sizeof(iv));

	std::string plain;
	plain.resize(cipher.size());
	mbedtls_aes_context aes;
	mbedtls_aes_init(&aes);
	if (mbedtls_aes_setkey_dec(&aes, key, 128) != 0) {
		mbedtls_aes_free(&aes);
		return false;
	}
	int rc = mbedtls_aes_crypt_cbc(&aes, MBEDTLS_AES_DECRYPT, cipher.size(),
				       iv, (const unsigned char *)cipher.data(),
				       (unsigned char *)plain.data());
	mbedtls_aes_free(&aes);
	if (rc != 0)
		return false;

	// Strip PKCS7 padding.
	unsigned char pad = (unsigned char)plain.back();
	if (pad >= 1 && pad <= 16 && pad <= plain.size())
		plain.resize(plain.size() - pad);

	// Chromium 130+ prepends SHA256(host_key) to the plaintext.
	if (plain.size() >= 32) {
		unsigned char h[32];
		mbedtls_sha256((const unsigned char *)host_key.data(),
			       host_key.size(), h, 0);
		if (memcmp(plain.data(), h, 32) == 0)
			plain = plain.substr(32);
	}
	out = std::move(plain);
	return true;
}
} // namespace

std::vector<Cookie> read_cef_cookies(const std::string &storage_dir)
{
	std::vector<Cookie> out;
	std::string db = storage_dir;
	if (!db.empty() && db.back() != '/')
		db += "/";
	db += "Cookies";

	std::string uri = "file:" + db + "?mode=ro&immutable=1";
	sqlite3 *conn = nullptr;
	if (sqlite3_open_v2(uri.c_str(), &conn,
			    SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, nullptr) !=
	    SQLITE_OK) {
		if (conn)
			sqlite3_close(conn);
		return out;
	}

	const char *sql =
		"SELECT host_key, name, encrypted_value FROM cookies "
		"WHERE host_key LIKE '%tiktok%'";
	sqlite3_stmt *st = nullptr;
	if (sqlite3_prepare_v2(conn, sql, -1, &st, nullptr) == SQLITE_OK) {
		while (sqlite3_step(st) == SQLITE_ROW) {
			std::string host =
				(const char *)sqlite3_column_text(st, 0);
			std::string name =
				(const char *)sqlite3_column_text(st, 1);
			const void *blob = sqlite3_column_blob(st, 2);
			int blen = sqlite3_column_bytes(st, 2);
			std::string enc((const char *)blob, blen);
			std::string val;
			if (decrypt_value(enc, host, val) && !val.empty())
				out.push_back({name, val});
		}
	}
	if (st)
		sqlite3_finalize(st);
	sqlite3_close(conn);
	return out;
}

// --- Embedded login dialog --------------------------------------------------

LoginDialog::LoginDialog(const std::string &channel_id, QWidget *parent)
	: QDialog(parent), channel_id_(channel_id)
{
	setWindowTitle("Iniciar sesión con TikTok");
	resize(520, 680);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 6);

	QCef *qcef = obs_browser_init_panel();
	qcef_ = qcef;

	if (!qcef) {
		auto *msg = new QLabel(
			"El navegador embebido de OBS no está disponible "
			"(suele ocurrir en Wayland nativo). Cierra esta ventana "
			"y usa el pegado de sesión, o ejecuta OBS en modo X11.",
			this);
		msg->setWordWrap(true);
		msg->setContentsMargins(12, 12, 12, 12);
		root->addWidget(msg);
		auto *close = new QPushButton("Cerrar", this);
		connect(close, &QPushButton::clicked, this, &QDialog::reject);
		root->addWidget(close);
		return;
	}

	// Isolated cookie store for this channel's login.
	std::string storage = "ms_tiktok_" + channel_id_;
	QCefCookieManager *cm = qcef->create_cookie_manager(storage, false);
	cookie_mgr_ = cm;
	BPtr<char> path = qcef->get_cookie_path(storage);
	storage_dir_ = path ? (const char *)path : "";

	QCefWidget *w = qcef->create_widget(this, "https://www.tiktok.com/login",
					    cm);
	cef_widget_ = w;
	w->allowAllPopups(true);
	root->addWidget(w, 1);

	auto *bar = new QHBoxLayout();
	status_ = new QLabel("Inicia sesión en TikTok en la ventana de arriba…",
			     this);
	status_->setContentsMargins(12, 0, 12, 0);
	bar->addWidget(status_, 1);
	auto *done = new QPushButton("Ya inicié sesión", this);
	auto *cancel = new QPushButton("Cancelar", this);
	bar->addWidget(done);
	bar->addWidget(cancel);
	root->addLayout(bar);

	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(done, &QPushButton::clicked, this, [this]() { tryCapture(); });

	// Auto-detect: when the page navigates away from the login screen.
	// String-based connect avoids referencing QCefWidget's moc symbols.
	connect(w, SIGNAL(urlChanged(const QString &)), this,
		SLOT(onCefUrl(const QString &)));

	// Safety net: poll a few times in case signals are missed.
	auto *poll = new QTimer(this);
	connect(poll, &QTimer::timeout, this, [this, poll]() {
		if (++attempts_ > 40) { // ~2 min
			poll->stop();
			return;
		}
		tryCapture();
		if (!cookies_.empty())
			poll->stop();
	});
	poll->start(3000);
}

void LoginDialog::onCefUrl(const QString &url)
{
	if (!url.contains("/login") && url.contains("tiktok.com"))
		QTimer::singleShot(1500, this, [this]() { tryCapture(); });
}

LoginDialog::~LoginDialog()
{
	if (cef_widget_)
		static_cast<QCefWidget *>(cef_widget_)->closeBrowser();
}

void LoginDialog::tryCapture()
{
	if (!cookie_mgr_ || storage_dir_.empty())
		return;
	auto *cm = static_cast<QCefCookieManager *>(cookie_mgr_);
	cm->FlushStore();

	// Give the flush a brief moment, then read the store.
	QTimer::singleShot(300, this, [this]() {
		auto cookies = read_cef_cookies(storage_dir_);
		bool hasSession = false;
		for (auto &c : cookies)
			if (c.name == "sessionid" || c.name == "sessionid_ss")
				hasSession = !c.value.empty();
		if (hasSession) {
			cookies_ = cookies;
			// Persist for the channel right away.
			Session s(channel_id_);
			std::string raw;
			for (auto &c : cookies_) {
				if (!raw.empty())
					raw += "; ";
				raw += c.name + "=" + c.value;
			}
			s.set_from_string(raw);
			if (status_)
				status_->setText("Sesión capturada ✔");
			accept();
		} else if (status_) {
			status_->setText(
				"Aún no detecto la sesión. Termina de iniciar "
				"sesión y pulsa “Ya inicié sesión”.");
		}
	});
}

} // namespace ms::tiktok
