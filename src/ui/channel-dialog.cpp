#include "channel-dialog.hpp"
#include "../tiktok/tiktok-session.hpp"
#include "../tiktok/tiktok-login.hpp"
#include "../tiktok/tiktok-browser.hpp"

#include <QVBoxLayout>
#include <QFormLayout>
#include <QLineEdit>
#include <QComboBox>
#include <QCheckBox>
#include <QStackedWidget>
#include <QLabel>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QMessageBox>

namespace ms {

ChannelDialog::ChannelDialog(Channel channel, bool vertical_available,
			     QWidget *parent)
	: QDialog(parent), channel_(std::move(channel)),
	  vertical_available_(vertical_available)
{
	setWindowTitle(channel_.id.empty() ? "Agregar canal" : "Editar canal");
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
	form->addRow("Plataforma", platform_);

	// Name.
	name_ = new QLineEdit(QString::fromStdString(channel_.name), this);
	name_->setPlaceholderText("Nombre del canal (ej. Mi Twitch)");
	form->addRow("Nombre", name_);

	// Canvas.
	canvas_ = new QComboBox(this);
	canvas_->addItem("Horizontal (predeterminado)", 0);
	canvas_->addItem(vertical_available_
				 ? "Vertical (Aitum Vertical)"
				 : "Vertical (instala Aitum Vertical)",
			 1);
	canvas_->setCurrentIndex(channel_.canvas == Canvas::Vertical ? 1 : 0);
	// Vertical stays selectable even without Aitum; we warn on accept.
	form->addRow("Canvas", canvas_);

	// Mode (manual vs TikTok Studio) — only meaningful for TikTok.
	mode_ = new QComboBox(this);
	mode_->addItem("Servidor y clave (manual)", 0);
	mode_->addItem("Conectar cuenta (TikTok LIVE Studio)", 1);
	mode_->setCurrentIndex(channel_.mode == Mode::TikTokStudio ? 1 : 0);
	form->addRow("Modo", mode_);

	// Stacked settings: manual vs tiktok.
	modeStack_ = new QStackedWidget(this);

	// --- Manual page ---
	auto *manualPage = new QWidget(this);
	auto *manualForm = new QFormLayout(manualPage);
	server_ = new QLineEdit(QString::fromStdString(channel_.server), manualPage);
	server_->setPlaceholderText("rtmp://...");
	key_ = new QLineEdit(QString::fromStdString(channel_.key), manualPage);
	key_->setEchoMode(QLineEdit::Password);
	key_->setPlaceholderText("Clave de retransmisión");
	manualForm->addRow("Servidor", server_);
	manualForm->addRow("Clave", key_);
	modeStack_->addWidget(manualPage);

	// --- TikTok page ---
	auto *ttPage = new QWidget(this);
	auto *ttLayout = new QVBoxLayout(ttPage);
	tiktokStatus_ = new QLabel(ttPage);
	tiktokStatus_->setWordWrap(true);
	ttLayout->addWidget(tiktokStatus_);

	// Primary path: reuse the session from the browser the user is already
	// logged into. Works identically on Wayland and X11.
	tiktokLoginBtn_ = new QPushButton("🔗  Conectar con mi navegador",
					  ttPage);
	ttLayout->addWidget(tiktokLoginBtn_);
	connect(tiktokLoginBtn_, &QPushButton::clicked, this,
		&ChannelDialog::onConnectTikTok);

	// Fallback: paste the session (always available).
	auto *orLabel = new QLabel("— o pega tu sesión manualmente —", ttPage);
	orLabel->setAlignment(Qt::AlignCenter);
	orLabel->setStyleSheet("color: palette(mid); margin-top:6px;");
	auto *help = new QLabel(
		"En tu navegador con TikTok abierto, copia la cookie "
		"<b>sessionid</b> (o el encabezado Cookie completo). Dura "
		"semanas.",
		ttPage);
	help->setWordWrap(true);
	help->setStyleSheet("color: palette(mid);");
	tiktokCookie_ = new QLineEdit(ttPage);
	tiktokCookie_->setPlaceholderText("sessionid=...  (o el encabezado Cookie completo)");
	tiktokCookie_->setEchoMode(QLineEdit::Password);
	auto *pasteBtn = new QPushButton("Guardar sesión pegada", ttPage);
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

	// TikTok Studio mode only offered for TikTok.
	mode_->setEnabled(isTikTok || mode_->currentIndex() == 0);
	if (!isTikTok && mode_->currentIndex() == 1)
		mode_->setCurrentIndex(0);
	mode_->setItemData(1, isTikTok ? QVariant() : QVariant(0),
			   Qt::UserRole - 1); // disable row when not TikTok

	applyServerForPlatform();
	onModeChanged();
}

void ChannelDialog::onModeChanged()
{
	bool studio = mode_->currentIndex() == 1;
	modeStack_->setCurrentIndex(studio ? 1 : 0);
	if (studio)
		refreshTikTokConnection();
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
		tiktokLoginBtn_->setText("✔  Conectado — pulsa para reconectar");
		tiktokLoginBtn_->setStyleSheet(
			"QPushButton{background:#1db954;color:white;"
			"font-weight:bold;padding:8px;border-radius:4px;}"
			"QPushButton:hover{background:#25c763;}");
		tiktokStatus_->setText("Sesión conectada ✔ (lista para transmitir)");
		tiktokStatus_->setStyleSheet("color:#1db954;font-weight:bold;");
	} else {
		tiktokLoginBtn_->setText("🔗  Conectar con mi navegador");
		tiktokLoginBtn_->setStyleSheet(
			"QPushButton{background:#fe2c55;color:white;"
			"font-weight:bold;padding:8px;border-radius:4px;}"
			"QPushButton:hover{background:#ff3d64;}");
		tiktokStatus_->setText(
			channel_.id.empty()
				? "Conecta tu cuenta para transmitir a TikTok."
				: "Sin sesión. Pulsa «Conectar con mi navegador».");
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
				QString("Sesión conectada desde %1 ✔ (lista para "
					"transmitir)")
					.arg(QString::fromStdString(browser)));
			QMessageBox::information(
				this, "TikTok conectado",
				QString("¡Listo! Conecté tu cuenta de TikTok desde "
					"%1.")
					.arg(QString::fromStdString(browser)));
			return;
		}
	}

	// No session found: open the login page and tell the user to come back.
	tiktok::open_tiktok_login();
	QMessageBox::information(
		this, "Conectar TikTok",
		"Abrí TikTok en tu navegador. Inicia sesión ahí y, cuando ya "
		"estés dentro, vuelve aquí y pulsa otra vez "
		"«Conectar con mi navegador».");
	tiktokStatus_->setText(
		QString::fromStdString(err.empty()
					       ? "Inicia sesión en el navegador y "
						 "vuelve a conectar."
					       : err));
}

void ChannelDialog::onSavePastedTikTok()
{
	if (channel_.id.empty())
		channel_.id = new_uuid();
	std::string raw = tiktokCookie_->text().toStdString();
	if (raw.empty()) {
		QMessageBox::warning(this, "TikTok",
				     "Pega tu sessionid o el encabezado Cookie.");
		return;
	}
	tiktok::Session s(channel_.id);
	auto cookies = s.set_from_string(raw);
	if (!s.has_session()) {
		QMessageBox::warning(
			this, "TikTok",
			"No encontré una cookie 'sessionid' válida en lo que pegaste.");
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
	channel_.mode = mode_->currentIndex() == 1 ? Mode::TikTokStudio
						   : Mode::Manual;

	if (channel_.canvas == Canvas::Vertical && !vertical_available_) {
		if (QMessageBox::question(
			    this, "Canvas vertical",
			    "Aitum Vertical no está instalado o activo. El canal "
			    "vertical no podrá transmitir hasta instalarlo. "
			    "¿Guardar de todos modos?") != QMessageBox::Yes)
			return;
	}

	if (channel_.mode == Mode::Manual) {
		channel_.server = server_->text().toStdString();
		channel_.key = key_->text().toStdString();
		if (channel_.server.empty()) {
			QMessageBox::warning(this, "Falta servidor",
					     "Indica el servidor RTMP.");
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
				    this, "Sin sesión de TikTok",
				    "No has guardado la sesión de TikTok. Podrás "
				    "hacerlo luego. ¿Guardar el canal igual?") !=
			    QMessageBox::Yes)
				return;
		}
	}

	if (channel_.id.empty())
		channel_.id = new_uuid();
	QDialog::accept();
}

} // namespace ms
