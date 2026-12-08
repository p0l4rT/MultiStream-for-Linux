#include "channel-dialog.hpp"
#include "../i18n.hpp"
#include "../tiktok/tiktok-session.hpp"
#include "../tiktok/tiktok-login.hpp"
#include "../tiktok/tiktok-browser.hpp"
#include "../tiktok/tiktok-api.hpp"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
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
	// Vertical stays selectable even without Aitum; we warn on accept.
	form->addRow(T("Dlg.Canvas"), canvas_);

	// Mode: own encoder (manual), reuse OBS's output (relay), or TikTok
	// Studio. Studio is only meaningful for TikTok.
	mode_ = new QComboBox(this);
	mode_->addItem(T("Dlg.ModeManual"), 0);
	mode_->addItem(T("Dlg.ModeRelay"), 1);
	mode_->addItem(T("Dlg.ModeStudio"), 2);
	mode_->setCurrentIndex(channel_.mode == Mode::TikTokStudio ? 2
			       : channel_.mode == Mode::Relay    ? 1
								 : 0);
	form->addRow(T("Dlg.Mode"), mode_);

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
