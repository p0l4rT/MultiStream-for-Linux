#include "golive-dialog.hpp"
#include "../profile-encoder.hpp"
#include "../i18n.hpp"
#include "../tiktok/tiktok-session.hpp"
#include "../tiktok/tiktok-api.hpp"
#include "../twitch/twitch.hpp"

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

	auto *intro = new QLabel(T("GoLive.Intro"), this);
	intro->setWordWrap(true);
	intro->setStyleSheet("color: palette(mid);");
	root->addWidget(intro);

	tabs_ = new QTabWidget(this);
	root->addWidget(tabs_, 1);

	bool anyEnabled = false;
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

	if (twitch || kick || tiktok) {
		t.title = new QLineEdit(QString::fromStdString(ch.title), page);
		t.title->setPlaceholderText(T("GoLive.TitlePlaceholder"));
		form->addRow(T("GoLive.TitleField"), t.title);
	}

	if (twitch || kick) {
		std::string cat = twitch ? ch.twitch_category : ch.kick_category;
		t.category = new QLineEdit(QString::fromStdString(cat), page);
		t.category->setPlaceholderText(T("GoLive.CategoryPlaceholder"));
		form->addRow(T("GoLive.CategoryField"), t.category);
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
		form->addRow(T("GoLive.TopicField"), t.topic);
	}

	// Connection hints for the platforms that push via an account.
	if (twitch && !twitch::Account(ch.id).connected()) {
		auto *hint = new QLabel(T("GoLive.TwitchConnectHint"), page);
		hint->setWordWrap(true);
		hint->setStyleSheet("color:#d9534f;");
		form->addRow(hint);
	}
	if (kick) {
		auto *hint = new QLabel(T("GoLive.KickSoon"), page);
		hint->setWordWrap(true);
		hint->setStyleSheet("color: palette(mid);");
		form->addRow(hint);
	}
	if (ch.mode == Mode::Relay) {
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

	QString tabName = QString("%1  (%2)")
				  .arg(QString::fromStdString(ch.name))
				  .arg(canvasTxt);
	tabs_->addTab(page, tabName);
	chTabs_.push_back(t);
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
