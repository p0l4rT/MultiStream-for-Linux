#pragma once

#include "config.hpp"

#include <QDialog>
#include <string>
#include <utility>
#include <vector>

class QLineEdit;
class QComboBox;
class QCheckBox;
class QStackedWidget;
class QLabel;
class QPushButton;

namespace ms {

// Add/edit a single channel: platform, name, canvas (H/V), and either a
// manual server+key or the TikTok LIVE Studio session.
class ChannelDialog : public QDialog {
	Q_OBJECT
public:
	ChannelDialog(Channel channel, bool vertical_available, QWidget *parent);

	Channel result() const { return channel_; }

private slots:
	void onPlatformChanged(int index);
	void onModeChanged();
	void onConnectTikTok();      // embedded one-click login
	void onSavePastedTikTok();   // manual paste fallback
	void onLoadTopics();         // fetch TikTok topic list
	void accept() override;

public:
	// Populate the topic dropdown (called on the GUI thread after the
	// background fetch). err non-empty marks a failure.
	void setTopics(const std::vector<std::pair<std::string, std::string>> &topics,
		       const QString &err);

private:
	void applyServerForPlatform();
	void refreshTikTokConnection(); // paint connect button per session state
	void fetchTopics(bool userInitiated); // load TikTok topic list (async)

	Channel channel_;
	bool vertical_available_;

	QComboBox *platform_ = nullptr;
	QLineEdit *name_ = nullptr;
	QComboBox *canvas_ = nullptr;
	QComboBox *mode_ = nullptr;
	QStackedWidget *modeStack_ = nullptr;

	QLineEdit *server_ = nullptr;
	QLineEdit *key_ = nullptr;
	QLabel *relayHint_ = nullptr;

	QLabel *tiktokStatus_ = nullptr;
	QLineEdit *tiktokCookie_ = nullptr;
	QPushButton *tiktokLoginBtn_ = nullptr;
	QComboBox *topic_ = nullptr;
	QPushButton *loadTopicsBtn_ = nullptr;
	bool topicsAutoLoaded_ = false;
};

} // namespace ms
