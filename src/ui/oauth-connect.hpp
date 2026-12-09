#pragma once

#include <QString>
#include <functional>
#include <string>

class QWidget;

namespace ms {

// Reusable OAuth connect flows, callable from any dialog. `progress` posts a
// status string (e.g. the device code / "authorize in your browser"); `done`
// fires once with ok + an error message. Both run on the GUI thread and are
// skipped if the parent/guard has been destroyed.

// Twitch device-code flow. `guard` ties callbacks to a live object.
void connect_twitch(QWidget *guard, const std::string &accountId,
		    std::function<void(QString)> progress,
		    std::function<void(bool, QString)> done);

// Kick authorization-code + PKCE flow. `parent` owns the loopback server.
void connect_kick(QWidget *parent, const std::string &accountId,
		  std::function<void(QString)> progress,
		  std::function<void(bool, QString)> done);

// Modal form to enter/save the Kick Client ID + Client Secret (written to the
// local kick-app.json). Returns true if the user saved valid credentials.
bool edit_kick_credentials(QWidget *parent);

} // namespace ms
