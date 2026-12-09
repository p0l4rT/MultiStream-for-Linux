#include "golive-dialog.hpp"
#include "../profile-encoder.hpp"
#include "../i18n.hpp"
#include "../tiktok/tiktok-session.hpp"
#include "../tiktok/tiktok-api.hpp"
#include "../twitch/twitch.hpp"
#include "../kick/kick.hpp"
#include "../stream-engine.hpp"
#include "oauth-connect.hpp"

#include <QVBoxLayout>
#include <QFormLayout>
#include <QTabWidget>
#include <QLineEdit>
#include <QComboBox>
#include <QLabel>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QApplication>
#include <QPointer>
#include <QMetaObject>

#include <thread>

namespace ms {

GoLiveDialog::GoLiveDialog(MultiStreamConfig *cfg, bool vertical_available,
			   QWidget *parent)
	: QDialog(parent), cfg_(cfg), vertical_available_(vertical_available)
{
	setWindowTitle(T("GoLive.Title"));
	setMinimumWidth(460);
	cancel_ = std::make_shared<std::atomic<bool>>(false);

	auto *root = new QVBoxLayout(this);

	mainPlatform_ = StreamEngine::obs_main_platform();

	auto *intro = new QLabel(T("GoLive.Intro"), this);
	intro->setWordWrap(true);
	intro->setStyleSheet("color: palette(mid);");
	root->addWidget(intro);

	tabs_ = new QTabWidget(this);
	root->addWidget(tabs_, 1);

	// If OBS's own output streams to a platform the user has NO channel for,
	// give it its own "Principal (OBS)" tab so the title/category can still
	// be set (through that platform's own account, connected right here).
	bool hasMainChannel = false;
	for (const auto &ch : cfg_->channels)
		if (ch.enabled && ch.platform == mainPlatform_) {
			hasMainChannel = true;
			break;
		}
	bool mainTab = !mainPlatform_.empty() && !hasMainChannel;
	if (mainTab)
		buildMainTab(mainPlatform_);

	bool anyEnabled = mainTab;
	for (const auto &ch : cfg_->channels) {
		if (!ch.enabled)
			continue;
		anyEnabled = true;
		buildTab(ch);
	}
	if (!anyEnabled) {
		auto *empty = new QLabel(T("GoLive.NoChannels"), this);
		tabs_->addTab(empty, "—");
	}

	// Kick off TikTok topic fetches once the tabs exist.
	for (const auto &t : chTabs_) {
		if (t.mode == Mode::TikTokStudio)
			loadTopicsFor(t.id);
	}

	uploadLabel_ = new QLabel(this);
	int kbps = estimate_upload_kbps();
	uploadLabel_->setText(
		T("GoLive.UploadEstimate").arg(kbps / 1000.0, 0, 'f', 1));
	uploadLabel_->setWordWrap(true);
	root->addWidget(uploadLabel_);

	auto *buttons = new QDialogButtonBox(this);
	auto *go = buttons->addButton(T("GoLive.Stream"),
				      QDialogButtonBox::AcceptRole);
	buttons->addButton(QDialogButtonBox::Cancel);
	go->setDefault(true);
	go->setEnabled(anyEnabled);
	connect(buttons, &QDialogButtonBox::accepted, this,
		&GoLiveDialog::onAccept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);
}

GoLiveDialog::~GoLiveDialog()
{
	if (cancel_)
		*cancel_ = true;
}

void GoLiveDialog::buildTab(const Channel &ch)
{
	auto *page = new QWidget(tabs_);
	auto *form = new QFormLayout(page);

	ChannelTab t;
	t.id = ch.id;
	t.platform = ch.platform;
	t.mode = ch.mode;

	QString canvasTxt = ch.canvas == Canvas::Vertical ? "Vertical"
							   : "Horizontal";
	if (ch.canvas == Canvas::Vertical && !vertical_available_) {
		auto *warn = new QLabel(T("GoLive.VerticalUnavailable"), page);
		warn->setStyleSheet("color:#d9534f;");
		warn->setWordWrap(true);
		form->addRow(warn);
	}

	const bool twitch = (ch.platform == "twitch");
	const bool kick = (ch.platform == "kick");
	const bool tiktok = (ch.mode == Mode::TikTokStudio);
	const bool principal =
		!mainPlatform_.empty() && ch.platform == mainPlatform_;

	if (principal) {
		auto *pnote = new QLabel(T("GoLive.PrincipalNote"), page);
		pnote->setWordWrap(true);
		pnote->setStyleSheet("color:#5cb85c;");
		form->addRow(pnote);
	}

	auto helpLabel = [page](const QString &text, const QString &tip) {
		auto *l = new QLabel(text + "  ⓘ", page);
		l->setToolTip(tip);
		return l;
	};

	if (twitch || kick || tiktok) {
		t.title = new QLineEdit(QString::fromStdString(ch.title), page);
		t.title->setPlaceholderText(T("GoLive.TitlePlaceholder"));
		t.title->setToolTip(T("GoLive.TitleHelp"));
		form->addRow(helpLabel(T("GoLive.TitleField"),
				       T("GoLive.TitleHelp")),
			     t.title);
	}

	if (twitch || kick) {
		std::string cat = twitch ? ch.twitch_category : ch.kick_category;
		t.category = new QLineEdit(QString::fromStdString(cat), page);
		t.category->setPlaceholderText(T("GoLive.CategoryPlaceholder"));
		t.category->setToolTip(T("GoLive.CategoryHelp"));
		form->addRow(helpLabel(T("GoLive.CategoryField"),
				       T("GoLive.CategoryHelp")),
			     t.category);
	}

	if (tiktok) {
		t.topic = new QComboBox(page);
		t.topic->addItem(T("GoLive.TopicNone"), QString());
		if (!ch.hashtag_id.empty() && ch.hashtag_id != "0") {
			QString nm = ch.hashtag_name.empty()
					     ? QString::fromStdString(ch.hashtag_id)
					     : QString::fromStdString(
						       ch.hashtag_name);
			t.topic->addItem(nm,
					 QString::fromStdString(ch.hashtag_id));
			t.topic->setCurrentIndex(1);
		}
		t.topic->setToolTip(T("GoLive.TopicHelp"));
		form->addRow(helpLabel(T("GoLive.TopicField"),
				       T("GoLive.TopicHelp")),
			     t.topic);
	}

	// Connection hints for the platforms that push via an account.
	if (twitch && !twitch::Account(ch.id).connected()) {
		auto *hint = new QLabel(T("GoLive.TwitchConnectHint"), page);
		hint->setWordWrap(true);
		hint->setStyleSheet("color:#d9534f;");
		form->addRow(hint);
	}
	if (kick && !kick::Account(ch.id).connected()) {
		auto *hint = new QLabel(T("GoLive.KickConnectHint"), page);
		hint->setWordWrap(true);
		hint->setStyleSheet("color:#d9534f;");
		form->addRow(hint);
	}
	if (ch.mode == Mode::Relay && !principal) {
		auto *note = new QLabel(T("GoLive.RelayNote"), page);
		note->setWordWrap(true);
		note->setStyleSheet("color: palette(mid);");
		form->addRow(note);
	}
	if (!twitch && !kick && !tiktok) {
		auto *note = new QLabel(T("GoLive.NoEditableData"), page);
		note->setWordWrap(true);
		note->setStyleSheet("color: palette(mid);");
		form->addRow(note);
	}

	QString tabName = principal
				  ? QString("★ %1").arg(
					    QString::fromStdString(ch.name))
				  : QString("%1  (%2)")
					    .arg(QString::fromStdString(ch.name))
					    .arg(canvasTxt);
	int idx = tabs_->addTab(page, tabName);
	if (principal)
		tabs_->setTabToolTip(idx, T("GoLive.PrincipalNote"));
	chTabs_.push_back(t);
}

void GoLiveDialog::buildMainTab(const std::string &platform)
{
	auto *page = new QWidget(tabs_);
	auto *form = new QFormLayout(page);
	QString p = QString::fromStdString(platform);

	auto *head = new QLabel(T("GoLive.MainTabHead").arg(p), page);
	head->setWordWrap(true);
	head->setStyleSheet("color:#5cb85c;font-weight:bold;");
	form->addRow(head);

	const bool apiAvail = (platform == "twitch" || platform == "kick");
	if (!apiAvail) {
		// YouTube (no API yet) or unknown: just explain.
		auto *note = new QLabel(T("GoLive.MainTabNoApi").arg(p), page);
		note->setWordWrap(true);
		note->setStyleSheet("color: palette(mid);");
		form->addRow(note);
		tabs_->addTab(page, "★ " + p);
		return;
	}

	ChannelTab t;
	t.mainSynthetic = true;
	t.platform = platform;
	t.id = "main_" + platform; // synthetic account id, not a channel

	t.title = new QLineEdit(QString::fromStdString(cfg_->main_title), page);
	t.title->setPlaceholderText(T("GoLive.TitlePlaceholder"));
	t.title->setToolTip(T("GoLive.TitleHelp"));
	auto *titleLbl = new QLabel(T("GoLive.TitleField") + "  ⓘ", page);
	titleLbl->setToolTip(T("GoLive.TitleHelp"));
	form->addRow(titleLbl, t.title);

	t.category =
		new QLineEdit(QString::fromStdString(cfg_->main_category), page);
	t.category->setPlaceholderText(T("GoLive.CategoryPlaceholder"));
	t.category->setToolTip(T("GoLive.CategoryHelp"));
	auto *catLbl = new QLabel(T("GoLive.CategoryField") + "  ⓘ", page);
	catLbl->setToolTip(T("GoLive.CategoryHelp"));
	form->addRow(catLbl, t.category);

	t.status = new QLabel(page);
	t.status->setWordWrap(true);
	t.connectBtn = new QPushButton(page);
	form->addRow(t.status);
	form->addRow(t.connectBtn);

	std::string acc = t.id;
	connect(t.connectBtn, &QPushButton::clicked, this,
		[this, acc]() { onConnectMain(acc); });

	tabs_->addTab(page, "★ " + p);
	chTabs_.push_back(t);
	refreshMainStatus(acc);
}

void GoLiveDialog::refreshMainStatus(const std::string &accountId)
{
	ChannelTab *t = nullptr;
	for (auto &c : chTabs_)
		if (c.mainSynthetic && c.id == accountId)
			t = &c;
	if (!t || !t->connectBtn)
		return;

	bool conn = (t->platform == "twitch")
			    ? twitch::Account(accountId).connected()
			    : kick::Account(accountId).connected();
	if (conn) {
		t->status->setText(T("GoLive.MainConnected"));
		t->status->setStyleSheet("color:#5cb85c;font-weight:bold;");
		t->connectBtn->setText(T("Dlg.TwitchReconnect"));
	} else {
		t->status->setText(T("GoLive.MainConnectHint"));
		t->status->setStyleSheet("color:#d9534f;");
		t->connectBtn->setText(T("GoLive.MainConnect").arg(
			QString::fromStdString(t->platform)));
	}
}

void GoLiveDialog::onConnectMain(const std::string &accountId)
{
	ChannelTab *t = nullptr;
	for (auto &c : chTabs_)
		if (c.mainSynthetic && c.id == accountId)
			t = &c;
	if (!t)
		return;

	QLabel *status = t->status;
	QPushButton *btn = t->connectBtn;
	std::string plat = t->platform;
	btn->setEnabled(false);

	auto progress = [status](QString m) { status->setText(m); };
	auto done = [this, btn, status, accountId](bool ok, QString err) {
		btn->setEnabled(true);
		if (ok)
			refreshMainStatus(accountId);
		else if (err != "cancelado")
			status->setText(err);
	};

	if (plat == "twitch") {
		connect_twitch(this, accountId, progress, done);
	} else {
		// Kick needs local credentials; prompt for them if missing.
		if (!kick::load_app_creds().ok) {
			if (!edit_kick_credentials(this)) {
				btn->setEnabled(true);
				refreshMainStatus(accountId);
				return;
			}
		}
		connect_kick(this, accountId, progress, done);
	}
}

void GoLiveDialog::loadTopicsFor(const std::string &id)
{
	if (id.empty() || !tiktok::Session(id).has_session())
		return;
	auto cookies = tiktok::Session(id).cookies();
	auto cancel = cancel_;
	QPointer<GoLiveDialog> self(this);
	std::thread([self, id, cookies, cancel]() {
		std::string err;
		auto topics = tiktok::fetch_topics(cookies, err);
		QMetaObject::invokeMethod(
			qApp,
			[self, id, topics, cancel]() {
				if (!self || (cancel && cancel->load()))
					return;
				self->setTopicsFor(id, topics);
			},
			Qt::QueuedConnection);
	}).detach();
}

void GoLiveDialog::setTopicsFor(
	const std::string &id,
	const std::vector<std::pair<std::string, std::string>> &topics)
{
	if (topics.empty())
		return;
	for (auto &t : chTabs_) {
		if (t.id != id || !t.topic)
			continue;
		QString keep = t.topic->currentData().toString();
		t.topic->clear();
		t.topic->addItem(T("GoLive.TopicNone"), QString());
		for (const auto &top : topics)
			t.topic->addItem(QString::fromStdString(top.second),
					 QString::fromStdString(top.first));
		int idx = t.topic->findData(keep);
		t.topic->setCurrentIndex(idx >= 0 ? idx : 0);
		break;
	}
}

void GoLiveDialog::onAccept()
{
	for (const auto &t : chTabs_) {
		if (t.mainSynthetic) {
			// The "Principal (OBS)" tab: store in the global fields,
			// not a channel.
			if (t.title)
				cfg_->main_title = t.title->text().toStdString();
			if (t.category)
				cfg_->main_category =
					t.category->text().toStdString();
			continue;
		}
		Channel *c = cfg_->find(t.id);
		if (!c)
			continue;
		if (t.title)
			c->title = t.title->text().toStdString();
		if (t.category) {
			std::string v = t.category->text().toStdString();
			if (t.platform == "kick")
				c->kick_category = v;
			else
				c->twitch_category = v;
		}
		if (t.topic) {
			c->hashtag_id =
				t.topic->currentData().toString().toStdString();
			c->hashtag_name = c->hashtag_id.empty()
						  ? std::string()
						  : t.topic->currentText()
							    .toStdString();
		}
	}
	cfg_->save();
	accept();
}

int GoLiveDialog::estimate_upload_kbps() const
{
	EncoderSpec spec = build_encoder_spec_from_profile();
	int h = spec.video_bitrate + spec.audio_bitrate;
	obs_data_release(spec.settings);
	obs_data_release(spec.audio_settings);
	int v = cfg_->vertical_bitrate + spec.audio_bitrate;

	int total = 0;
	for (auto &ch : cfg_->channels) {
		if (!ch.enabled)
			continue;
		total += (ch.canvas == Canvas::Vertical) ? v : h;
	}
	return total;
}

} // namespace ms
