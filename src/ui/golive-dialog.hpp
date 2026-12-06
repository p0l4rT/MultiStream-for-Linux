#pragma once

#include "config.hpp"

#include <QDialog>
#include <string>
#include <vector>

class QLineEdit;
class QLabel;

namespace ms {

// The "Iniciar Live" window: edit the broadcast title, review which channels
// go out and on which canvas, see the upload estimate, then start them all.
class GoLiveDialog : public QDialog {
	Q_OBJECT
public:
	GoLiveDialog(MultiStreamConfig *cfg, bool vertical_available,
		     QWidget *parent);

	// After accept(): the (possibly edited) global + per-channel titles are
	// written back into cfg.

private:
	int estimate_upload_kbps() const;

	MultiStreamConfig *cfg_;
	bool vertical_available_;
	QLineEdit *globalTitle_ = nullptr;
	std::vector<std::pair<std::string, QLineEdit *>> perTitle_; // channel id -> edit
	QLabel *uploadLabel_ = nullptr;
};

} // namespace ms
