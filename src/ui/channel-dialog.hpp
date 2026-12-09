#pragma once

#include "config.hpp"

#include <QDialog>
#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class QLineEdit;
class QComboBox;
class QCheckBox;
class QStackedWidget;
class QLabel;
class QPushButton;
class QGroupBox;
class QTcpServer;

namespace ms {

// Add/edit a single channel: platform, name, canvas (H/V), and either a
// manual server+key or the TikTok LIVE Studio session.
class ChannelDialog : public QDialog {
	Q_OBJECT
public:
	ChannelDialog(Channel channel, bool vertical_available, QWidget *parent);
	~ChannelDialog() override;

	Channel result() const { return channel_; }

private slots:
	void onPlatformChanged(int index);
	void onModeChanged();
	void onConnectTikTok();      // embedded one-click login
	void onSavePastedTikTok();   // manual paste fallback
	void onLoadTopics();         // fetch TikTok topic list
	void onConnectTwitch();      // Twitch device-code login
	void onConnectKick();        // Kick OAuth (PKCE) login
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
	void refreshTwitchStatus();     // paint the Twitch connect button/label
	void refreshKickStatus();       // paint the Kick connect button/label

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

	// Twitch stream-data section (shown only for the Twitch platform).
	QGroupBox *twitchBox_ = nullptr;
	QLabel *twitchStatus_ = nullptr;
	QPushButton *twitchConnectBtn_ = nullptr;
	QLineEdit *twitchTitle_ = nullptr;
	QLineEdit *twitchCategory_ = nullptr;
	std::shared_ptr<std::atomic<bool>> twitchCancel_;

	// Kick connection section (shown only for the Kick platform).
	QGroupBox *kickBox_ = nullptr;
	QLabel *kickStatus_ = nullptr;
	QPushButton *kickConnectBtn_ = nullptr;
	QTcpServer *kickServer_ = nullptr; // loopback catcher for the redirect
	std::string kickVerifier_;
	std::string kickState_;
};

} // namespace ms
