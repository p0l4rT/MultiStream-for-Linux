#pragma once

#include "config.hpp"

#include <QDialog>
#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class QLineEdit;
class QLabel;
class QComboBox;
class QPushButton;
class QTabWidget;

namespace ms {

// The go-live window. It opens when OBS starts streaming and shows one tab per
// enabled channel so the broadcaster can set the title and category/topic for
// each platform (Twitch, Kick, TikTok). "Listo" writes everything back into the
// config and the dock then launches every enabled channel.
class GoLiveDialog : public QDialog {
	Q_OBJECT
public:
	GoLiveDialog(MultiStreamConfig *cfg, bool vertical_available,
		     QWidget *parent);
	~GoLiveDialog() override;

private:
	struct ChannelTab {
		std::string id;
		std::string platform;
		Mode mode = Mode::Manual;
		bool mainSynthetic = false;    // the "Principal (OBS)" tab
		QLineEdit *title = nullptr;
		QLineEdit *category = nullptr; // Twitch / Kick
		QComboBox *topic = nullptr;    // TikTok
		QLabel *status = nullptr;      // main tab connect status
		QPushButton *connectBtn = nullptr; // main tab connect button
	};

	void buildTab(const Channel &ch);
	void buildMainTab(const std::string &platform); // Principal (OBS)
	void refreshMainStatus(const std::string &accountId);
	void onConnectMain(const std::string &accountId);
	void loadTopicsFor(const std::string &id); // async TikTok topic fetch
	void setTopicsFor(const std::string &id,
			  const std::vector<std::pair<std::string, std::string>>
				  &topics);
	void onAccept();
	int estimate_upload_kbps() const;

	MultiStreamConfig *cfg_;
	bool vertical_available_;
	std::string mainPlatform_; // platform OBS's own output streams to
	QTabWidget *tabs_ = nullptr;
	QLabel *uploadLabel_ = nullptr;
	std::vector<ChannelTab> chTabs_;
	std::shared_ptr<std::atomic<bool>> cancel_;
};

} // namespace ms
