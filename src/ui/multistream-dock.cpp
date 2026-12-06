#include "multistream-dock.hpp"
#include "channel-dialog.hpp"
#include "golive-dialog.hpp"
#include "../vertical.hpp"
#include "../tiktok/tiktok-session.hpp"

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

#include <algorithm>
#include <functional>

namespace ms {

static MultiStreamDock *g_dock = nullptr;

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

MultiStreamDock::MultiStreamDock(QWidget *parent) : QFrame(parent)
{
	cfg_.load();
	vertical_available_ = VerticalCanvas::available();

	engine_ = std::make_unique<StreamEngine>(
		[this](const std::string &id, ChannelState st,
		       const std::string &msg) { onStatus(id, st, msg); });

	auto *root = new QVBoxLayout(this);
	root->setContentsMargins(8, 8, 8, 8);

	// Header.
	auto *header = new QHBoxLayout();
	goLiveBtn_ = new QPushButton("● Iniciar Live", this);
	goLiveBtn_->setStyleSheet(
		"QPushButton{background:#e23;color:white;font-weight:bold;"
		"padding:6px 12px;border-radius:4px;}"
		"QPushButton:hover{background:#f34;}");
	stopAllBtn_ = new QPushButton("Terminar todas", this);
	header->addWidget(goLiveBtn_);
	header->addWidget(stopAllBtn_);
	header->addStretch();
	root->addLayout(header);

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

	auto *addBtn = new QPushButton("＋ Agregar canal", this);
	root->addWidget(addBtn);

	connect(addBtn, &QPushButton::clicked, this, &MultiStreamDock::addChannel);
	connect(goLiveBtn_, &QPushButton::clicked, this,
		&MultiStreamDock::openGoLive);
	connect(stopAllBtn_, &QPushButton::clicked, this,
		&MultiStreamDock::stopAll);

	rebuild();
	refreshHeader();
}

MultiStreamDock::~MultiStreamDock()
{
	stopAll();
	if (g_dock == this)
		g_dock = nullptr;
}

void MultiStreamDock::refreshHeader()
{
	vertical_available_ = VerticalCanvas::available();
	if (vertical_available_) {
		verticalBadge_->setText(
			QString("Canvas vertical: <b>%1</b> ✔")
				.arg(QString::fromStdString(
					VerticalCanvas::name())));
		verticalBadge_->setStyleSheet("color:#5cb85c;");
	} else {
		verticalBadge_->setText(
			"Canvas vertical: no detectado (instala Aitum Vertical "
			"para lanzar en vertical).");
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
			toggle->setToolTip(
				on ? "Activo en la transmisión (clic para desactivar)"
				   : "Inactivo (clic para incluir en la transmisión)");
		};
		paintToggle(ch.enabled);
		rl->addWidget(toggle);

		// Platform icon.
		auto *platIcon = new QLabel();
		platIcon->setPixmap(platform_chip(ch.platform, 22));
		platIcon->setFixedWidth(26);
		platIcon->setAlignment(Qt::AlignCenter);
		rl->addWidget(platIcon);

		// Account-connection dot (only meaningful for TikTok LIVE Studio).
		if (ch.mode == Mode::TikTokStudio) {
			bool connected = tiktok::Session(ch.id).has_session();
			auto *dot = new QLabel("●");
			dot->setStyleSheet(connected ? "color:#1db954;"
						     : "color:#888;");
			dot->setToolTip(connected
						? "Cuenta de TikTok conectada"
						: "Cuenta de TikTok sin conectar — "
						  "edita el canal para conectarla");
			rl->addWidget(dot);
		}

		// Name + platform + canvas.
		QString canvasTxt = ch.canvas == Canvas::Vertical ? "V" : "H";
		QString studio = ch.mode == Mode::TikTokStudio ? "  ·  LIVE Studio"
							       : "";
		auto *info = new QLabel(
			QString("<b>%1</b>  <span style='color:gray'>[%2]%3</span>")
				.arg(QString::fromStdString(ch.name))
				.arg(canvasTxt)
				.arg(studio));
		rl->addWidget(info, 1);

		auto *status = new QLabel(state_label(engine_->state(ch.id)));
		status->setMinimumWidth(90);
		rl->addWidget(status);

		auto *startStop = new QPushButton(
			engine_->is_active(ch.id) ? "Terminar" : "Iniciar");
		rl->addWidget(startStop);

		auto *edit = new QPushButton();
		edit->setIcon(style()->standardIcon(QStyle::SP_FileDialogDetailedView));
		edit->setFixedWidth(30);
		edit->setToolTip("Editar canal");
		auto *del = new QPushButton();
		del->setIcon(style()->standardIcon(QStyle::SP_TrashIcon));
		del->setFixedWidth(30);
		del->setToolTip("Eliminar canal");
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
		rows_[id] = Row{rowW, toggle, status, startStop};
	}
	if (cfg_.channels.empty()) {
		listLayout_->addWidget(new QLabel(
			"Aún no hay canales. Usa “Agregar canal”."));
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
			QMessageBox::warning(
				this, "TikTok",
				"Este canal no tiene sesión de TikTok. Edítalo y "
				"pega tu sessionid.");
			return;
		}
		bool vertical = c->canvas == Canvas::Vertical;
		std::string title = titleForChannel(*c).toStdString();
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
		live->start(title, vertical);
		tiktok_[id] = std::move(live);
		onStatus(id, ChannelState::Connecting, "Conectando con TikTok...");
		return;
	}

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
		QString txt = state_label(st);
		if (!msg.empty() && st == ChannelState::Error)
			txt = QString("Error: %1").arg(QString::fromStdString(msg));
		it->second.status->setText(txt);
		it->second.status->setToolTip(QString::fromStdString(msg));
		bool active = engine_->is_active(id) ||
			      tiktok_.find(id) != tiktok_.end();
		it->second.startStop->setText(active ? "Terminar" : "Iniciar");

		const char *color = "palette(text)";
		if (st == ChannelState::Live) color = "#5cb85c";
		else if (st == ChannelState::Error) color = "#d9534f";
		else if (st == ChannelState::Connecting ||
			 st == ChannelState::Reconnecting) color = "#f0ad4e";
		it->second.status->setStyleSheet(QString("color:%1;").arg(color));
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
}

void MultiStreamDock::unregister_dock()
{
	obs_frontend_remove_dock("ms_multistream_dock");
	g_dock = nullptr;
}

} // namespace ms
