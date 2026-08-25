// SPDX-FileCopyrightText: Estonian Information System Authority
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "Application.h"

#include "Common.h"
#include "Configuration.h"
#include "CDocSupport.h"
#include "MainWindow.h"
#include "QCryptoBackend.h"
#include "QSmartCard.h"
#include "DigiDoc.h"
#include "Settings.h"
#ifdef Q_OS_MACOS
#include "MacMenuBar.h"
#else
class MacMenuBar {};
#endif
#include "TokenData.h"
#include "Utils.h"
#include "dialogs/FileDialog.h"
#include "dialogs/FirstRun.h"
#include "dialogs/SettingsDialog.h"
#include "dialogs/WaitDialog.h"
#include "dialogs/WarningDialog.h"
#include "effects/Overlay.h"

#include <algorithm>
#include <array>
#include <optional>

#include <digidocpp/Container.h>
#include <digidocpp/XmlConf.h>
#include <digidocpp/crypto/X509Cert.h>

#include <QAction>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QLockFile>
#include <QtCore/QLoggingCategory>
#include <QtCore/QMutex>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QTimer>
#include <QtCore/QTranslator>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>
#include <QtCore/QVersionNumber>
#include <QtCore/QXmlStreamReader>
#include <QtGui/QDesktopServices>
#include <QtGui/QFileOpenEvent>
#include <QtGui/QFontDatabase>
#include <QtGui/QScreen>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QSslCertificate>
#include <QtNetwork/QSslConfiguration>
#include <QtNetwork/QSslSocket>
#include <QtWidgets/QAccessibleWidget>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QProgressDialog>
#include <QtWidgets/QToolTip>

#ifdef Q_OS_WIN32
#include <qt_windows.h>
#endif

using namespace std::chrono;

static auto& applicationLog()
{
	static struct {
		QRecursiveMutex mutex;
		QFile file;
	} log;
	return log;
}

class DigidocConf final: public digidoc::XmlConfCurrent
{
public:
	explicit DigidocConf(bool debugLogging)
	{
		enableLog(debugLogging);
		Settings::LIBDIGIDOCPP_DEBUG.registerCallback([this](const bool &value) { enableLog(value); });
#ifdef Q_OS_MACOS
		if(Settings::PROXY_HOST.isSet() || Settings::PROXY_PORT.isSet()
			|| Settings::PROXY_USER.isSet() || Settings::PROXY_PASS.isSet())
		{
			if(Application::setProxyCredentials({Settings::PROXY_HOST, Settings::PROXY_PORT,
				Settings::PROXY_USER, Settings::PROXY_PASS}))
			{
				Settings::PROXY_HOST.clear();
				Settings::PROXY_PORT.clear();
				Settings::PROXY_USER.clear();
				Settings::PROXY_PASS.clear();
			}
		}
#endif
#ifndef Q_OS_DARWIN
		setTSLOnlineDigest(true);
#endif
#ifdef CONFIG_URL
		reload();
		Configuration::connect(qApp->conf(), &Configuration::finished, [](bool changed, const QString & /*error*/){
			if(changed)
				reload();
		});
#endif
		SettingsDialog::loadProxy(this);
	}

	int logLevel() const final
	{
		return log.has_value() ? 4 : digidoc::XmlConfCurrent::logLevel();
	}

	std::string logFile() const final
	{
		return log.or_else([this] { return make_optional(digidoc::XmlConfCurrent::logFile()); }).value();
	}

	std::string proxyHost() const final
	{
#ifdef Q_OS_MACOS
		if(Settings::PROXY_CONFIG == Settings::ProxyManual)
			if(const auto credentials = Application::proxyCredentials())
				return credentials->host.toStdString();
#endif
		return proxyConf(&QNetworkProxy::hostName,
			Settings::PROXY_HOST, [this] { return digidoc::XmlConfCurrent::proxyHost(); });
	}

	std::string proxyPort() const final
	{
#ifdef Q_OS_MACOS
		if(Settings::PROXY_CONFIG == Settings::ProxyManual)
			if(const auto credentials = Application::proxyCredentials())
				return credentials->port.toStdString();
#endif
		return proxyConf([](const QNetworkProxy &systemProxy) { return QString::number(systemProxy.port()); },
			Settings::PROXY_PORT, [this] { return digidoc::XmlConfCurrent::proxyPort(); });
	}

	std::string proxyUser() const final
	{
#ifdef Q_OS_MACOS
		if(Settings::PROXY_CONFIG == Settings::ProxyManual)
			if(const auto credentials = Application::proxyCredentials())
				return credentials->user.toStdString();
#endif
		return proxyConf(&QNetworkProxy::user,
			Settings::PROXY_USER, [this] { return digidoc::XmlConfCurrent::proxyUser(); });
	}

	std::string proxyPass() const final
	{
#ifdef Q_OS_MACOS
		if(Settings::PROXY_CONFIG == Settings::ProxyManual)
			if(const auto credentials = Application::proxyCredentials())
				return credentials->password.toStdString();
#endif
		return proxyConf(&QNetworkProxy::password,
			Settings::PROXY_PASS, [this] { return digidoc::XmlConfCurrent::proxyPass(); });
	}

#ifdef Q_OS_MACOS
	std::string TSLCache() const final
	{
		return Application::groupContainerPath().toStdString();
	}
#endif

	std::vector<digidoc::X509Cert> TSCerts() const final
	{
		std::vector<digidoc::X509Cert> list = toCerts(QLatin1String("CERT-BUNDLE"));
		if(digidoc::X509Cert cert = toCert(fromBase64(Settings::TSA_CERT)))
			list.push_back(std::move(cert));
		list.emplace_back(); // Make sure that TSA cert pinning is enabled
		return list;
	}

	std::string TSUrl() const final
	{
		return valueUserScope(Settings::TSA_URL_CUSTOM, Settings::TSA_URL, digidoc::XmlConfCurrent::TSUrl());
	}

	std::vector<digidoc::X509Cert> TSCertsArchive() const final
	{
		if(digidoc::X509Cert cert = toCert(fromBase64(Settings::TSA_CERT_ARCHIVE)))
		{
			std::vector<digidoc::X509Cert> list = toCerts(QLatin1String("CERT-BUNDLE"));
			list.push_back(std::move(cert));
			list.emplace_back(); // Make sure that TSA cert pinning is enabled
			return list;
		}
		return TSCerts();
	}

	std::string TSUrlArchive() const final
	{
		if(std::string url = Settings::TSA_URL_ARCHIVE; Settings::TSA_URL_CUSTOM && !url.empty())
			return url;
		if(auto value = Application::confValue(Settings::TSA_URL_ARCHIVE.KEY); value.isString())
		{
			if(std::string url = value.toString().toStdString(); !url.empty())
				return url;
		}
		if(std::string url = digidoc::XmlConfCurrent::TSUrlArchive();
			!url.empty() && url != digidoc::XmlConfCurrent::TSUrl())
			return url;
		return TSUrl();
	}

	std::string TSLUrl() const final
	{ return valueSystemScope(QLatin1String("TSL-URL"), digidoc::XmlConfCurrent::TSLUrl()); }
	std::vector<digidoc::X509Cert> TSLCerts() const final
	{
		std::vector<digidoc::X509Cert> tslcerts = toCerts(QLatin1String("TSL-CERTS"));
		return tslcerts.empty() ? digidoc::XmlConfCurrent::TSLCerts() : std::move(tslcerts);
	}

	digidoc::X509Cert verifyServiceCert() const final
	{
		QByteArray cert = fromBase64(Settings::SIVA_CERT);
		return cert.isEmpty() ? digidoc::XmlConfCurrent::verifyServiceCert() : toCert(cert);
	}
	std::vector<digidoc::X509Cert> verifyServiceCerts() const final
	{
		std::vector<digidoc::X509Cert> list = toCerts(QLatin1String("CERT-BUNDLE"));
		if(digidoc::X509Cert cert = verifyServiceCert())
			list.push_back(std::move(cert));
		list.emplace_back(); // Make sure that TSA cert pinning is enabled
		return list;
	}
	std::string verifyServiceUri() const final
	{
		return valueUserScope(Settings::SIVA_URL_CUSTOM, Settings::SIVA_URL, digidoc::XmlConfCurrent::verifyServiceUri());
	}

	bool TSLAllowExpired() const final
	{
		if(static std::atomic_bool isShown(false); !isShown.exchange(true))
		{
			dispatchToMain([] {
				WarningDialog::create()
					->withTitle(Application::tr("The renewal of Trust Service status List has failed"))
					->withRichText(Application::tr(
						"Trust Service status List is used for digital signature validation. "
						"Please check your internet connection and make sure you have the latest ID-software version "
						"installed. An expired Trust Service List (TSL) will be used for signature validation. "
						"<a href=\"https://www.id.ee/en/article/digidoc4-message-updating-the-list-of-trusted-certificates-was-unsuccessful/\">Additional information</a>"))
					->open();
			});
		}
		return true;
	}

private:
#ifdef CONFIG_URL
	static void reload()
	{
		if(Settings::TSA_URL == Application::confValue(Settings::TSA_URL.KEY).toString())
			Settings::TSA_URL.clear(); // Cleanup user conf if it is default url
		if(Settings::TSA_URL_ARCHIVE == Application::confValue(Settings::TSA_URL_ARCHIVE.KEY).toString())
			Settings::TSA_URL_ARCHIVE.clear(); // Cleanup user conf if it is default url
	}
#endif

	void enableLog(bool enable)
	{
		if(enable) {
			QString path = FileDialog::logPath(QStringLiteral("libdigidocpp.log"));
			if(QFile f; FileDialog::openLogFile(f, path))
				log = path.toStdString();
			else
				log.reset();
			DDCDocLogger::setLogLevel(libcdoc::LEVEL_DEBUG);
		} else {
			log.reset();
			DDCDocLogger::setLogLevel(libcdoc::LEVEL_WARNING);
		}
	}

	template<class T>
	static std::string valueSystemScope(const T &key, std::string &&defaultValue)
	{
		if(auto value = Application::confValue(key); value.isString())
			return value.toString().toStdString();
		return std::move(defaultValue);
	}

	template<typename Option>
	static std::string valueUserScope(bool custom, const Option &option, std::string &&defaultValue)
	{
		return custom && option.isSet() ? option : valueSystemScope(option.KEY, std::move(defaultValue));
	}

	template<typename System, typename Config, class Option>
	static std::string proxyConf(System &&system, const Option &option, Config &&config)
	{
		switch(Settings::PROXY_CONFIG)
		{
		case Settings::ProxyNone: return {};
		case Settings::ProxySystem: return std::invoke(system, [] {
				for(const QNetworkProxy &proxy: QNetworkProxyFactory::systemProxyForQuery())
				{
					if(proxy.type() == QNetworkProxy::HttpProxy)
						return proxy;
				}
				return QNetworkProxy{};
			}()).toStdString();
		default: return option.isSet() ? option : config();
		}
	}

	template<class T>
	static QByteArray fromBase64(const T &data)
	{
		if constexpr (std::is_convertible_v<T, QByteArray>)
			return QByteArray::fromBase64(data);
		else
			return QByteArray::fromBase64(data.toString().toLatin1());
	}

	static digidoc::X509Cert toCert(const QByteArray &der)
	{
		return digidoc::X509Cert((const unsigned char*)der.constData(), size_t(der.size()));
	}

	static std::vector<digidoc::X509Cert> toCerts(QLatin1String key)
	{
		std::vector<digidoc::X509Cert> certs;
		for(const auto list = Application::confValue(key).toArray(); auto cert: list)
		{
			if(QByteArray der = fromBase64(cert); !der.isEmpty())
				certs.emplace_back((const unsigned char*)der.constData(), size_t(der.size()));
		}
		return certs;
	}

	std::optional<std::string> log;
};

struct Application::Private
{
	Configuration *conf {};
	QAction		*closeAction {}, *newClientAction {}, *helpAction {};
	std::unique_ptr<MacMenuBar> bar;
	QCryptoManager	*cryptoManager {};

	QTranslator	appTranslator, qtTranslator;
	QString		lang;
	QTimer		lastWindowTimer;
	std::unique_ptr<QLockFile> lockFile;
	volatile bool ready = false;

	~Private() {
		delete cryptoManager;
	}
};

Application::Application( int &argc, char **argv )
	: QApplication(argc, argv)
	, d(new Private)
{
	setApplicationName(QStringLiteral("qdigidoc4"));
	setApplicationVersion(QStringLiteral(VERSION_STR));
	setDesktopFileName("ee.ria.qdigidoc4");
	setOrganizationDomain(QStringLiteral("ria.ee"));
	setOrganizationName(QStringLiteral("RIA"));
	setWindowIcon(QIcon(QStringLiteral(":/images/Icon.svg")));
	const bool debugLogging = Settings::LIBDIGIDOCPP_DEBUG;
	Settings::LIBDIGIDOCPP_DEBUG = false;
	const bool logFile = debugLogging && FileDialog::openLogFile(applicationLog().file,
		FileDialog::logPath(QStringLiteral("%1.log").arg(applicationName())));
#ifdef NDEBUG
	if(logFile)
#endif
		QLoggingCategory::setFilterRules(QStringLiteral(
			"qdigidoc4.*.debug=true\n"
			"qdigidoc4.*.info=true\n"
			"qdigidoc4.pcsc.debug=false\n"
			"qdigidoc4.pcsc.apdu.debug=false"));
	if(logFile)
		qInstallMessageHandler(msgHandler);

#ifdef Q_OS_WIN
	AllowSetForegroundWindow( ASFW_ANY );
#ifdef NDEBUG
	setLibraryPaths({ applicationDirPath() });
#endif
#elifdef Q_OS_MACOS
	qputenv("OPENSSL_CONF", applicationDirPath().toUtf8() + "../Resources/openssl.cnf");
#ifdef NDEBUG
	setLibraryPaths({ applicationDirPath() + "/../PlugIns" });
#endif
#endif

	QStringList args = arguments();
	args.removeFirst();
#ifndef Q_OS_MACOS
	d->lockFile = Common::acquireInstanceLock(args);
	if(!d->lockFile)
		return;
	if(!Common::startLocalServer(this, [this](const QStringList &msg) {
		QStringList params;
		params.reserve(msg.size());
		for(const QString &param: msg)
		{
			QUrl url(param, QUrl::StrictMode);
			params.append(param != QLatin1String("-crypto") && !url.toLocalFile().isEmpty() ? url.toLocalFile() : param);
		}
		parseArgs(std::move(params));
	}))
		qWarning() << "Failed to start local server for activation messages";
#endif

	QPalette p = palette();
	p.setBrush(QPalette::Link, QBrush("#2F70B6"));
	p.setBrush(QPalette::LinkVisited, QBrush("#2F70B6"));
	setPalette(p);
	setStyleSheet(QStringLiteral(
		"QDialogButtonBox { dialogbuttonbox-buttons-have-icons: 0; }\n"));
	QNetworkProxyFactory::setUseSystemConfiguration(true);
	QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/Roboto-Bold.ttf"));
	QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/Roboto-Regular.ttf"));
	QFont f(QStringLiteral("Roboto, Helvetica"));
	f.setPixelSize(14);
	QToolTip::setFont(f);

#ifdef CONFIG_URL
	d->conf = new Configuration(this);
	QMetaObject::invokeMethod(this, [this] {
		auto lessThanVersion = [](QLatin1String key) {
			return QVersionNumber::fromString(applicationVersion()) <
				QVersionNumber::fromString(confValue(key).toString());
		};
		WarningDialog *dlg{};
		if(lessThanVersion(QLatin1String("QDIGIDOC4-UNSUPPORTED")))
		{
			dlg = WarningDialog::create()
				->withTitle(tr("This version of ID-software on your computer is unsupported"))
				->withRichText(tr("DigiDoc4 Client cannot be used until you update ID-software. "
					"Install new ID-software from <a href=\"https://www.id.ee/en/article/install-id-software/\">www.id.ee</a>. "
					"macOS users can download the latest ID-software version from the "
					"<a href=\"https://itunes.apple.com/ee/developer/ria/id556524921?mt=12\">Mac App Store</a>."));
			connect(dlg, &WarningDialog::finished, this, &Application::quit);
		}
		else if(lessThanVersion(QLatin1String("QDIGIDOC4-SUPPORTED")))
		{
			dlg = WarningDialog::create()
				->withTitle(tr("Your ID-software has expired"))
				->withRichText(tr("To download the latest software version, go to the "
					"<a href=\"https://www.id.ee/en/article/install-id-software/\">id.ee</a> website. "
					"macOS users can download the latest ID-software version from the "
					"<a href=\"https://itunes.apple.com/ee/developer/ria/id556524921?mt=12\">Mac App Store</a>."));
		}
		connect(d->conf, &Configuration::finished, this, [lessThanVersion](bool changed, const QString &){
			if(changed && lessThanVersion(QLatin1String("QDIGIDOC4-LATEST")))
			{
				auto *dlg = WarningDialog::create(activeWindow())
					->withTitle(tr("An ID-software update has been found"))
					->withRichText(tr("To download the update, go to the "
						"<a href=\"https://www.id.ee/en/article/install-id-software/\">id.ee</a> website. "
						"macOS users can download the update from the "
						"<a href=\"https://itunes.apple.com/ee/developer/ria/id556524921?mt=12\">Mac App Store</a>."));
				new Overlay(dlg, activeWindow());
				dlg->exec();
			}
		});
		if(dlg)
		{
#ifdef Q_OS_WIN
			dlg->addButton(tr("Start downloading"), QMessageBox::Ok);
			connect(dlg, &WarningDialog::accepted, this, [] {
				QString path = QApplication::applicationDirPath() + QLatin1String("/id-updater.exe");
				if (QFile::exists(path))
					QProcess::startDetached(path, {});
			});
#endif
			dlg->open();
		}
	}, Qt::QueuedConnection);
#endif

	qRegisterMetaType<TokenData>("TokenData");
	qRegisterMetaType<QSmartCardData>("QSmartCardData");
	qRegisterMetaType<QEventLoop*>("QEventLoop*");
	QDesktopServices::setUrlHandler(QStringLiteral("browse"), this, "browse");
	QDesktopServices::setUrlHandler(QStringLiteral("mailto"), this, "mailTo");
	QAccessible::installFactory([](const QString &classname, QObject *object) -> QAccessibleInterface* {
		if (classname == QLatin1String("QSvgWidget") && object && object->isWidgetType())
			return new QAccessibleWidget(qobject_cast<QWidget *>(object), QAccessible::StaticText);
		return {};
	});

	installTranslator( &d->appTranslator );
	installTranslator( &d->qtTranslator );
	loadTranslation(Settings::LANGUAGE);

	// Clear obsolete registriy settings
	Settings::CDOC2_NOTIFICATION.clear();
	Settings::MOBILEID_ORDER.clear();
#ifndef Q_OS_DARWIN
	Settings::DEFAULT_DIR.clear();
#endif

	// Actions
	d->closeAction = new QAction( tr("Close Window"), this );
	d->closeAction->setShortcut(Qt::CTRL | Qt::Key_W);
	connect(d->closeAction, &QAction::triggered, this, &Application::closeWindow);
	d->newClientAction = new QAction( tr("New Window"), this );
	d->newClientAction->setShortcut(Qt::CTRL | Qt::Key_N);
	connect(d->newClientAction, &QAction::triggered, this, []{ showClient({}, false, false, true); });

	// This is needed to release application from memory (Windows)
	setQuitOnLastWindowClosed( true );
	d->lastWindowTimer.setSingleShot(true);
	connect(&d->lastWindowTimer, &QTimer::timeout, this, []{ if(topLevelWindows().isEmpty()) quit(); });
	connect(this, &Application::lastWindowClosed, this, [&]{ d->lastWindowTimer.start(10s); });

#ifdef Q_OS_MACOS
	initMacServices();
	d->bar = std::make_unique<MacMenuBar>();
	d->bar->fileMenu()->addAction( d->newClientAction );
	d->bar->fileMenu()->addAction( d->closeAction );
	d->bar->dockMenu()->addAction( d->newClientAction );
	d->helpAction = d->bar->helpMenu()->addAction(tr("DigiDoc4 Client Help"), this, &Application::openHelp);
#endif

	DDCDocLogger::setUpLogger(FileDialog::logPath(QStringLiteral("libcdoc.log")));
	try
	{
		digidoc::Conf::init(new DigidocConf(debugLogging));
		d->cryptoManager = new QCryptoManager();
		updateTSLCache(QDateTime::currentDateTimeUtc().addDays(-7));

		digidoc::initialize(applicationName().toUtf8().constData(), QStringLiteral("%1/%2 (%3)")
			.arg(applicationName(), applicationVersion(), Common::applicationOs()).toUtf8().constData(),
			[](const digidoc::Exception *ex) {
				qInfo() << "TSL loading finished";
				Q_EMIT qApp->TSLLoadingFinished();
				qApp->d->ready = true;
				if(ex)
					dispatchToMain(showWarning, tr("Failed to initalize."), *ex);
			}
		);
	}
	catch( const digidoc::Exception &e )
	{
		showWarning( tr("Failed to initalize."), e );
		setQuitOnLastWindowClosed( true );
		return;
	}

	QMetaObject::invokeMethod(this, [this] {
		auto showSslWarning = [this] {
			if(QSslSocket::supportsSsl())
				return;
			WarningDialog::create()
				->withTitle(tr("Secure network support is unavailable"))
				->withText(tr("DigiDoc4 Client could not load a compatible TLS library. "
					"Mobile-ID, Smart-ID, configuration updates, and other online services may not work. "
					"Check for conflicting OpenSSL installations or reinstall ID-software."))
				->withDetails(QStringLiteral("Qt (%1)\nOpenSSL build (%2)\nOpenSSL current (%3)")
					.arg(QString::fromLatin1(qVersion()), QSslSocket::sslLibraryBuildVersionString(),
						QSslSocket::sslLibraryVersionString()))
				->open();
		};
		auto showPluginWarning = [this, showSslWarning] {
#ifdef Q_OS_MACOS
			if(!Settings::PLUGINS.isSet())
			{
				auto *dlg = WarningDialog::create()
					->withText(tr("In order to authenticate and sign in e-services with an ID-card you need to install the web browser components."))
					->setCancelText(tr("Ignore forever"))
					->addButton(tr("Remind later"), QMessageBox::Ignore)
					->addButton(tr("Install"), QMessageBox::Open);
				connect(dlg, &WarningDialog::finished, this, [showSslWarning](int result) {
					switch(result)
					{
					case QMessageBox::Open: QDesktopServices::openUrl(tr("https://www.id.ee/en/article/install-id-software/")); break;
					case QMessageBox::Ignore: break;
					default: Settings::PLUGINS = QStringLiteral("ignore");
					}
					showSslWarning();
				});
				dlg->open();
				return;
			}
#endif
			showSslWarning();
		};
		if(Settings::SHOW_INTRO)
		{
			Settings::SHOW_INTRO = false;
			auto *dlg = new FirstRun(mainWindow());
			connect(dlg, &FirstRun::langChanged, this, &Application::loadTranslation);
			connect(dlg, &FirstRun::finished, this, showPluginWarning);
			dlg->open();
		}
		else
			showPluginWarning();
	}, Qt::QueuedConnection);

	if( !args.isEmpty() || topLevelWindows().isEmpty() )
		parseArgs(std::move(args));
}

Application::~Application()
{
	for(QWidget *top: topLevelWidgets())
		top->close();

#ifndef Q_OS_MACOS
	if(!d->lockFile)
	{
		delete d;
		return;
	}
#endif
	QEventLoop e;
	connect(this, &Application::TSLLoadingFinished, &e, &QEventLoop::quit);
	if( !d->ready )
		e.exec();
	delete d;
	d = nullptr;
	digidoc::terminate();

	QDesktopServices::unsetUrlHandler(QStringLiteral("browse"));
	QDesktopServices::unsetUrlHandler(QStringLiteral("mailto"));

	if(property("restart").toBool())
	{
		QStringList args = arguments();
		args.removeFirst();
		QProcess::startDetached(applicationFilePath(), args);
	}
}

#ifndef Q_OS_MACOS
void Application::addRecent( const QString & ) {}
#endif

void Application::browse( const QUrl &url )
{
	QUrl u = url;
	u.setScheme(QStringLiteral("file"));
#ifdef Q_OS_WIN
	if(QProcess::startDetached(QStringLiteral("explorer"), {QStringLiteral("/select,"), QDir::toNativeSeparators(u.toLocalFile())}))
		return;
#elifdef Q_OS_MACOS
	if(QProcess::startDetached(QStringLiteral("open"), {QStringLiteral("-R"), u.toLocalFile()}))
		return;
#endif
	QDesktopServices::openUrl( QUrl::fromLocalFile( QFileInfo( u.toLocalFile() ).absolutePath() ) );
}

void Application::closeWindow()
{
#ifndef Q_OS_MACOS
	if(auto *w = qobject_cast<MainWindow*>(activeWindow()))
		w->close();
	else
#endif
	if(auto *d = qobject_cast<QDialog*>(activeWindow()))
		d->reject();
	else if(QWidget *w = activeWindow())
		w->close();
}

Configuration* Application::conf()
{
	return d->conf;
}

template<class T>
QJsonValue Application::confValue(const T &key)
{
#ifdef CONFIG_URL
	return qApp->conf()->object().value(key);
#else
	Q_UNUSED(key)
	return {};
#endif
}

template QJsonValue Application::confValue<QString>(const QString &key);
template QJsonValue Application::confValue<QLatin1String>(const QLatin1String &key);

QVariant Application::confValue( ConfParameter parameter, const QVariant &value )
{
	auto *i = static_cast<DigidocConf*>(digidoc::Conf::instance());

	QByteArray r;
	switch( parameter )
	{
	case SiVaUrl: r = i->verifyServiceUri().c_str(); break;
	case TSAUrl: r = i->TSUrl().c_str(); break;
	case TSAUrlArchive: r = i->TSUrlArchive().c_str(); break;
	case TSLUrl: r = i->TSLUrl().c_str(); break;
	case TSLCache: r = i->TSLCache().c_str(); break;
	case TSLCerts:
	{
		QList<QSslCertificate> list;
		for(const digidoc::X509Cert &cert: i->TSLCerts())
		{
			if(std::vector<unsigned char> v = cert; !v.empty())
				list.append(QSslCertificate(QByteArray::fromRawData((const char*)v.data(), int(v.size())), QSsl::Der));
		}
		return QVariant::fromValue(list);
	}
	}
	return r.isEmpty() ? value.toString() : QString::fromUtf8( r );
}

bool Application::event(QEvent *event)
{
	if(event->type() == QEvent::FileOpen)
	{
		QString fileName = static_cast<QFileOpenEvent*>(event)->file().normalized(QString::NormalizationForm_C);
#if QT_VERSION < QT_VERSION_CHECK(6, 5, 0)
		QMetaObject::invokeMethod(this, [&fileName] { parseArgs({fileName}); });
#else
		QMetaObject::invokeMethod(this, qOverload<QStringList>(&Application::parseArgs), QStringList(fileName));
#endif
		return true;
	}
	return QApplication::event(event);
}

bool Application::isContainerExtension(QStringView suffix)
{
	static constexpr std::array extensions {
		QLatin1String("asice"), QLatin1String("sce"),
		QLatin1String("asics"), QLatin1String("scs"),
		QLatin1String("bdoc"), QLatin1String("edoc"), QLatin1String("adoc"),
	};
	return std::ranges::any_of(extensions, [suffix](QLatin1String extension) {
		return suffix.compare(extension, Qt::CaseInsensitive) == 0;
	});
}

void Application::initDiagnosticConf()
{
	digidoc::Conf::init(new DigidocConf(false));
}

void Application::loadTranslation( const QString &lang )
{
	if( d->lang == lang )
		return;
	Settings::LANGUAGE = d->lang = lang;

	if(lang == QLatin1String("en")) QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedKingdom));
	else QLocale::setDefault(QLocale(QLocale::Estonian, QLocale::Estonia));

	void(d->appTranslator.load(QLatin1String(":/translations/%1.qm").arg(lang)));
	void(d->qtTranslator.load(QLatin1String(":/translations/qtbase_%1.qm").arg(lang)));
	if( d->closeAction ) d->closeAction->setText( tr("Close Window") );
	if( d->newClientAction ) d->newClientAction->setText( tr("New Window") );
	if(d->helpAction) d->helpAction->setText(tr("DigiDoc4 Client Help"));
}

#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
void Application::mailTo( const QUrl &url )
{
	QUrlQuery q(url);
	QByteArray thunderbird;
	QProcess p;
	QStringList env = QProcess::systemEnvironment();
	if(env.indexOf(QRegularExpression(QStringLiteral("KDE_FULL_SESSION.*"))) != -1)
	{
		p.start("kreadconfig", {
			"--file", "emaildefaults",
			"--group", "PROFILE_Default",
			"--key", "EmailClient"});
		p.waitForFinished();
		if(QByteArray data = p.readAllStandardOutput().trimmed(); data.contains("thunderbird"))
			thunderbird = std::move(data);
	}
	else if(env.indexOf(QRegularExpression(QStringLiteral("GNOME_DESKTOP_SESSION_ID.*"))) != -1)
	{
		if(QSettings(QDir::homePath() + "/.local/share/applications/mimeapps.list", QSettings::IniFormat)
				.value("Default Applications/x-scheme-handler/mailto").toString().contains("thunderbird"))
			thunderbird = "/usr/bin/thunderbird";
		else
		{
			for(const QString &path: QProcessEnvironment::systemEnvironment().value("XDG_DATA_DIRS").split(":"))
			{
				if(QSettings(path + "/applications/defaults.list", QSettings::IniFormat)
						.value("Default Applications/x-scheme-handler/mailto").toString().contains("thunderbird"))
				{
					thunderbird = "/usr/bin/thunderbird";
					break;
				}
			}
		}
	}

	bool status = false;
	if( !thunderbird.isEmpty() )
	{
		status = p.startDetached(thunderbird, {"-compose",
			QStringLiteral("subject='%1',attachment='%2'")
				.arg( q.queryItemValue( "subject" ) )
				.arg(QUrl::fromLocalFile(q.queryItemValue("attachment")).toString())});
	}
	else
	{
		status = p.startDetached(QStringLiteral("xdg-email"), {
			"--subject", q.queryItemValue("subject"),
			"--attach", q.queryItemValue("attachment")});
	}
	if( status )
		return;
	QDesktopServices::openUrl( url );
}
#endif

QWidget* Application::mainWindow()
{
	if(auto *win = qobject_cast<MainWindow*>(activeWindow()))
		return win;
	auto list = topLevelWidgets();
	// Prefer main window; on Mac also the menu is top level window
	if(auto i = std::find_if(list.cbegin(), list.cend(),
			[](QWidget *widget) { return qobject_cast<MainWindow*>(widget); });
		i != list.cend())
		return *i;
	if(auto i = std::find_if(list.cbegin(), list.cend(),
			[](QWidget *widget) { return qobject_cast<QDialog*>(widget); });
		i != list.cend())
		return *i;
	return nullptr;
}

void Application::closeLog()
{
	auto &log = applicationLog();
	QMutexLocker locker(&log.mutex);
	if(!log.file.isOpen())
		return;
	QLoggingCategory::setFilterRules({});
	qInstallMessageHandler(nullptr);
	log.file.close();
}

void Application::msgHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
	auto &log = applicationLog();
	QMutexLocker locker(&log.mutex);
	if(!log.file.isOpen())
		return;
	QByteArray line = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd hh:mm:ss ")).toUtf8();
	switch(type)
	{
	case QtDebugMsg: line += 'D'; break;
	case QtWarningMsg: line += 'W'; break;
	case QtCriticalMsg: line += 'C'; break;
	case QtFatalMsg: line += 'F'; break;
	default: line += 'I'; break;
	}
	line += ' ';
	line += ctx.category ? ctx.category : "default";
	line += ' ';
	if(ctx.line > 0)
	{
		QByteArrayView fileName(ctx.file ? ctx.file : "");
		const qsizetype separator = qMax(fileName.lastIndexOf('/'), fileName.lastIndexOf('\\'));
		line += fileName.sliced(separator + 1);
		line += ':';
		line += QByteArray::number(ctx.line);
		line += " \"";
		line += ctx.function ? ctx.function : "";
		line += "\" ";
	}
	line += msg.toUtf8();
	line += '\n';
	FileDialog::writeLog(log.file, line);
}

bool Application::notify(QObject *object, QEvent *event)
{
	try
	{
		return QApplication::notify(object, event);
	}
	catch( const digidoc::Exception &e )
	{
		showWarning( tr("Caught exception!"), e );
	}
	catch(const std::bad_alloc &e)
	{
		WarningDialog::create()
			->withTitle(DocumentModel::tr("Failed to add file"))
			->withText(tr("Added file(s) exceeds the maximum size limit of the container(120MB)."))
			->withDetails(QString::fromLocal8Bit(e.what()))
			->open();
	}
	catch(...)
	{
		WarningDialog::create()->withTitle(tr("Caught exception!"))->open();
	}

	return false;
}

void Application::openHelp()
{
	QDesktopServices::openUrl(QUrl(tr("https://www.id.ee/en/id-help/")));
}

void Application::parseArgs(QStringList args)
{
	bool crypto = args.removeAll(QStringLiteral("-crypto")) > 0;
	bool sign = args.removeAll(QStringLiteral("-sign")) > 0;
	bool newWindow = args.removeAll(QStringLiteral("-newWindow")) > 0;
	if(QString suffix = args.value(0);
		suffix.endsWith(QLatin1String(".cdoc"), Qt::CaseInsensitive) ||
		suffix.endsWith(QLatin1String(".cdoc2"), Qt::CaseInsensitive))
		crypto = true;
	showClient(std::move(args), crypto, sign, newWindow);
}

uint Application::readTSLVersion(const QString &path)
{
	QFile f(path);
	if(!f.open(QFile::ReadOnly))
		return 0;
	QXmlStreamReader r(&f);
	while(!r.atEnd())
	{
		if(r.readNextStartElement() && r.name() == QLatin1String("TSLSequenceNumber"))
		{
			r.readNext();
			return r.text().toUInt();
		}
	}
	return 0;
}

int Application::run()
{
#ifndef Q_OS_MACOS
	if(!d->lockFile) return 0;
#endif
	return exec();
}

void Application::showClient(QStringList files, bool crypto, bool sign, bool newWindow)
{
	// Make sure all parameters are files
	for(auto i = files.begin(); i != files.end(); )
	{
		if(QFileInfo(*i).isFile())
			++i;
		else
			i = files.erase(i);
	}

	MainWindow *w = nullptr;
	if(newWindow)
		w = nullptr;
	else if(files.isEmpty()) // If no files selected (e.g. restoring minimized window), select first
		w = qobject_cast<MainWindow*>(mainWindow());
	else
	{
		// select first window with no open files
		for(auto *widget : topLevelWidgets())
		{
			if(auto *main = qobject_cast<MainWindow*>(widget);
				main && main->windowFilePath().isEmpty())
			{
				w = main;
				break;
			}
		}
	}
	if( !w )
	{
		w = new MainWindow();
		QWidget *prev = [w]() -> QWidget* {
			for(QWidget *top: topLevelWidgets())
			{
				QWidget *prev = qobject_cast<MainWindow*>(top);
				if(!prev)
					prev = qobject_cast<FirstRun*>(top);
				if(prev && prev != w && prev->isVisible())
					return prev;
			}
			return {};
		}();
		if(prev)
			w->move(prev->geometry().topLeft() + QPoint(20, 20));
#ifdef Q_OS_LINUX
		else
		{
			if(QScreen *screen = screenAt(w->pos()))
				w->move(screen->availableGeometry().center() - w->frameGeometry().adjusted(0, 0, 10, 40).center());
		}
#endif
	}
#ifdef Q_OS_MACOS
	// Required for restoring minimized window on macOS
	w->setWindowState(Qt::WindowActive);
#endif
	w->show();
	w->activateWindow();
	w->raise();
	if(files.isEmpty())
		return;
	QMetaObject::invokeMethod(w, [&] {
		if(sign)
			sign = files.size() != 1 || !isContainerExtension(QFileInfo(files.value(0)).suffix());
		w->selectPage(crypto && !sign ? MainWindow::CryptoIntro : MainWindow::SignIntro);
		w->openFiles(std::move(files), false, sign);
	});
}

void Application::showWarning(const QString &title, const digidoc::Exception &e)
{
	digidoc::Exception::ExceptionCode code = digidoc::Exception::General;
	QStringList causes = DigiDoc::parseException(e, code);
	WarningDialog::create()->withTitle(title)->withDetails(causes.join('\n'))->open();
}

QCryptoManager* Application::cryptoManager() const { return d->cryptoManager; }

void Application::updateTSLCache(const QDateTime &tslTime)
{
	QString cache = confValue(Application::TSLCache).toString();
	QDir().mkpath(cache);
	const QStringList tsllist = QDir(QStringLiteral(":/TSL/")).entryList();
	for(const QString &file: tsllist)
	{
		if(QFile tl(cache + "/" + file);
			readTSLVersion(":/TSL/" + file) > readTSLVersion(tl.fileName()))
		{
			const QStringList cleanup = QDir(cache, file + QStringLiteral("*")).entryList();
			for(const QString &rm: cleanup)
				QFile::remove(cache + '/' + rm);
			QFile::copy(":/TSL/" + file, tl.fileName());
			tl.setPermissions(QFile::Permissions(0x6444));
			if(tslTime.isValid() && tl.open(QFile::Append))
				tl.setFileTime(tslTime, QFileDevice::FileModificationTime);
		}
	}
}

void Application::waitForTSL( const QString &file )
{
	if(!isContainerExtension(QFileInfo(file).suffix()))
		return;

	if( d->ready )
		return;

	WaitDialogHider hider;
	QProgressDialog p(tr("Loading TSL lists"), QString(), 0, 0, mainWindow());
	p.setWindowFlags( (Qt::Dialog | Qt::CustomizeWindowHint | Qt::MSWindowsFixedSizeDialogHint ) & ~Qt::WindowTitleHint );
	p.setWindowModality(Qt::WindowModal);
	p.setFixedSize( p.size() );
	if(auto *bar = p.findChild<QProgressBar*>())
		bar->setTextVisible( false );
	p.setMinimumWidth( 300 );
	p.setRange( 0, 100 );
	p.open();
	QTimer t;
	connect(&t, &QTimer::timeout, &p, [&]{
		if(p.value() + 1 == p.maximum())
			p.setValue(0);
		p.setValue( p.value() + 1 );
		t.start(100ms);
	});
	t.start(100ms);
	QEventLoop e;
	connect(this, &Application::TSLLoadingFinished, &e, &QEventLoop::quit);
	if( !d->ready )
		e.exec();
	t.stop();
}
