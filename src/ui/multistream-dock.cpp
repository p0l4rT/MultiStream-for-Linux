#include "multistream-dock.hpp"
#include "channel-dialog.hpp"
#include "golive-dialog.hpp"
#include "../vertical.hpp"
#include "../i18n.hpp"
#include "../tiktok/tiktok-session.hpp"
#include "../twitch/twitch.hpp"
#include "../kick/kick.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <util/bmem.h>

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
#include <QStyle>
#include <QScrollArea>
#include <QPixmap>
#include <QPainter>
#include <QIcon>

#include <set>
#include <QFrame>
#include <QMessageBox>
#include <QMetaObject>
#include <QApplication>
#include <QMainWindow>
#include <QDockWidget>
#include <QPointer>
#include <QByteArray>
#include <QTimer>

#include <algorithm>
#include <functional>
#include <cstring>
#include <thread>

namespace ms {

static MultiStreamDock *g_dock = nullptr;
static QPointer<QDockWidget> g_dock_widget; // OBS's wrapper around g_dock

static void run_on_gui(std::function<void()> fn)
{
	QMetaObject::invokeMethod(qApp, [fn]() { fn(); }, Qt::QueuedConnection);
}

// The platform's official logo, loaded from a pre-rendered PNG shipped in the
// plugin's data/icons folder (rendered from the brand SVG at build time). Falls
// back to a drawn tile for Custom RTMP / unknown platforms.
static QPixmap platform_chip(const std::string &platform, int sz = 22)
{
	std::string name = platform;
	if (name == "tiktok_studio")
		name = "tiktok";
	static const std::set<std::string> known = {
		"twitch", "tiktok", "youtube", "facebook", "kick", "x",
		"instagram"};
	if (known.count(name)) {
		std::string rel = "icons/" + name + ".png";
		char *path = obs_module_file(rel.c_str());
		if (path) {
			QPixmap pm(QString::fromUtf8(path));
			bfree(path);
			if (!pm.isNull())
				return pm.scaled(sz, sz, Qt::KeepAspectRatio,
						 Qt::SmoothTransformation);
		}
	}

	// Fallback: gray tile with a broadcast glyph (Custom RTMP / unknown).
	const qreal S = sz;
	QPixmap pm(sz, sz);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor("#5a6572"));
	p.drawRoundedRect(QRectF(0, 0, S, S), S * 0.26, S * 0.26);
	QPointF ctr(S * 0.5, S * 0.5);
	p.setBrush(Qt::white);
	p.drawEllipse(ctr, S * 0.07, S * 0.07);
	QPen pen(Qt::white);
	pen.setWidthF(S * 0.08);
	pen.setCapStyle(Qt::RoundCap);
	p.setPen(pen);
	p.setBrush(Qt::NoBrush);
	auto arc = [&](qreal rad, int st, int sp) {
		QRectF rr(ctr.x() - rad, ctr.y() - rad, rad * 2, rad * 2);
		p.drawArc(rr, st * 16, sp * 16);
	};
	arc(S * 0.18, -50, 100);
	arc(S * 0.30, -50, 100);
	arc(S * 0.18, 130, 100);
	arc(S * 0.30, 130, 100);
	p.end();
	return pm;
}

// A "broadcast" glyph (center dot with signal waves on both sides) in one
// color, for the per-channel active/inactive button.
static QPixmap broadcast_icon(const QColor &c, int sz = 18)
{
	QPixmap pm(sz, sz);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	QPointF ctr(sz / 2.0, sz / 2.0);

	// Center dot.
	p.setPen(Qt::NoPen);
	p.setBrush(c);
	p.drawEllipse(ctr, sz * 0.1, sz * 0.1);

	// Signal waves: two arcs each side.
	QPen pen(c);
	pen.setWidthF(sz * 0.11);
	pen.setCapStyle(Qt::RoundCap);
	p.setPen(pen);
	p.setBrush(Qt::NoBrush);
	auto arc = [&](qreal rad, int startDeg, int spanDeg) {
		QRectF rr(ctr.x() - rad, ctr.y() - rad, rad * 2, rad * 2);
		p.drawArc(rr, startDeg * 16, spanDeg * 16);
	};
	arc(sz * 0.24, -45, 90); // right inner
	arc(sz * 0.38, -45, 90); // right outer
	arc(sz * 0.24, 135, 90); // left inner
	arc(sz * 0.38, 135, 90); // left outer
	p.end();
	return pm;
}

// A small screen glyph for the channel's canvas orientation: a wide (landscape)
// frame for horizontal, a tall (portrait) frame for vertical.
static QPixmap canvas_icon(Canvas c, int sz = 20)
{
	QPixmap pm(sz, sz);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	QRectF r = (c == Canvas::Vertical)
			   ? QRectF(sz * 0.30, sz * 0.13, sz * 0.40, sz * 0.74)
			   : QRectF(sz * 0.11, sz * 0.27, sz * 0.78, sz * 0.46);
	QPen pen(QColor("#9aa4b2"));
	pen.setWidthF(sz * 0.10);
	pen.setJoinStyle(Qt::RoundJoin);
	p.setPen(pen);
	p.setBrush(QColor(154, 164, 178, 45));
	p.drawRoundedRect(r, sz * 0.09, sz * 0.09);
	p.end();
	return pm;
}

// Live-state dot color: green = streaming, orange = connecting/reconnecting or
// error, red = not streaming.
static QString state_dot_color(ChannelState s)
{
	switch (s) {
	case ChannelState::Live: return "#22c55e";
	case ChannelState::Connecting:
	case ChannelState::Reconnecting:
	case ChannelState::Error: return "#f0ad4e";
	case ChannelState::Idle:
	default: return "#ef4444";
	}
}

// A filled dot (Go Live button).
static QPixmap dot_icon(const QColor &c, int sz = 14)
{
	QPixmap pm(sz, sz);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(c);
	p.drawEllipse(QRectF(sz * 0.16, sz * 0.16, sz * 0.68, sz * 0.68));
	p.end();
	return pm;
}

// A rounded square (Stop button).
static QPixmap square_icon(const QColor &c, int sz = 13)
{
	QPixmap pm(sz, sz);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(c);
	p.drawRoundedRect(QRectF(sz * 0.18, sz * 0.18, sz * 0.64, sz * 0.64),
			  sz * 0.14, sz * 0.14);
	p.end();
	return pm;
}

MultiStreamDock::MultiStreamDock(QWidget *parent) : QFrame(parent)
{
	cfg_.load();
	vertical_available_ = VerticalCanvas::available();

	engine_ = std::make_unique<StreamEngine>(
		[this](const std::string &id, ChannelState st,
		       const std::string &msg) { onStatus(id, st, msg); });

	// Watch OBS's own streaming state so relay channels drop when OBS stops.
	obs_frontend_add_event_callback(on_frontend_event, this);

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(8, 8, 8, 8);

	// Header. The go-live window opens automatically when OBS starts
	// streaming (see on_frontend_event), so there is no manual button.
	auto *header = new QHBoxLayout();
	auto *hint = new QLabel(T("Dock.GoLiveHint"), this);
	hint->setWordWrap(true);
	hint->setStyleSheet("color: palette(mid); font-size:11px;");

	stopAllBtn_ = new QPushButton(T("Dock.StopAll"), this);
	stopAllBtn_->setCursor(Qt::PointingHandCursor);
	stopAllBtn_->setIcon(QIcon(square_icon(QColor("#e6e6e6"), 13)));
	stopAllBtn_->setIconSize(QSize(13, 13));
	stopAllBtn_->setStyleSheet(
		"QPushButton{background:#2a2f36;color:#e6e6e6;font-weight:bold;"
		"font-size:13px;padding:9px 18px;border:1px solid #3a4049;"
		"border-radius:9px;}"
		"QPushButton:hover{background:#343a42;}"
		"QPushButton:pressed{background:#20242a;}"
		"QPushButton:disabled{color:#5a6069;border-color:#2a2f36;}");

	header->addWidget(stopAllBtn_);
	header->addStretch();
	root->addLayout(header);
	root->addWidget(hint);

	verticalBadge_ = new QLabel(this);
	verticalBadge_->setWordWrap(true);
	root->addWidget(verticalBadge_);

	// Scrollable channel list.
	auto *scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	auto *listContainer = new QWidget(scroll);
	listLayout_ = new QVBoxLayout(listContainer);
	listLayout_->setAlignment(Qt::AlignTop);
	scroll->setWidget(listContainer);
	root->addWidget(scroll, 1);

	auto *addBtn = new QPushButton(T("Dock.AddChannel"), this);
	root->addWidget(addBtn);

	connect(addBtn, &QPushButton::clicked, this, &MultiStreamDock::addChannel);
	connect(stopAllBtn_, &QPushButton::clicked, this,
		&MultiStreamDock::stopAll);

	rebuild();
	refreshHeader();
}

MultiStreamDock::~MultiStreamDock()
{
	obs_frontend_remove_event_callback(on_frontend_event, this);
	stopAll();
	if (g_dock == this)
		g_dock = nullptr;
}

// Delivered by OBS on the GUI thread. When OBS leaves live, the main-output
// encoders disappear, so any relay channel riding on them must stop too.
void MultiStreamDock::on_frontend_event(enum obs_frontend_event event,
					void *data)
{
	auto *self = static_cast<MultiStreamDock *>(data);
	if (event == OBS_FRONTEND_EVENT_STREAMING_STARTED) {
		run_on_gui([self]() { self->onObsStreamingStarted(); });
		return;
	}
	if (event == OBS_FRONTEND_EVENT_STREAMING_STOPPING ||
	    event == OBS_FRONTEND_EVENT_STREAMING_STOPPED)
		self->onObsStreamingStopped();
}

void MultiStreamDock::onObsStreamingStarted()
{
	// OBS just went live. Offer the go-live window so the broadcaster can
	// set each channel's title/category, then launch the enabled channels.
	bool anyEnabled = false;
	for (const auto &ch : cfg_.channels)
		if (ch.enabled) {
			anyEnabled = true;
			break;
		}
	if (!anyEnabled)
		return;
	openGoLive();
}

void MultiStreamDock::onObsStreamingStopped()
{
	engine_->stop_relays();
	refreshHeader();
}

void MultiStreamDock::refreshHeader()
{
	vertical_available_ = VerticalCanvas::available();
	if (vertical_available_) {
		verticalBadge_->setText(
			T("Dock.VerticalOn")
				.arg(QString::fromStdString(
					VerticalCanvas::name())));
		verticalBadge_->setStyleSheet("color:#5cb85c;");
	} else {
		verticalBadge_->setText(T("Dock.VerticalOff"));
		verticalBadge_->setStyleSheet("color:palette(mid);");
	}
	stopAllBtn_->setEnabled(engine_->any_active());
}

QString MultiStreamDock::titleForChannel(const Channel &ch) const
{
	if (!ch.title.empty())
		return QString::fromStdString(ch.title);
	return QString::fromStdString(cfg_.global_title);
}

void MultiStreamDock::rebuild()
{
	// Clear existing rows.
	rows_.clear();
	QLayoutItem *item;
	while ((item = listLayout_->takeAt(0)) != nullptr) {
		if (item->widget())
			item->widget()->deleteLater();
		delete item;
	}

	for (auto &ch : cfg_.channels) {
		auto *rowW = new QFrame();
		rowW->setFrameShape(QFrame::StyledPanel);
		auto *rl = new QHBoxLayout(rowW);
		rl->setContentsMargins(6, 4, 6, 4);

		// Per-channel active/inactive button.
		//   inactive: dark box, green icon
		//   active:   green box, gray icon (inverted)
		auto *toggle = new QToolButton();
		toggle->setCheckable(true);
		toggle->setChecked(ch.enabled);
		toggle->setCursor(Qt::PointingHandCursor);
		toggle->setFixedSize(36, 30);
		toggle->setIconSize(QSize(18, 18));
		toggle->setStyleSheet(
			"QToolButton{border:none;border-radius:6px;background:#262b31;}"
			"QToolButton:hover{background:#30363d;}"
			"QToolButton:checked{background:#1db954;}"
			"QToolButton:checked:hover{background:#25c763;}");
		auto paintToggle = [toggle](bool on) {
			toggle->setIcon(QIcon(broadcast_icon(
				on ? QColor("#2a2f36") : QColor("#2dd4bf"))));
			toggle->setToolTip(on ? T("Dock.ToggleOn")
					      : T("Dock.ToggleOff"));
		};
		paintToggle(ch.enabled);
		rl->addWidget(toggle);

		// Platform icon.
		auto *platIcon = new QLabel();
		platIcon->setPixmap(platform_chip(ch.platform, 22));
		platIcon->setFixedWidth(26);
		platIcon->setAlignment(Qt::AlignCenter);
		rl->addWidget(platIcon);

		// Canvas orientation icon: landscape frame = horizontal,
		// portrait frame = vertical.
		auto *canvasIcon = new QLabel();
		canvasIcon->setPixmap(canvas_icon(ch.canvas, 20));
		canvasIcon->setFixedWidth(24);
		canvasIcon->setAlignment(Qt::AlignCenter);
		canvasIcon->setToolTip(ch.canvas == Canvas::Vertical ? "Vertical"
								     : "Horizontal");
		rl->addWidget(canvasIcon);

		// Name + mode tag.
		QString studio = ch.mode == Mode::TikTokStudio ? "  ·  LIVE Studio"
				 : ch.mode == Mode::Relay ? "  ·  Relay OBS"
							  : "";
		auto *info = new QLabel(
			QString("<b>%1</b><span style='color:gray'>%2</span>")
				.arg(QString::fromStdString(ch.name))
				.arg(studio));
		rl->addWidget(info, 1);

		// Live-state dot: green = streaming, orange = connecting/error,
		// red = not streaming.
		ChannelState st0 = engine_->state(ch.id);
		auto *dot = new QLabel("\xE2\x97\x8F"); // ●
		dot->setStyleSheet(QString("color:%1;font-size:16px;")
					   .arg(state_dot_color(st0)));
		dot->setToolTip(state_label(st0));
		dot->setFixedWidth(22);
		dot->setAlignment(Qt::AlignCenter);
		rl->addWidget(dot);

		auto *startStop = new QPushButton(
			engine_->is_active(ch.id) ? T("Dock.Stop") : T("Dock.Start"));
		rl->addWidget(startStop);

		auto *edit = new QPushButton();
		edit->setIcon(style()->standardIcon(QStyle::SP_FileDialogDetailedView));
		edit->setFixedWidth(30);
		edit->setToolTip(T("Dock.EditChannel"));
		auto *del = new QPushButton();
		del->setIcon(style()->standardIcon(QStyle::SP_TrashIcon));
		del->setFixedWidth(30);
		del->setToolTip(T("Dock.DeleteChannel"));
		rl->addWidget(edit);
		rl->addWidget(del);

		std::string id = ch.id;
		connect(toggle, &QToolButton::toggled, this,
			[this, id, paintToggle](bool on) {
				paintToggle(on);
				toggleChannel(id, on);
			});
		connect(startStop, &QPushButton::clicked, this, [this, id]() {
			if (engine_->is_active(id))
				stopChannel(id);
			else
				startChannel(id);
		});
		connect(edit, &QPushButton::clicked, this,
			[this, id]() { editChannel(id); });
		connect(del, &QPushButton::clicked, this,
			[this, id]() { deleteChannel(id); });

		listLayout_->addWidget(rowW);
		rows_[id] = Row{rowW, toggle, dot, startStop};
	}
	if (cfg_.channels.empty()) {
		listLayout_->addWidget(new QLabel(T("Dock.NoChannels")));
	}
}

void MultiStreamDock::addChannel()
{
	Channel ch;
	ChannelDialog dlg(ch, VerticalCanvas::available(), this);
	if (dlg.exec() == QDialog::Accepted) {
		cfg_.channels.push_back(dlg.result());
		cfg_.save();
		rebuild();
	}
}

void MultiStreamDock::editChannel(const std::string &id)
{
	Channel *c = cfg_.find(id);
	if (!c)
		return;
	ChannelDialog dlg(*c, VerticalCanvas::available(), this);
	if (dlg.exec() == QDialog::Accepted) {
		*c = dlg.result();
		cfg_.save();
		rebuild();
	}
}

void MultiStreamDock::deleteChannel(const std::string &id)
{
	if (engine_->is_active(id))
		stopChannel(id);
	auto &v = cfg_.channels;
	v.erase(std::remove_if(v.begin(), v.end(),
			       [&](const Channel &c) { return c.id == id; }),
		v.end());
	cfg_.save();
	rebuild();
}

void MultiStreamDock::toggleChannel(const std::string &id, bool enabled)
{
	if (Channel *c = cfg_.find(id)) {
		c->enabled = enabled;
		cfg_.save();
	}
}

void MultiStreamDock::startChannel(const std::string &id)
{
	Channel *c = cfg_.find(id);
	if (!c)
		return;

	if (c->mode == Mode::TikTokStudio) {
		tiktok::Session s(id);
		if (!s.has_session()) {
			QMessageBox::warning(this, "TikTok",
					     T("Dock.TikTokNoSession"));
			return;
		}
		bool vertical = c->canvas == Canvas::Vertical;
		std::string title = titleForChannel(*c).toStdString();
		std::string hashtag = c->hashtag_id.empty() ? "0"
							     : c->hashtag_id;
		std::string cid = id;

		tiktok::Live::Callbacks cbs;
		cbs.on_info = [this, cid](const std::string &m) {
			run_on_gui([this, cid, m]() {
				onStatus(cid, ChannelState::Connecting, m);
			});
		};
		cbs.on_error = [this, cid](const std::string &m) {
			run_on_gui([this, cid, m]() {
				onStatus(cid, ChannelState::Error, m);
				tiktok_.erase(cid);
			});
		};
		cbs.on_ready = [this, cid](const std::string &server,
					   const std::string &key) {
			run_on_gui([this, cid, server, key]() {
				Channel *cc = cfg_.find(cid);
				if (!cc)
					return;
				Channel tmp = *cc;
				tmp.server = server;
				tmp.key = key;
				engine_->start(tmp);
			});
		};

		auto live = std::make_unique<tiktok::Live>(s.cookies(), cbs);
		live->start(title, vertical, hashtag);
		tiktok_[id] = std::move(live);
		onStatus(id, ChannelState::Connecting,
			 obs_module_text("Dock.ConnectingTikTok"));
		return;
	}

	// If this channel targets the same platform OBS already streams to by
	// itself, don't re-send the video (that would double the stream); we
	// still push its title/category below.
	std::string mainPlat = StreamEngine::obs_main_platform();
	bool isPrincipal = !c->platform.empty() && c->platform == mainPlat;

	if (!isPrincipal && c->mode == Mode::Relay &&
	    !StreamEngine::obs_main_output_active()) {
		QMessageBox::warning(this, "MultiStream", T("Dock.RelayNeedsObs"));
		return;
	}

	// Twitch: push title + category over Helix (best-effort, off the GUI).
	if (c->platform == "twitch" && twitch::Account(id).connected()) {
		std::string cid = id;
		std::string title = titleForChannel(*c).toStdString();
		std::string category = c->twitch_category;
		std::thread([cid, title, category]() {
			twitch::Account acc(cid);
			std::string err, game_id;
			if (!category.empty()) {
				auto cats = acc.search_categories(category, err);
				for (const auto &cat : cats) {
					if (strcasecmp(cat.second.c_str(),
						       category.c_str()) == 0) {
						game_id = cat.first; // exact match
						break;
					}
				}
				if (game_id.empty() && !cats.empty())
					game_id = cats.front().first;
			}
			acc.update_channel(title, game_id, err);
		}).detach();
	}

	// Kick: push title + category over the public API (best-effort).
	if (c->platform == "kick" && kick::Account(id).connected()) {
		std::string cid = id;
		std::string title = titleForChannel(*c).toStdString();
		std::string category = c->kick_category;
		std::thread([cid, title, category]() {
			kick::Account acc(cid);
			std::string err, category_id;
			if (!category.empty()) {
				auto cats = acc.search_categories(category, err);
				for (const auto &cat : cats) {
					if (strcasecmp(cat.second.c_str(),
						       category.c_str()) == 0) {
						category_id = cat.first;
						break;
					}
				}
				if (category_id.empty() && !cats.empty())
					category_id = cats.front().first;
			}
			acc.update_channel(title, category_id, err);
		}).detach();
	}

	// The principal platform is streamed by OBS itself; we only set its
	// metadata above and never open a second output to it.
	if (!isPrincipal)
		engine_->start(*c);
	refreshHeader();
}

void MultiStreamDock::stopChannel(const std::string &id)
{
	engine_->stop(id);
	auto it = tiktok_.find(id);
	if (it != tiktok_.end()) {
		it->second->stop();
		tiktok_.erase(it);
	}
	refreshHeader();
}

void MultiStreamDock::startAllEnabled()
{
	for (auto &ch : cfg_.channels) {
		if (ch.enabled && !engine_->is_active(ch.id))
			startChannel(ch.id);
	}
	refreshHeader();
}

void MultiStreamDock::openGoLive()
{
	GoLiveDialog dlg(&cfg_, VerticalCanvas::available(), this);
	if (dlg.exec() == QDialog::Accepted) {
		startAllEnabled();
		pushMainMetadata();
	}
}

void MultiStreamDock::pushMainMetadata()
{
	// Set the title/category of OBS's own main-output platform when the
	// user has no channel for it (the synthetic "Principal (OBS)" tab).
	std::string plat = StreamEngine::obs_main_platform();
	if (plat.empty())
		return;
	for (const auto &ch : cfg_.channels)
		if (ch.enabled && ch.platform == plat)
			return; // a matching channel already pushed it

	std::string acc = "main_" + plat;
	std::string title = cfg_.main_title;
	std::string cat = cfg_.main_category;

	if (plat == "twitch" && twitch::Account(acc).connected()) {
		std::thread([acc, title, cat]() {
			twitch::Account a(acc);
			std::string err, gid;
			if (!cat.empty()) {
				auto cs = a.search_categories(cat, err);
				for (const auto &c : cs)
					if (strcasecmp(c.second.c_str(),
							cat.c_str()) == 0) {
						gid = c.first;
						break;
					}
				if (gid.empty() && !cs.empty())
					gid = cs.front().first;
			}
			a.update_channel(title, gid, err);
		}).detach();
	} else if (plat == "kick" && kick::Account(acc).connected()) {
		std::thread([acc, title, cat]() {
			kick::Account a(acc);
			std::string err, cid;
			if (!cat.empty()) {
				auto cs = a.search_categories(cat, err);
				for (const auto &c : cs)
					if (strcasecmp(c.second.c_str(),
							cat.c_str()) == 0) {
						cid = c.first;
						break;
					}
				if (cid.empty() && !cs.empty())
					cid = cs.front().first;
			}
			a.update_channel(title, cid, err);
		}).detach();
	}
}

void MultiStreamDock::stopAll()
{
	engine_->stop_all();
	for (auto &kv : tiktok_)
		kv.second->stop();
	tiktok_.clear();
	refreshHeader();
}

void MultiStreamDock::onStatus(const std::string &id, ChannelState st,
			       const std::string &msg)
{
	auto it = rows_.find(id);
	if (it != rows_.end()) {
		it->second.dot->setStyleSheet(QString("color:%1;font-size:16px;")
						      .arg(state_dot_color(st)));
		QString tip = state_label(st);
		if (!msg.empty() && st == ChannelState::Error)
			tip = T("Dock.Error").arg(QString::fromStdString(msg));
		it->second.dot->setToolTip(tip);

		bool active = engine_->is_active(id) ||
			      tiktok_.find(id) != tiktok_.end();
		it->second.startStop->setText(active ? T("Dock.Stop")
						     : T("Dock.Start"));
	}
	refreshHeader();
}

// --- registration -----------------------------------------------------------

void MultiStreamDock::register_dock()
{
	if (g_dock)
		return;
	g_dock = new MultiStreamDock();
	obs_frontend_add_dock_by_id("ms_multistream_dock",
				    "MultiStream for Linux", g_dock);

	// OBS applies its saved window layout before plugins finish loading, so a
	// dock added here is skipped, and (in this OBS) restoreDockWidget() does
	// not re-dock it — it comes up hidden and floating. So we persist the
	// dock's placement ourselves and reapply it: area + floating + geometry,
	// with visibility defaulting to shown.
	if (auto *mw = reinterpret_cast<QMainWindow *>(
		    obs_frontend_get_main_window())) {
		if (auto *dw = mw->findChild<QDockWidget *>(
			    "ms_multistream_dock")) {
			g_dock_widget = dw;
			MultiStreamConfig &c = g_dock->cfg_;
			if (!c.dock_geometry.empty()) {
				if (c.dock_floating) {
					dw->setFloating(true);
				} else {
					Qt::DockWidgetArea area =
						static_cast<Qt::DockWidgetArea>(
							c.dock_area);
					if (area == Qt::NoDockWidgetArea)
						area = Qt::RightDockWidgetArea;
					mw->addDockWidget(area, dw);
					dw->setFloating(false);
				}
				dw->restoreGeometry(QByteArray::fromBase64(
					QByteArray::fromStdString(
						c.dock_geometry)));
			} else {
				mw->restoreDockWidget(dw); // first run: best effort
			}
			dw->setVisible(c.dock_visible);

			// A docked widget's size is owned by the main-window
			// layout (geometry/resizeDocks get overridden on load).
			// Force the saved content size with a temporary min=max
			// constraint so Qt lays the dock out at that size, then
			// release it a moment later so the user can still resize.
			if (!c.dock_floating && (c.dock_w > 0 || c.dock_h > 0)) {
				if (c.dock_w > 0)
					g_dock->setFixedWidth(c.dock_w);
				if (c.dock_h > 0)
					g_dock->setFixedHeight(c.dock_h);
				QTimer::singleShot(400, g_dock, []() {
					if (!g_dock)
						return;
					g_dock->setMinimumSize(0, 0);
					g_dock->setMaximumSize(QWIDGETSIZE_MAX,
							       QWIDGETSIZE_MAX);
				});
			}
			blog(LOG_INFO,
			     "[multistream] dock registered "
			     "(visible=%d floating=%d area=%d)",
			     dw->isVisible() ? 1 : 0, dw->isFloating() ? 1 : 0,
			     (int)mw->dockWidgetArea(dw));
		} else {
			blog(LOG_WARNING,
			     "[multistream] dock wrapper not found after add");
		}
	}
}

void MultiStreamDock::prepare_shutdown()
{
	// Persist the dock's placement so the next launch matches it. Runs on
	// OBS_FRONTEND_EVENT_EXIT, while the window (and dock) still exist.
	if (!g_dock || !g_dock_widget)
		return;
	QDockWidget *dw = g_dock_widget.data();
	MultiStreamConfig &c = g_dock->cfg_;
	c.dock_visible = dw->isVisible();
	c.dock_floating = dw->isFloating();
	// Save the CONTENT size (g_dock), since that's what we constrain on
	// restore — not the wrapper, which includes the title bar.
	if (g_dock->width() > 0)
		c.dock_w = g_dock->width();
	if (g_dock->height() > 0)
		c.dock_h = g_dock->height();
	if (auto *mw = reinterpret_cast<QMainWindow *>(
		    obs_frontend_get_main_window())) {
		Qt::DockWidgetArea a = mw->dockWidgetArea(dw);
		if (a != Qt::NoDockWidgetArea)
			c.dock_area = (int)a;
	}
	c.dock_geometry = dw->saveGeometry().toBase64().toStdString();
	c.save();
}

void MultiStreamDock::unregister_dock()
{
	obs_frontend_remove_dock("ms_multistream_dock");
	g_dock = nullptr;
}

} // namespace ms
