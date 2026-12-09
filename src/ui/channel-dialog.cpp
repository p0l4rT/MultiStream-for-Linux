#include "channel-dialog.hpp"
#include "../i18n.hpp"
#include "../tiktok/tiktok-session.hpp"
#include "../tiktok/tiktok-login.hpp"
#include "../tiktok/tiktok-browser.hpp"
#include "../tiktok/tiktok-api.hpp"
#include "../twitch/twitch.hpp"
#include "../kick/kick.hpp"
#include "oauth-connect.hpp"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QLineEdit>
#include <QComboBox>
#include <QCheckBox>
#include <QStackedWidget>
#include <QLabel>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QMessageBox>
#include <QApplication>
#include <QPointer>
#include <QMetaObject>
#include <QDesktopServices>
#include <QUrl>
#include <QTcpServer>
#include <QTcpSocket>
#include <QHostAddress>

#include <thread>

namespace ms {

ChannelDialog::ChannelDialog(Channel channel, bool vertical_available,
			     QWidget *parent)
	: QDialog(parent), channel_(std::move(channel)),
	  vertical_available_(vertical_available)
{
	setWindowTitle(channel_.id.empty() ? T("Dlg.AddTitle") : T("Dlg.EditTitle"));
	setMinimumWidth(420);

	auto *root = new QVBoxLayout(this);
	auto *form = new QFormLayout();
	root->addLayout(form);

	// Platform.
	platform_ = new QComboBox(this);
	int sel = 0, i = 0;
	for (const auto &p : platform_presets()) {
		platform_->addItem(QString::fromStdString(p.name),
				   QString::fromStdString(p.id));
		if (p.id == channel_.platform)
			sel = i;
		i++;
	}
	platform_->setCurrentIndex(sel);
	form->addRow(T("Dlg.Platform"), platform_);

	// Name.
	name_ = new QLineEdit(QString::fromStdString(channel_.name), this);
	name_->setPlaceholderText(T("Dlg.NamePlaceholder"));
	form->addRow(T("Dlg.Name"), name_);

	// Canvas.
	canvas_ = new QComboBox(this);
	canvas_->addItem(T("Dlg.CanvasH"), 0);
	canvas_->addItem(vertical_available_ ? T("Dlg.CanvasVOk")
					     : T("Dlg.CanvasVNo"),
			 1);
	canvas_->setCurrentIndex(channel_.canvas == Canvas::Vertical ? 1 : 0);
	canvas_->setToolTip(T("Dlg.CanvasHelp"));
	// Vertical stays selectable even without Aitum; we warn on accept.
	auto *canvasLbl = new QLabel(T("Dlg.Canvas") + "  ⓘ", this);
	canvasLbl->setToolTip(T("Dlg.CanvasHelp"));
	form->addRow(canvasLbl, canvas_);

	// Mode: own encoder (manual), reuse OBS's output (relay), or TikTok
	// Studio. Studio is only meaningful for TikTok.
	mode_ = new QComboBox(this);
	mode_->addItem(T("Dlg.ModeManual"), 0);
	mode_->addItem(T("Dlg.ModeRelay"), 1);
	mode_->addItem(T("Dlg.ModeStudio"), 2);
	mode_->setCurrentIndex(channel_.mode == Mode::TikTokStudio ? 2
			       : channel_.mode == Mode::Relay    ? 1
								 : 0);
	mode_->setToolTip(T("Dlg.ModeHelp"));
	auto *modeLbl = new QLabel(T("Dlg.Mode") + "  ⓘ", this);
	modeLbl->setToolTip(T("Dlg.ModeHelp"));
	form->addRow(modeLbl, mode_);

	// Stacked settings: manual vs tiktok.
	modeStack_ = new QStackedWidget(this);

	// --- Manual page ---
	auto *manualPage = new QWidget(this);
	auto *manualForm = new QFormLayout(manualPage);
	server_ = new QLineEdit(QString::fromStdString(channel_.server), manualPage);
	server_->setPlaceholderText("rtmp://...");
	key_ = new QLineEdit(QString::fromStdString(channel_.key), manualPage);
	key_->setEchoMode(QLineEdit::Password);
	key_->setPlaceholderText(T("Dlg.KeyPlaceholder"));
	manualForm->addRow(T("Dlg.Server"), server_);
	manualForm->addRow(T("Dlg.Key"), key_);
	relayHint_ = new QLabel(T("Dlg.RelayHint"), manualPage);
	relayHint_->setWordWrap(true);
	relayHint_->setStyleSheet("color: palette(mid); margin-top:6px;");
	relayHint_->hide();
	manualForm->addRow(relayHint_);

	// --- Twitch stream data (title + category); shown only for Twitch. ---
	twitchBox_ = new QGroupBox(T("Dlg.TwitchData"), manualPage);
	auto *twForm = new QFormLayout(twitchBox_);
	twitchStatus_ = new QLabel(twitchBox_);
	twitchStatus_->setWordWrap(true);
	twitchStatus_->setOpenExternalLinks(true);
	twitchConnectBtn_ = new QPushButton(twitchBox_);
	twitchConnectBtn_->setToolTip(T("Dlg.TwitchHelp"));
	twForm->addRow(twitchStatus_);
	twForm->addRow(twitchConnectBtn_);
	twitchTitle_ = new QLineEdit(QString::fromStdString(channel_.title),
				     twitchBox_);
	twitchTitle_->setPlaceholderText(T("Dlg.TwitchTitlePlaceholder"));
	twitchCategory_ = new QLineEdit(
		QString::fromStdString(channel_.twitch_category), twitchBox_);
	twitchCategory_->setPlaceholderText(T("Dlg.TwitchCategoryPlaceholder"));
	twForm->addRow(T("Dlg.TwitchTitle"), twitchTitle_);
	twForm->addRow(T("Dlg.TwitchCategory"), twitchCategory_);
	twitchBox_->hide();
	manualForm->addRow(twitchBox_);
	connect(twitchConnectBtn_, &QPushButton::clicked, this,
		&ChannelDialog::onConnectTwitch);

	// --- Kick connection; shown only for Kick. Title/category live in the
	//     go-live window. Credentials come from the local kick-app.json. ---
	kickBox_ = new QGroupBox(T("Dlg.KickData"), manualPage);
	auto *kickForm = new QFormLayout(kickBox_);
	kickStatus_ = new QLabel(kickBox_);
	kickStatus_->setWordWrap(true);
	kickConnectBtn_ = new QPushButton(kickBox_);
	kickConnectBtn_->setToolTip(T("Dlg.KickHelp"));
	kickForm->addRow(kickStatus_);
	kickForm->addRow(kickConnectBtn_);
	kickBox_->hide();
	manualForm->addRow(kickBox_);
	connect(kickConnectBtn_, &QPushButton::clicked, this,
		&ChannelDialog::onConnectKick);

	modeStack_->addWidget(manualPage);

	// --- TikTok page ---
	auto *ttPage = new QWidget(this);
	auto *ttLayout = new QVBoxLayout(ttPage);
	tiktokStatus_ = new QLabel(ttPage);
	tiktokStatus_->setWordWrap(true);
	ttLayout->addWidget(tiktokStatus_);

	// Primary path: reuse the session from the browser the user is already
	// logged into. Works identically on Wayland and X11.
	tiktokLoginBtn_ = new QPushButton(T("Dlg.ConnectBrowser"), ttPage);
	ttLayout->addWidget(tiktokLoginBtn_);
	connect(tiktokLoginBtn_, &QPushButton::clicked, this,
		&ChannelDialog::onConnectTikTok);

	// Topic (hashtag) picker — set the LIVE topic sent when the room is made.
	auto *topicRow = new QHBoxLayout();
	topicRow->addWidget(new QLabel(T("Dlg.Topic"), ttPage));
	topic_ = new QComboBox(ttPage);
	topic_->addItem(T("Dlg.TopicNone"), QString());
	if (!channel_.hashtag_id.empty() && channel_.hashtag_id != "0") {
		QString nm = channel_.hashtag_name.empty()
				     ? QString::fromStdString(channel_.hashtag_id)
				     : QString::fromStdString(channel_.hashtag_name);
		topic_->addItem(nm, QString::fromStdString(channel_.hashtag_id));
		topic_->setCurrentIndex(1);
	}
	loadTopicsBtn_ = new QPushButton(T("Dlg.LoadTopics"), ttPage);
	topicRow->addWidget(topic_, 1);
	topicRow->addWidget(loadTopicsBtn_);
	ttLayout->addLayout(topicRow);
	connect(loadTopicsBtn_, &QPushButton::clicked, this,
		&ChannelDialog::onLoadTopics);

	// Fallback: paste the session (always available).
	auto *orLabel = new QLabel(T("Dlg.OrPaste"), ttPage);
	orLabel->setAlignment(Qt::AlignCenter);
	orLabel->setStyleSheet("color: palette(mid); margin-top:6px;");
	auto *help = new QLabel(T("Dlg.PasteHelp"), ttPage);
	help->setWordWrap(true);
	help->setStyleSheet("color: palette(mid);");
	tiktokCookie_ = new QLineEdit(ttPage);
	tiktokCookie_->setPlaceholderText(T("Dlg.CookiePlaceholder"));
	tiktokCookie_->setEchoMode(QLineEdit::Password);
	auto *pasteBtn = new QPushButton(T("Dlg.SavePasted"), ttPage);
	ttLayout->addWidget(orLabel);
	ttLayout->addWidget(help);
	ttLayout->addWidget(tiktokCookie_);
	ttLayout->addWidget(pasteBtn);

	ttLayout->addStretch();
	modeStack_->addWidget(ttPage);

	root->addWidget(modeStack_);

	connect(pasteBtn, &QPushButton::clicked, this,
		&ChannelDialog::onSavePastedTikTok);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok |
						     QDialogButtonBox::Cancel,
					     this);
	connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);

	connect(platform_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, &ChannelDialog::onPlatformChanged);
	connect(mode_, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, &ChannelDialog::onModeChanged);

	onPlatformChanged(platform_->currentIndex());
	onModeChanged();
}

ChannelDialog::~ChannelDialog()
{
	// Stop any in-flight Twitch device-code poll running on a worker thread.
	if (twitchCancel_)
		*twitchCancel_ = true;
	if (kickServer_)
		kickServer_->close();
}

void ChannelDialog::applyServerForPlatform()
{
	std::string id = platform_->currentData().toString().toStdString();
	const PlatformPreset *p = find_preset(id);
	if (p && !p->server.empty() && server_->text().isEmpty())
		server_->setText(QString::fromStdString(p->server));
	if (name_->text().isEmpty() && p)
		name_->setText(QString::fromStdString(p->name));
}

void ChannelDialog::onPlatformChanged(int)
{
	std::string id = platform_->currentData().toString().toStdString();
	const PlatformPreset *p = find_preset(id);
	bool isTikTok = (id == "tiktok");

	// TikTok Studio mode (index 2) only offered for TikTok; Manual and Relay
	// apply to every platform.
	if (!isTikTok && mode_->currentIndex() == 2)
		mode_->setCurrentIndex(0);
	mode_->setItemData(2, isTikTok ? QVariant() : QVariant(0),
			   Qt::UserRole - 1); // disable Studio row when not TikTok

	applyServerForPlatform();
	onModeChanged();

	if (twitchBox_) {
		bool tw = (id == "twitch");
		twitchBox_->setVisible(tw);
		if (tw)
			refreshTwitchStatus();
	}
	if (kickBox_) {
		bool kk = (id == "kick");
		kickBox_->setVisible(kk);
		if (kk)
			refreshKickStatus();
	}
}

void ChannelDialog::onModeChanged()
{
	int idx = mode_->currentIndex();
	bool studio = idx == 2;
	bool relay = idx == 1;
	modeStack_->setCurrentIndex(studio ? 1 : 0);
	if (relayHint_)
		relayHint_->setVisible(relay);
	if (studio) {
		refreshTikTokConnection();
		// Pull the topic list automatically the first time the TikTok
		// page is shown (if a session is already connected).
		if (!topicsAutoLoaded_) {
			topicsAutoLoaded_ = true;
			fetchTopics(false);
		}
	}
}

// Paint the connect button and status label to clearly show whether this
// channel already has a working TikTok session.
void ChannelDialog::refreshTikTokConnection()
{
	if (!tiktokLoginBtn_)
		return;

	bool connected = false;
	if (!channel_.id.empty()) {
		tiktok::Session s(channel_.id);
		connected = s.has_session();
	}

	if (connected) {
		tiktokLoginBtn_->setText(T("Dlg.Reconnect"));
		tiktokLoginBtn_->setStyleSheet(
			"QPushButton{background:#1db954;color:white;"
			"font-weight:bold;padding:8px;border-radius:4px;}"
			"QPushButton:hover{background:#25c763;}");
		tiktokStatus_->setText(T("Dlg.StatusConnected"));
		tiktokStatus_->setStyleSheet("color:#1db954;font-weight:bold;");
	} else {
		tiktokLoginBtn_->setText(T("Dlg.ConnectBrowser"));
		tiktokLoginBtn_->setStyleSheet(
			"QPushButton{background:#fe2c55;color:white;"
			"font-weight:bold;padding:8px;border-radius:4px;}"
			"QPushButton:hover{background:#ff3d64;}");
		tiktokStatus_->setText(channel_.id.empty()
					       ? T("Dlg.StatusConnectPrompt")
					       : T("Dlg.StatusNoSession"));
		tiktokStatus_->setStyleSheet("");
	}
}

void ChannelDialog::onConnectTikTok()
{
	if (channel_.id.empty())
		channel_.id = new_uuid();

	// Handshake: read the TikTok session from the browser the user is
	// already logged into (Firefox plaintext, or decryptable Chromium).
	std::string browser, err;
	auto cookies = tiktok::import_browser_session(browser, err);
	if (!cookies.empty()) {
		// Build a Cookie header from the imported cookies and store it.
		std::string header;
		for (const auto &c : cookies) {
			if (!header.empty())
				header += "; ";
			header += c.name + "=" + c.value;
		}
		tiktok::Session s(channel_.id);
		s.set_from_string(header);
		if (s.has_session()) {
			refreshTikTokConnection();
			tiktokStatus_->setText(
				T("Dlg.StatusConnectedFrom")
					.arg(QString::fromStdString(browser)));
			QMessageBox::information(
				this, T("Dlg.ConnectedTitle"),
				T("Dlg.ConnectedMsg")
					.arg(QString::fromStdString(browser)));
			// Now that we have a session, fill the topic list.
			fetchTopics(false);
			return;
		}
	}

	// No session found: open the login page and tell the user to come back.
	tiktok::open_tiktok_login();
	QMessageBox::information(this, T("Dlg.ConnectTikTokTitle"),
				T("Dlg.OpenedLoginMsg"));
	tiktokStatus_->setText(err.empty() ? T("Dlg.SignInAndRetry")
					   : QString::fromStdString(err));
}

void ChannelDialog::onLoadTopics()
{
	fetchTopics(true);
}

void ChannelDialog::fetchTopics(bool userInitiated)
{
	if (channel_.id.empty() || !tiktok::Session(channel_.id).has_session()) {
		// Auto-load stays silent; only a button press explains the problem.
		if (userInitiated)
			QMessageBox::information(this, "TikTok",
						T("Dlg.TopicConnectFirst"));
		return;
	}
	loadTopicsBtn_->setEnabled(false);
	loadTopicsBtn_->setText(T("Dlg.TopicLoading"));

	auto cookies = tiktok::Session(channel_.id).cookies();
	QPointer<ChannelDialog> self(this);
	std::thread([self, cookies]() {
		std::string err;
		auto topics = tiktok::fetch_topics(cookies, err);
		QString qerr = QString::fromStdString(err);
		// Marshal back to the GUI thread; qApp outlives the dialog, and we
		// null-check the dialog before touching it.
		QMetaObject::invokeMethod(
			qApp,
			[self, topics, qerr]() {
				if (self)
					self->setTopics(topics, qerr);
			},
			Qt::QueuedConnection);
	}).detach();
}

void ChannelDialog::setTopics(
	const std::vector<std::pair<std::string, std::string>> &topics,
	const QString &err)
{
	loadTopicsBtn_->setEnabled(true);
	loadTopicsBtn_->setText(T("Dlg.LoadTopics"));
	if (topics.empty()) {
		QMessageBox::warning(this, "TikTok",
				     err.isEmpty() ? T("Dlg.TopicNone") : err);
		return;
	}
	QString keep = topic_->currentData().toString();
	if (keep.isEmpty())
		keep = QString::fromStdString(channel_.hashtag_id);

	topic_->clear();
	topic_->addItem(T("Dlg.TopicNone"), QString());
	for (const auto &t : topics)
		topic_->addItem(QString::fromStdString(t.second),
				QString::fromStdString(t.first));
	int idx = topic_->findData(keep);
	topic_->setCurrentIndex(idx >= 0 ? idx : 0);
}

void ChannelDialog::refreshTwitchStatus()
{
	if (!twitchConnectBtn_)
		return;
	bool conn = !channel_.id.empty() &&
		    twitch::Account(channel_.id).connected();
	if (conn) {
		QString who = QString::fromStdString(
			twitch::Account(channel_.id).login());
		twitchStatus_->setText(T("Dlg.TwitchConnected").arg(who));
		twitchStatus_->setStyleSheet("color:#1db954;font-weight:bold;");
		twitchConnectBtn_->setText(T("Dlg.TwitchReconnect"));
	} else {
		twitchStatus_->setText(T("Dlg.TwitchNotConnected"));
		twitchStatus_->setStyleSheet("");
		twitchConnectBtn_->setText(T("Dlg.TwitchConnect"));
	}
}

void ChannelDialog::onConnectTwitch()
{
	if (channel_.id.empty())
		channel_.id = new_uuid();

	twitchConnectBtn_->setEnabled(false);
	twitchStatus_->setStyleSheet("");
	twitchStatus_->setText(T("Dlg.TwitchStarting"));

	if (!twitchCancel_)
		twitchCancel_ = std::make_shared<std::atomic<bool>>(false);
	*twitchCancel_ = false;

	std::string cid = channel_.id;
	auto cancel = twitchCancel_;
	QPointer<ChannelDialog> self(this);

	std::thread([self, cid, cancel]() {
		twitch::Account acc(cid);
		twitch::DeviceCode dc = acc.begin_device();

		if (dc.user_code.empty()) {
			QString e = QString::fromStdString(
				dc.error.empty() ? "No se pudo iniciar el login"
						 : dc.error);
			QMetaObject::invokeMethod(
				qApp,
				[self, e]() {
					if (!self)
						return;
					self->twitchConnectBtn_->setEnabled(true);
					self->twitchStatus_->setText(e);
				},
				Qt::QueuedConnection);
			return;
		}

		// Open the activation page and show the code.
		QString uri = QString::fromStdString(dc.verification_uri);
		QString code = QString::fromStdString(dc.user_code);
		QMetaObject::invokeMethod(
			qApp,
			[self, uri, code]() {
				if (!self)
					return;
				if (!uri.isEmpty())
					QDesktopServices::openUrl(QUrl(uri));
				self->twitchStatus_->setText(
					T("Dlg.TwitchEnterCode")
						.arg(code)
						.arg(uri));
			},
			Qt::QueuedConnection);

		std::string err;
		bool ok = acc.poll_device(
			dc, [cancel]() { return cancel && cancel->load(); }, err);
		QString qerr = QString::fromStdString(err);
		QMetaObject::invokeMethod(
			qApp,
			[self, ok, qerr]() {
				if (!self)
					return;
				self->twitchConnectBtn_->setEnabled(true);
				if (ok)
					self->refreshTwitchStatus();
				else if (qerr != "cancelado")
					self->twitchStatus_->setText(qerr);
			},
			Qt::QueuedConnection);
	}).detach();
}

void ChannelDialog::refreshKickStatus()
{
	if (!kickConnectBtn_)
		return;
	bool conn = !channel_.id.empty() && kick::Account(channel_.id).connected();
	if (conn) {
		QString who = QString::fromStdString(
			kick::Account(channel_.id).login());
		kickStatus_->setText(who.isEmpty()
					     ? T("Dlg.KickConnectedPlain")
					     : T("Dlg.KickConnected").arg(who));
		kickStatus_->setStyleSheet("color:#53fc18;font-weight:bold;");
		kickConnectBtn_->setText(T("Dlg.KickReconnect"));
	} else {
		kickStatus_->setText(T("Dlg.KickNotConnected"));
		kickStatus_->setStyleSheet("");
		kickConnectBtn_->setText(T("Dlg.KickConnect"));
	}
}

void ChannelDialog::onConnectKick()
{
	if (channel_.id.empty())
		channel_.id = new_uuid();

	// Ask for the Kick credentials (client_id/secret) if they're not set.
	if (!kick::load_app_creds().ok) {
		if (!edit_kick_credentials(this))
			return;
	}

	kick::AuthStart start = kick::begin_auth();
	if (!start.error.empty()) {
		QMessageBox::warning(this, "Kick",
				     QString::fromStdString(start.error));
		return;
	}

	// Loopback server that catches the OAuth redirect on localhost:3474.
	if (kickServer_) {
		kickServer_->close();
		kickServer_->deleteLater();
		kickServer_ = nullptr;
	}
	kickServer_ = new QTcpServer(this);
	if (!kickServer_->listen(QHostAddress::LocalHost, 3474)) {
		QMessageBox::warning(this, "Kick", T("Dlg.KickPortBusy"));
		kickServer_->deleteLater();
		kickServer_ = nullptr;
		return;
	}
	kickVerifier_ = start.verifier;
	kickState_ = start.state;

	kickConnectBtn_->setEnabled(false);
	kickStatus_->setStyleSheet("");
	kickStatus_->setText(T("Dlg.KickWaiting"));

	connect(kickServer_, &QTcpServer::newConnection, this, [this]() {
		QTcpSocket *sock = kickServer_->nextPendingConnection();
		if (!sock)
			return;
		connect(sock, &QTcpSocket::readyRead, this, [this, sock]() {
			QByteArray req = sock->readAll();
			// First line: "GET /callback?code=..&state=.. HTTP/1.1"
			QString line = QString::fromUtf8(req).section("\r\n", 0, 0);
			QString path = line.section(' ', 1, 1);
			QString code, state;
			int q = path.indexOf('?');
			if (q >= 0) {
				const QStringList parts =
					path.mid(q + 1).split('&');
				for (const QString &p : parts) {
					if (p.startsWith("code="))
						code = QUrl::fromPercentEncoding(
							p.mid(5).toUtf8());
					else if (p.startsWith("state="))
						state = QUrl::fromPercentEncoding(
							p.mid(6).toUtf8());
				}
			}
			QByteArray page =
				"<html><body style='font-family:sans-serif;"
				"text-align:center;padding-top:40px'>"
				"<h2>Kick conectado</h2>"
				"<p>Ya puedes volver a OBS.</p></body></html>";
			QByteArray resp =
				"HTTP/1.1 200 OK\r\nContent-Type: text/html; "
				"charset=utf-8\r\nContent-Length: " +
				QByteArray::number(page.size()) +
				"\r\nConnection: close\r\n\r\n" + page;
			sock->write(resp);
			sock->flush();
			sock->disconnectFromHost();

			if (kickServer_) {
				kickServer_->close();
				kickServer_->deleteLater();
				kickServer_ = nullptr;
			}

			if (code.isEmpty() ||
			    state.toStdString() != kickState_) {
				kickConnectBtn_->setEnabled(true);
				kickStatus_->setText(T("Dlg.KickAuthFailed"));
				return;
			}

			// Exchange the code off the GUI thread.
			kickStatus_->setText(T("Dlg.KickExchanging"));
			std::string cid = channel_.id;
			std::string codeStr = code.toStdString();
			std::string verifier = kickVerifier_;
			QPointer<ChannelDialog> self(this);
			std::thread([self, cid, codeStr, verifier]() {
				kick::Account acc(cid);
				std::string err;
				bool ok = acc.exchange_code(codeStr, verifier, err);
				QString qerr = QString::fromStdString(err);
				QMetaObject::invokeMethod(
					qApp,
					[self, ok, qerr]() {
						if (!self)
							return;
						self->kickConnectBtn_->setEnabled(
							true);
						if (ok)
							self->refreshKickStatus();
						else
							self->kickStatus_->setText(
								qerr);
					},
					Qt::QueuedConnection);
			}).detach();
		});
	});

	QDesktopServices::openUrl(QUrl(QString::fromStdString(start.authorize_url)));
}

void ChannelDialog::onSavePastedTikTok()
{
	if (channel_.id.empty())
		channel_.id = new_uuid();
	std::string raw = tiktokCookie_->text().toStdString();
	if (raw.empty()) {
		QMessageBox::warning(this, "TikTok", T("Dlg.PasteSessionWarn"));
		return;
	}
	tiktok::Session s(channel_.id);
	auto cookies = s.set_from_string(raw);
	if (!s.has_session()) {
		QMessageBox::warning(this, "TikTok", T("Dlg.NoValidSession"));
		return;
	}
	tiktokCookie_->clear();
	refreshTikTokConnection();
}

void ChannelDialog::accept()
{
	channel_.platform = platform_->currentData().toString().toStdString();
	channel_.name = name_->text().toStdString();
	if (channel_.name.empty())
		channel_.name = channel_.platform;
	channel_.canvas =
		canvas_->currentData().toInt() == 1 ? Canvas::Vertical : Canvas::Horizontal;
	{
		int mi = mode_->currentIndex();
		channel_.mode = mi == 2 ? Mode::TikTokStudio
				: mi == 1 ? Mode::Relay
					  : Mode::Manual;
	}

	if (topic_) {
		channel_.hashtag_id =
			topic_->currentData().toString().toStdString();
		channel_.hashtag_name = channel_.hashtag_id.empty()
						? std::string()
						: topic_->currentText().toStdString();
	}

	if (twitchBox_ && channel_.platform == "twitch") {
		// For Twitch, the dialog owns the title (reuses channel_.title)
		// and the category, pushed to Helix at go-live.
		channel_.title = twitchTitle_->text().toStdString();
		channel_.twitch_category = twitchCategory_->text().toStdString();
	}

	if (channel_.canvas == Canvas::Vertical && !vertical_available_) {
		if (QMessageBox::question(this, T("Dlg.VerticalCanvasTitle"),
					  T("Dlg.VerticalCanvasWarn")) !=
		    QMessageBox::Yes)
			return;
	}

	if (channel_.mode != Mode::TikTokStudio) {
		// Manual and Relay both need a destination server + key.
		channel_.server = server_->text().toStdString();
		channel_.key = key_->text().toStdString();
		if (channel_.server.empty()) {
			QMessageBox::warning(this, T("Dlg.MissingServerTitle"),
					     T("Dlg.MissingServerMsg"));
			return;
		}
	} else {
		// TikTok Studio: server/key are obtained at go-live time.
		channel_.server.clear();
		channel_.key.clear();
		if (channel_.id.empty())
			channel_.id = new_uuid();
		tiktok::Session s(channel_.id);
		if (!s.has_session()) {
			if (QMessageBox::question(
				    this, T("Dlg.NoTikTokSessionTitle"),
				    T("Dlg.NoTikTokSessionMsg")) !=
			    QMessageBox::Yes)
				return;
		}
	}

	if (channel_.id.empty())
		channel_.id = new_uuid();
	QDialog::accept();
}

} // namespace ms
