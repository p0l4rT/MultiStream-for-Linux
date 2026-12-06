#include "golive-dialog.hpp"
#include "../profile-encoder.hpp"

#include <QVBoxLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QLineEdit>
#include <QLabel>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QScrollArea>
#include <QPushButton>

namespace ms {

GoLiveDialog::GoLiveDialog(MultiStreamConfig *cfg, bool vertical_available,
			   QWidget *parent)
	: QDialog(parent), cfg_(cfg), vertical_available_(vertical_available)
{
	setWindowTitle("Iniciar Live");
	setMinimumWidth(480);

	auto *root = new QVBoxLayout(this);

	// --- Broadcast info ---
	auto *infoBox = new QGroupBox("Información de la transmisión", this);
	auto *infoForm = new QFormLayout(infoBox);
	globalTitle_ = new QLineEdit(QString::fromStdString(cfg_->global_title),
				     infoBox);
	globalTitle_->setPlaceholderText("Título del directo");
	infoForm->addRow("Título", globalTitle_);
	root->addWidget(infoBox);

	// --- Channels review ---
	auto *chBox = new QGroupBox("Canales en esta transmisión", this);
	auto *chLayout = new QVBoxLayout(chBox);

	bool anyEnabled = false;
	for (auto &ch : cfg_->channels) {
		if (!ch.enabled)
			continue;
		anyEnabled = true;
		auto *row = new QWidget(chBox);
		auto *rl = new QFormLayout(row);
		rl->setContentsMargins(0, 0, 0, 0);

		QString canvasTxt = ch.canvas == Canvas::Vertical
					    ? "Vertical"
					    : "Horizontal";
		QString head = QString("%1  —  %2")
				       .arg(QString::fromStdString(ch.name))
				       .arg(canvasTxt);
		auto *label = new QLabel("<b>" + head + "</b>", row);
		rl->addRow(label);

		if (ch.canvas == Canvas::Vertical && !vertical_available_) {
			auto *warn = new QLabel(
				"⚠ Aitum Vertical no disponible; este canal no saldrá.",
				row);
			warn->setStyleSheet("color:#d9534f;");
			rl->addRow(warn);
		}

		// TikTok Studio channels can set a per-channel title that is
		// actually applied on the platform.
		if (ch.mode == Mode::TikTokStudio) {
			auto *te = new QLineEdit(
				QString::fromStdString(ch.title), row);
			te->setPlaceholderText(
				"Título en TikTok (vacío = usar el general)");
			rl->addRow("Título TikTok", te);
			perTitle_.push_back({ch.id, te});
		}
		chLayout->addWidget(row);
	}
	if (!anyEnabled) {
		chLayout->addWidget(new QLabel(
			"No hay canales activos. Activa al menos uno con su deslizador.",
			chBox));
	}
	root->addWidget(chBox);

	// --- Upload estimate ---
	uploadLabel_ = new QLabel(this);
	int kbps = estimate_upload_kbps();
	double mbps = kbps / 1000.0;
	uploadLabel_->setText(
		QString("Subida total estimada: <b>%1 Mbps</b> "
			"(asegúrate de que tu internet lo soporte).")
			.arg(mbps, 0, 'f', 1));
	uploadLabel_->setWordWrap(true);
	root->addWidget(uploadLabel_);

	auto *buttons = new QDialogButtonBox(this);
	auto *go = buttons->addButton("Transmitir", QDialogButtonBox::AcceptRole);
	buttons->addButton(QDialogButtonBox::Cancel);
	go->setDefault(true);
	go->setEnabled(anyEnabled);
	connect(buttons, &QDialogButtonBox::accepted, this, [this]() {
		cfg_->global_title = globalTitle_->text().toStdString();
		for (auto &pt : perTitle_) {
			Channel *c = cfg_->find(pt.first);
			if (c)
				c->title = pt.second->text().toStdString();
		}
		cfg_->save();
		accept();
	});
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);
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
