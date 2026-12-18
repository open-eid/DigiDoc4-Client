// SPDX-FileCopyrightText: Estonian Information System Authority
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "Diagnostics.h"

#include "Common.h"
#include "Utils.h"

#include <CDoc.h>

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QSettings>
#include <QtCore/QTextStream>
#include <QtNetwork/QSslSocket>

#include <qt_windows.h>

#include <span>

using namespace Qt::StringLiterals;

static QString lastError()
{
	DWORD error = GetLastError();
	return Diagnostics::tr("Unknown - error %1").arg(error);
}

static QString systemDirectory()
{
	QString path(MAX_PATH, Qt::Uninitialized);
	UINT len = GetSystemDirectoryW(reinterpret_cast<wchar_t*>(path.data()), MAX_PATH);
	path.resize(len < MAX_PATH ? len : 0);
	return path;
}

static QString getUserRights()
{
	HANDLE hToken {};
	if ( !OpenThreadToken( GetCurrentThread(), TOKEN_QUERY, TRUE, &hToken ) )
	{
		if ( GetLastError() != ERROR_NO_TOKEN )
			return lastError();
		if ( !OpenProcessToken( GetCurrentProcess(), TOKEN_QUERY, &hToken ) )
			return lastError();
	}
	auto token = make_unique_ptr<CloseHandle>(hToken);

	DWORD dwLength {};
	if(!GetTokenInformation(hToken, TokenGroups, nullptr, dwLength, &dwLength))
	{
		if( GetLastError() != ERROR_INSUFFICIENT_BUFFER )
			return lastError();
	}

	QByteArray tokenGroupsBuffer(dwLength, 0);
	auto *pGroup = PTOKEN_GROUPS(tokenGroupsBuffer.data());
	if ( !GetTokenInformation( hToken, TokenGroups, pGroup, dwLength, &dwLength ) )
		return lastError();

	QString rights = Diagnostics::tr( "User" );
	SID_IDENTIFIER_AUTHORITY NtAuthority = SECURITY_NT_AUTHORITY;
	if(PSID AdministratorsGroup {};
		AllocateAndInitializeSid(&NtAuthority, 2, SECURITY_BUILTIN_DOMAIN_RID,
			DOMAIN_ALIAS_RID_ADMINS, 0, 0, 0, 0, 0, 0, &AdministratorsGroup ) )
	{
		if(auto list = std::span<SID_AND_ATTRIBUTES>(pGroup->Groups, pGroup->GroupCount);
			std::any_of(list.begin(), list.end(), [&](const auto &group) { return EqualSid(AdministratorsGroup, group.Sid); }))
			rights = Diagnostics::tr("Administrator");
		FreeSid(AdministratorsGroup);
	}

	return rights;
}

QStringList Diagnostics::packages(const QStringList &names, bool withName)
{
	const QRegularExpression match(names.join('|').prepend('^'), QRegularExpression::CaseInsensitiveOption);
	QStringList packages;
	for(auto group: {"HKEY_LOCAL_MACHINE"_L1, "HKEY_CURRENT_USER"_L1})
	{
		for(auto format: {QSettings::Registry32Format, QSettings::Registry64Format})
		{
			QSettings s("%1\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall"_L1.arg(group), format);
			for(const auto groups = s.childGroups(); const QString &key: groups)
			{
				s.beginGroup(key);
				QString name = s.value("/DisplayName"_L1).toString();
				QString version = s.value("/DisplayVersion"_L1).toString();
				QString type = s.value("/ReleaseType"_L1).toString();
				if(!type.contains("Update"_L1, Qt::CaseInsensitive) &&
					!name.contains("Update"_L1, Qt::CaseInsensitive) &&
					name.contains(match))
					packages.append(packageName(name, version, withName));
				s.endGroup();
			}
		}
	}
	return packages;
}

void Diagnostics::run()
{
	QString info;
	QTextStream s( &info );

	s << "<b>" << tr("Locale:") << "</b> ";
	QLocale::Language language = QLocale::system().language();
	QString locale = (language == QLocale::C ? u"English/United States"_s : QLocale::languageToString( language ) );
	CPINFOEX CPInfoEx {};
	if(GetCPInfoEx(CP_ACP, 0, &CPInfoEx) != 0)
		locale.append(" / ").append(QString::fromWCharArray(CPInfoEx.CodePageName));
	s << locale << "<br />";
	emit update( info );
	info.clear();

	s << "<b>" << tr("User rights: ") << "</b>" << getUserRights() << "<br />";
	emit update( info );
	info.clear();

	QStringList base = packages({u"eID software"_s}, false);
	if( !base.isEmpty() )
		s << "<b>" << tr("Base version:") << "</b> " << base.join( "<br />" ) << "<br />";
	s << "<b>" << tr("Application version:") << "</b> " << QCoreApplication::applicationVersion() << " (" << QSysInfo::WordSize << " bit)<br />";
	emit update( info );
	info.clear();

	s << "<b>" << tr("OS:") << "</b> " << Common::applicationOs() << "<br /><br />";
	emit update( info );
	info.clear();

	auto libcdocVer = libcdoc::getVersion();
	s << "<b>" << tr("Libraries") << ":</b><br />"
		<< "QT (" << qVersion() << ")<br />"
		<< "OpenSSL build (" << QSslSocket::sslLibraryBuildVersionString() << ")<br />"
		<< "OpenSSL current (" << QSslSocket::sslLibraryVersionString() << ")<br />"
		<< "libcdoc (" << QLatin1String(libcdocVer.data(), libcdocVer.size()) << ")<br />";

	QStringList dirs{
		QCoreApplication::applicationDirPath(),
		systemDirectory(),
		u"C:/Program Files/Open-EID"_s,
		u"C:/Program Files/EstIDMinidriver Minidriver"_s,
		u"C:/Program Files (x86)/EstIDMinidriver Minidriver"_s};
	// An empty path would make QDir search the current directory
	dirs.removeAll(QString());
	static const QStringList dlls{
		"digidocpp", "qdigidoc4.exe", "EsteidShellExtensionV2.dll", "id-updater.exe", "web-eid.exe",
		"EstIDMinidriver", "EstIDMinidriver64", "EestiMinidriver", "EestiMinidriver64", "estgsv4md", "estgsv4md64",
		"zlib1", "z", "libz", "libxml2", "libxmlsec1", "libxmlsec1-openssl",
		"msvcp140", "msvcp140_atomic_wait", "msvcp140_1", "msvcp140_2", "vcruntime140", "vcruntime140_1"};
	for(const QString &lib: dlls)
	{
		QString fileName = lib.contains('.') ? lib : lib + ".dll"_L1;
		QString path;
		for(const QString &dir: dirs)
		{
			if(QFileInfo file(QDir(dir), fileName); file.exists())
			{
				// LoadLibraryEx, used by GetFileVersionInfo, does not accept forward slashes
				path = QDir::toNativeSeparators(file.absoluteFilePath());
				break;
			}
		}
		if(path.isEmpty())
			continue;
		DWORD infoHandle {};
		DWORD sz = GetFileVersionInfoSizeW(qUtf16Printable(path), &infoHandle);
		if( !sz )
			continue;
		QByteArray data(int(sz), 0);
		if(!GetFileVersionInfoW(qUtf16Printable(path), 0, sz, data.data()))
			continue;
		VS_FIXEDFILEINFO *info {};
		UINT len {};
		if( !VerQueryValueW( data.constData(), L"\\", (LPVOID*)&info, &len ) )
			continue;
		s << u"%1 (%2.%3.%4.%5)"_s.arg(lib)
			.arg( HIWORD(info->dwFileVersionMS) )
			.arg( LOWORD(info->dwFileVersionMS) )
			.arg( HIWORD(info->dwFileVersionLS) )
			.arg( LOWORD(info->dwFileVersionLS) ) << "<br />";
	}

	s << "<br />";
	emit update( info );
	info.clear();

	QString certprop = tr("Not found");
	if(SC_HANDLE h = OpenSCManager(nullptr, nullptr, SC_MANAGER_CONNECT))
	{
		if(SC_HANDLE svc = OpenService(h, L"CertPropSvc", SERVICE_QUERY_STATUS))
		{
			if(SERVICE_STATUS status {}; QueryServiceStatus(svc, &status))
				certprop = status.dwCurrentState == SERVICE_RUNNING ? tr("Running") : tr("Not running");
			else
				certprop = lastError();
			CloseServiceHandle(svc);
		}
		CloseServiceHandle( h );
	}
	s << "<br /><b>" << tr("Certificate Propagation service status: ") << "</b> " << certprop << "<br />";

	generalInfo( s );
	emit update( info );
	info.clear();

	s << "<br /><br /><b>" << tr("Browsers:") << "</b><br />"
		<< packages({"Mozilla Firefox", "Google Chrome", "Microsoft EDGE"}).join("<br />"_L1) << "<br /><br />";
	emit update( info );
	info.clear();
}
