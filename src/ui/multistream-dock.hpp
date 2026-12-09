#pragma once

#include "../config.hpp"
#include "../stream-engine.hpp"
#include "../tiktok/tiktok-live.hpp"

#include <obs-frontend-api.h>
#include <QFrame>
#include <map>
#include <memory>
#include <string>

class QVBoxLayout;
class QLabel;
class QPushButton;
class QToolButton;

namespace ms {

class MultiStreamDock : public QFrame {
	Q_OBJECT
public:
	explicit MultiStreamDock(QWidget *parent = nullptr);
	~MultiStreamDock() override;

	static void register_dock();
	static void unregister_dock();
	// Persist the dock's current visibility just before OBS shuts down.
	static void prepare_shutdown();

private:
	struct Row {
		QWidget *widget = nullptr;
		QToolButton *enable = nullptr;
		QLabel *dot = nullptr; // live-state indicator
		QPushButton *startStop = nullptr;
	};

	void rebuild();
	void addChannel();
	void editChannel(const std::string &id);
	void deleteChannel(const std::string &id);
	void toggleChannel(const std::string &id, bool enabled);
	void startChannel(const std::string &id);
	void stopChannel(const std::string &id);
	void startAllEnabled();
	void openGoLive();
	void pushMainMetadata(); // set the OBS main-output platform's title/cat
	void stopAll();

	void onStatus(const std::string &id, ChannelState st,
		      const std::string &msg);
	void refreshHeader();
	QString titleForChannel(const Channel &ch) const;

	// OBS frontend events: stop relay channels when OBS leaves live.
	static void on_frontend_event(enum obs_frontend_event event, void *data);
	void onObsStreamingStarted();
	void onObsStreamingStopped();

	MultiStreamConfig cfg_;
	std::unique_ptr<StreamEngine> engine_;
	std::map<std::string, std::unique_ptr<tiktok::Live>> tiktok_;
	std::map<std::string, Row> rows_;

	QVBoxLayout *listLayout_ = nullptr;
	QLabel *verticalBadge_ = nullptr;
	QPushButton *stopAllBtn_ = nullptr;
	bool vertical_available_ = false;
};

} // namespace ms
