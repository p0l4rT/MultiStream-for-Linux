#include "oauth-connect.hpp"
#include "../i18n.hpp"
#include "../twitch/twitch.hpp"
#include "../kick/kick.hpp"

#include <QWidget>
#include <QApplication>
#include <QPointer>
#include <QMetaObject>
#include <QDesktopServices>
#include <QUrl>
#include <QTcpServer>
#include <QTcpSocket>
#include <QHostAddress>
#include <QByteArray>
#include <QStringList>
#include <QDialog>
#include <QFormLayout>
#include <QLineEdit>
#include <QLabel>
#include <QDialogButtonBox>
#include <QMessageBox>

#include <thread>

namespace ms {

void connect_twitch(QWidget *guard_, const std::string &accountId,
		    std::function<void(QString)> progress,
		    std::function<void(bool, QString)> done)
{
	progress(T("Dlg.TwitchStarting"));
	QPointer<QWidget> guard(guard_);
	std::string acc = accountId;
	std::thread([guard, acc, progress, done]() {
		twitch::Account a(acc);
		twitch::DeviceCode dc = a.begin_device();
		if (dc.user_code.empty()) {
			QString e = QString::fromStdString(
				dc.error.empty() ? "No se pudo iniciar el login"
						 : dc.error);
			QMetaObject::invokeMethod(
				qApp, [guard, done, e]() {
					if (guard)
						done(false, e);
				}, Qt::QueuedConnection);
			return;
		}
		QString uri = QString::fromStdString(dc.verification_uri);
		QString code = QString::fromStdString(dc.user_code);
		QMetaObject::invokeMethod(
			qApp, [guard, progress, uri, code]() {
				if (!guard)
					return;
				if (!uri.isEmpty())
					QDesktopServices::openUrl(QUrl(uri));
				progress(T("Dlg.TwitchEnterCode")
						 .arg(code)
						 .arg(uri));
			}, Qt::QueuedConnection);

		std::string err;
		bool ok = a.poll_device(dc, []() { return false; }, err);
		QString qerr = QString::fromStdString(err);
		QMetaObject::invokeMethod(
			qApp, [guard, done, ok, qerr]() {
				if (guard)
					done(ok, qerr);
			}, Qt::QueuedConnection);
	}).detach();
}

void connect_kick(QWidget *parent, const std::string &accountId,
		  std::function<void(QString)> progress,
		  std::function<void(bool, QString)> done)
{
	kick::AuthStart start = kick::begin_auth();
	if (!start.error.empty()) {
		done(false, QString::fromStdString(start.error));
		return;
	}
	auto *server = new QTcpServer(parent);
	if (!server->listen(QHostAddress::LocalHost, 3474)) {
		server->deleteLater();
		done(false, T("Dlg.KickPortBusy"));
		return;
	}
	progress(T("Dlg.KickWaiting"));

	const std::string verifier = start.verifier;
	const std::string expState = start.state;
	const std::string acc = accountId;
	QPointer<QWidget> guard(parent);

	QObject::connect(
		server, &QTcpServer::newConnection, parent,
		[server, verifier, expState, acc, progress, done, guard]() {
			QTcpSocket *sock = server->nextPendingConnection();
			if (!sock)
				return;
			QObject::connect(
				sock, &QTcpSocket::readyRead, sock,
				[server, sock, verifier, expState, acc,
				 progress, done, guard]() {
					QByteArray raw = sock->readAll();
					QString line = QString::fromUtf8(raw)
							       .section("\r\n", 0, 0);
					QString path = line.section(' ', 1, 1);
					QString code, state;
					int q = path.indexOf('?');
					if (q >= 0) {
						const QStringList parts =
							path.mid(q + 1).split('&');
						for (const QString &p : parts) {
							if (p.startsWith("code="))
								code = QUrl::fromPercentEncoding(
									p.mid(5).toUtf8());
							else if (p.startsWith("state="))
								state = QUrl::fromPercentEncoding(
									p.mid(6).toUtf8());
						}
					}
					QByteArray page =
						"<html><body style='font-family:"
						"sans-serif;text-align:center;"
						"padding-top:40px'><h2>Kick "
						"conectado</h2><p>Ya puedes "
						"volver a OBS.</p></body></html>";
					QByteArray resp =
						"HTTP/1.1 200 OK\r\nContent-Type:"
						" text/html; charset=utf-8\r\n"
						"Content-Length: " +
						QByteArray::number(page.size()) +
						"\r\nConnection: close\r\n\r\n" +
						page;
					sock->write(resp);
					sock->flush();
					sock->disconnectFromHost();
					server->close();
					server->deleteLater();

					if (code.isEmpty() ||
					    state.toStdString() != expState) {
						if (guard)
							done(false,
							     T("Dlg.KickAuthFailed"));
						return;
					}
					if (guard)
						progress(T("Dlg.KickExchanging"));

					std::string codeStr = code.toStdString();
					std::thread([guard, acc, codeStr,
						     verifier, done]() {
						kick::Account a(acc);
						std::string err;
						bool ok = a.exchange_code(
							codeStr, verifier, err);
						QString qerr =
							QString::fromStdString(err);
						QMetaObject::invokeMethod(
							qApp,
							[guard, done, ok,
							 qerr]() {
								if (guard)
									done(ok,
									     qerr);
							},
							Qt::QueuedConnection);
					}).detach();
				});
		});

	QDesktopServices::openUrl(
		QUrl(QString::fromStdString(start.authorize_url)));
}

bool edit_kick_credentials(QWidget *parent)
{
	kick::AppCreds cur = kick::load_app_creds();

	QDialog d(parent);
	d.setWindowTitle(T("Kick.CredsTitle"));
	d.setMinimumWidth(420);
	auto *form = new QFormLayout(&d);

	auto *info = new QLabel(T("Kick.CredsInfo"), &d);
	info->setWordWrap(true);
	info->setOpenExternalLinks(true);
	form->addRow(info);

	auto *idEdit = new QLineEdit(QString::fromStdString(cur.client_id), &d);
	idEdit->setPlaceholderText("01ABC...");
	form->addRow(T("Kick.ClientId"), idEdit);

	auto *secEdit =
		new QLineEdit(QString::fromStdString(cur.client_secret), &d);
	secEdit->setEchoMode(QLineEdit::Password);
	secEdit->setPlaceholderText(T("Kick.ClientSecretPh"));
	form->addRow(T("Kick.ClientSecret"), secEdit);

	auto *redir = new QLabel("<code>http://localhost:3474/callback</code>",
				 &d);
	redir->setTextInteractionFlags(Qt::TextSelectableByMouse);
	redir->setToolTip(T("Kick.RedirectHelp"));
	form->addRow(T("Kick.Redirect") + "  ⓘ", redir);

	auto *bb = new QDialogButtonBox(
		QDialogButtonBox::Save | QDialogButtonBox::Cancel, &d);
	form->addRow(bb);
	QObject::connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
	QObject::connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);

	if (d.exec() != QDialog::Accepted)
		return false;

	QString id = idEdit->text().trimmed();
	QString sec = secEdit->text().trimmed();
	if (id.isEmpty() || sec.isEmpty()) {
		QMessageBox::warning(parent, "Kick", T("Kick.CredsIncomplete"));
		return false;
	}
	std::string err;
	if (!kick::save_app_creds(id.toStdString(), sec.toStdString(), err)) {
		QMessageBox::warning(parent, "Kick",
				     QString::fromStdString(err));
		return false;
	}
	return true;
}

} // namespace ms
