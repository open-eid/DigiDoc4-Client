// SPDX-FileCopyrightText: Estonian Information System Authority
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "FileDialog.h"

#include "Application.h"
#include "Settings.h"
#include "dialogs/WarningDialog.h"

#include <QtCore/QByteArrayView>
#include <QtCore/QCoreApplication>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QTemporaryFile>

#include <algorithm>
#include <array>
#include <cstring>

#ifdef Q_OS_WIN
#include <ShObjIdl.h>
#include <ShlGuid.h>
#include <fileapi.h>

template <class T>
struct CPtr
{
	T *d {};
	~CPtr() { if(d) d->Release(); }
	inline T* operator->() const { return d; }
	inline operator T*() const { return d; }
	inline T** operator&() { return &d; }
};
#elifdef Q_OS_MACOS
#include <sys/xattr.h>
#endif

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

static constexpr qint64 LOG_MAX_SIZE = 5LL * 1024 * 1024;

QString FileDialog::createNewFileName(const QString &file, bool signature, QWidget *parent)
{
	const QString extension = signature ? QStringLiteral(".asice") :
		Settings::CDOC2_DEFAULT ? QStringLiteral(".cdoc2") : QStringLiteral(".cdoc");
	const QString type = signature ? tr("signature container") : tr("crypto container");
	QString capitalized = type[0].toUpper() + type.mid(1);
	const QFileInfo f(file);
	QString fileName = QDir::toNativeSeparators(f.dir().absoluteFilePath(safeName(f.completeBaseName() + extension)));
#ifndef Q_OS_MACOS
	// macOS App Sandbox restricts the rights of the application to write to the filesystem outside of
	// app sandbox; user must explicitly give permission to write data to the specific folders.
	if(!QFile::exists(fileName) && fileIsWritable(fileName))
		return fileName;
#endif
	// An existing file is overwritten in place on saving, rather than removed here:
	// on macOS that would invalidate the sandbox's security-scoped bookmark for it
	return FileDialog::getSaveFileName(parent, tr("Create %1").arg(type), fileName,
		QStringLiteral("%1 (*%2)").arg(capitalized, extension));
}

FileDialog::FileType FileDialog::detect(const QString &filename)
{
	const QFileInfo f(filename);
	if(!f.isFile())
		return Other;
	if(Application::isContainerExtension(f.suffix()) ||
		f.suffix().compare(QLatin1String("ddoc"), Qt::CaseInsensitive) == 0)
		return SignatureDocument;
	static const QStringList cexts {
		QStringLiteral("cdoc"), QStringLiteral("cdoc2"),
	};
	if(cexts.contains(f.suffix(), Qt::CaseInsensitive))
		return CryptoDocument;
	if(isSignedPDF(filename))
		return SignatureDocument;
	return Other;
}

bool FileDialog::fileIsWritable( const QString &filename )
{
	QFile f( filename );
	bool remove = !f.exists();
	bool writable = f.open(QFile::WriteOnly|QFile::Append);
	if( remove )
		f.remove();
	return writable;
}

std::unique_ptr<QFile> FileDialog::keepAccessAlive(const QString &path, QIODevice::OpenMode mode)
{
#ifdef Q_OS_MACOS
	// Qt 6.11's macOS sandbox file engine only keeps a user-selected path's
	// security-scoped access active while some QFile instance for that exact
	// path exists (not merely open). That covers files picked in a file dialog
	// and files opened from Finder alike. Code that reads or writes the file
	// without going through QFile (libdigidocpp, libcdoc, std::filesystem)
	// bypasses that entirely, so callers doing raw I/O on such a path must keep
	// the object this returns alive for the duration of that I/O.
	auto file = std::make_unique<QFile>(path);
	std::ignore = file->open(mode);
	return file;
#else
	Q_UNUSED(path)
	Q_UNUSED(mode)
	return {};
#endif
}

QString FileDialog::logPath(const QString &name)
{
	QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
	QDir().mkpath(dir);
#ifndef Q_OS_WIN
	QFile::setPermissions(dir, QFileDevice::ReadOwner|QFileDevice::WriteOwner|QFileDevice::ExeOwner);
#endif
	return dir + QLatin1Char('/') + name;
}

bool FileDialog::openLogFile(QFile &f, const QString &path)
{
	QFileInfo info(path);
	if(info.isSymLink() || (info.exists() && (!info.isFile()
#ifndef Q_OS_WIN
		|| info.ownerId() != geteuid()
#endif
		)))
		return false;

	f.setFileName(path);
	QIODevice::OpenMode mode = QIODevice::WriteOnly|
		(info.size() >= LOG_MAX_SIZE ? QIODevice::Truncate : QIODevice::Append);
	if(!f.open(mode))
		return false;
	f.setPermissions(QFileDevice::ReadOwner|QFileDevice::WriteOwner);
	return true;
}

void FileDialog::writeLog(QFile &f, QByteArrayView line)
{
	if(!f.isOpen())
		return;
	if(line.size() > LOG_MAX_SIZE)
		line = "[Log message omitted: exceeds 5 MiB]\n";
	if(f.size() + line.size() > LOG_MAX_SIZE && !f.resize(0))
		return;
	f.write(line.data(), line.size());
	f.flush();
}

bool FileDialog::isSignedPDF(const QString &path)
{
	if(!path.endsWith(QLatin1String("pdf"), Qt::CaseInsensitive))
		return false;
	QFile file(path);
	if(!file.open(QIODevice::ReadOnly))
		return false;

	static constexpr std::array TOKENS {
		QByteArrayView("adbe.pkcs7.detached"),
		QByteArrayView("adbe.pkcs7.sha1"),
		QByteArrayView("adbe.x509.rsa_sha1"),
		QByteArrayView("ETSI.CAdES.detached"),
	};
	static constexpr qsizetype CHUNK_SIZE = 1024 * 1024;
	static constexpr qsizetype OVERLAP = [] {
		qsizetype longest = 0;
		for(QByteArrayView token: TOKENS)
			longest = std::max(longest, token.size());
		return longest - 1;
	}();

	QByteArray buffer(OVERLAP + CHUNK_SIZE, Qt::Uninitialized);
	qsizetype carry = 0; // bytes already valid at the front of buffer, kept from the previous chunk's tail
	while(!file.atEnd())
	{
		qint64 readResult = file.read(buffer.data() + carry, CHUNK_SIZE);
		if(readResult <= 0)
			break;
		qsizetype total = carry + qsizetype(readResult);
		QByteArrayView view(buffer.constData(), total);
		if(std::ranges::any_of(TOKENS, [view](QByteArrayView token) { return view.contains(token); }))
			return true;
		carry = std::min(total, OVERLAP);
		std::memmove(buffer.data(), buffer.constData() + total - carry, size_t(carry));
	}
	return false;
}

void FileDialog::setFileZone(const QString &target, const QString &source)
{
#ifdef Q_OS_WIN
	CPtr<IZoneIdentifier> spzi;
	CPtr<IPersistFile> spf;
	if(SUCCEEDED(CoCreateInstance(CLSID_PersistentZoneIdentifier, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&spzi))) &&
		SUCCEEDED(spzi->QueryInterface(&spf)) &&
		SUCCEEDED(spf->Load(LPCWSTR(QDir::toNativeSeparators(source).utf16()), STGM_READ)))
		spf->Save(LPCWSTR(QDir::toNativeSeparators(target).utf16()), TRUE);
#elif defined(Q_OS_MACOS)
	QByteArray p = QFile::encodeName(source);
	ssize_t n = getxattr(p.constData(), "com.apple.quarantine", nullptr, 0, 0, 0);
	if(n <= 0)
		return;
	QByteArray value(int(n), Qt::Uninitialized);
	n = getxattr(p.constData(), "com.apple.quarantine", value.data(), value.size(), 0, 0);
	if(n > 0)
		setxattr(QFile::encodeName(target).constData(), "com.apple.quarantine", value.constData(), size_t(n), 0, 0);
#else
	Q_UNUSED(target)
	Q_UNUSED(source)
#endif
}

void FileDialog::setReadOnly(const QString &path, bool readonly)
{
#ifdef Q_OS_WIN
	::SetFileAttributesW(LPCWSTR(path.utf16()), readonly ? FILE_ATTRIBUTE_READONLY : FILE_ATTRIBUTE_NORMAL);
#else
	QFile::setPermissions(path, QFile::Permissions(QFile::Permission::ReadOwner)
		.setFlag(QFile::Permission::WriteOwner, !readonly));
#endif
}

QString FileDialog::getDir( const QString &dir )
{
#ifdef Q_OS_MACOS
	Q_UNUSED(dir)
	QString path = QSettings().value(QStringLiteral("NSNavLastRootDirectory")).toString();
	path.replace('~', QDir::homePath());
	return path;
#else
	return !dir.isEmpty() ? dir : Settings::LAST_PATH;
#endif
}

QString FileDialog::getOpenFileName( QWidget *parent, const QString &caption,
	const QString &dir, const QString &filter, QString *selectedFilter, Options options )
{
	return result( QFileDialog::getOpenFileName( parent,
		caption, getDir(dir), filter, selectedFilter, options));
}

QStringList FileDialog::getOpenFileNames( QWidget *parent, const QString &caption,
	const QString &dir, const QString &filter, QString *selectedFilter, Options options )
{
	QStringList files = QFileDialog::getOpenFileNames(parent,
		caption, getDir(dir), filter, selectedFilter, options);
	if(!files.isEmpty())
		result(files.first());
	return files;
}

QString FileDialog::getExistingDirectory( QWidget *parent, const QString &caption,
	const QString &dir, Options options )
{
	QString res;
#ifdef Q_OS_WIN
	Q_UNUSED(options)
	// Qt's folder dialog does not accept a library such as Documents, the native one does
	// https://bugreports.qt.io/browse/QTBUG-12655
	// https://bugreports.qt.io/browse/QTBUG-27359
	CPtr<IFileOpenDialog> pfd;
	if(HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC, IID_PPV_ARGS(&pfd)); FAILED(hr))
	{
		qWarning() << "Failed to create IFileOpenDialog instance:" << Qt::hex << hr;
		return res;
	}
	pfd->SetOptions( FOS_PICKFOLDERS );
	QString dest = QDir::toNativeSeparators( getDir( dir ) );
	CPtr<IShellItem> folder;
	if(!dest.isEmpty() && SUCCEEDED(SHCreateItemFromParsingName( LPCWSTR(dest.utf16()), nullptr, IID_PPV_ARGS(&folder))))
		pfd->SetFolder(folder);
	if( !caption.isEmpty() )
		pfd->SetTitle( LPCWSTR(caption.utf16()) );
	if(CPtr<IShellItem> item;
		SUCCEEDED(pfd->Show(parent && parent->window() ? HWND(parent->window()->winId()) : nullptr)) &&
		SUCCEEDED(pfd->GetResult(&item)))
	{
		LPWSTR path{};
		auto freePath = qScopeGuard([&path] { if(path) CoTaskMemFree(path); });
		if(SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
			res = QString::fromWCharArray(path);
		// A library has no path of its own; use the folder its first item is in
		else if(CPtr<IEnumShellItems> items;
			SUCCEEDED(item->BindToHandler(nullptr, BHID_EnumItems, IID_PPV_ARGS(&items))))
		{
			if(CPtr<IShellItem> list;
				items->Next(1, &list, nullptr) == NOERROR &&
				SUCCEEDED(list->GetDisplayName(SIGDN_FILESYSPATH, &path)))
				res = QFileInfo(QString::fromWCharArray(path) + "/..").absoluteFilePath();
		}
	}
#else
	QFileDialog dlg(parent, caption, getDir(dir));
	dlg.setFileMode(QFileDialog::Directory);
	dlg.setOptions(ShowDirsOnly|options);
	dlg.setLabelText(QFileDialog::Accept, tr("Choose"));
	if(!dlg.exec())
		return {};
	res = dlg.selectedFiles().first();
#endif
	if(res.isEmpty())
		return res;
#ifdef Q_OS_WIN
	// https://bugreports.qt.io/browse/QTBUG-74291
	if(!QTemporaryFile(res.replace("\\", "/") + "/.XXXXXX").open())
#else
	if( !QFileInfo( res ).isWritable() )
#endif
	{
		WarningDialog::create(parent)
			->withTitle(tr("Failed to save files"))
			->withText(tr("You don't have sufficient privileges to write this file into folder %1").arg(res))
			->open();
		return {};
	}

	return result(std::move(res));
}

QString FileDialog::getSaveFileName(QWidget *parent, const QString &caption, const QString &filename, QString filter)
{
	if(filename.endsWith(QLatin1String(".adoc"), Qt::CaseInsensitive))
		filter = tr("Documents (%1)").arg(QLatin1String("*.adoc"));
	else if(filename.endsWith(QLatin1String(".asice"), Qt::CaseInsensitive) ||
			filename.endsWith(QLatin1String(".sce"), Qt::CaseInsensitive))
		filter = tr("Documents (%1)").arg(QLatin1String("*.asice *.sce"));
	else if(filename.endsWith(QLatin1String(".asics"), Qt::CaseInsensitive) ||
			filename.endsWith(QLatin1String(".scs"), Qt::CaseInsensitive))
		filter = tr("Documents (%1)").arg(QLatin1String("*.asics *.scs"));
	else if(filename.endsWith(QLatin1String(".bdoc"), Qt::CaseInsensitive))
		filter = tr("Documents (%1)").arg(QLatin1String("*.bdoc"));
	else if(filename.endsWith(QLatin1String(".cdoc"), Qt::CaseInsensitive))
		filter = tr("Documents (%1)").arg(QLatin1String("*.cdoc"));
	else if(filename.endsWith(QLatin1String(".cdoc2"), Qt::CaseInsensitive))
		filter = tr("Documents (%1)").arg(QLatin1String("*.cdoc2"));
	else if(filename.endsWith(QLatin1String(".ddoc"), Qt::CaseInsensitive))
		filter = tr("Documents (%1)").arg(QLatin1String("*.ddoc"));
	else if(filename.endsWith(QLatin1String(".edoc"), Qt::CaseInsensitive))
		filter = tr("Documents (%1)").arg(QLatin1String("*.edoc"));
	else if(filename.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive))
		filter = tr("Documents (%1)").arg(QLatin1String("*.pdf"));
	QString suggestedPath = filename;
	if(const QString basename = QFileInfo(filename).fileName(); !basename.isEmpty())
		suggestedPath.replace(filename.size() - basename.size(), basename.size(), safeName(basename));
	QString file;
	while(!(file = QFileDialog::getSaveFileName(parent, caption, suggestedPath, filter)).isEmpty())
	{
		if(fileIsWritable(file))
			return result(std::move(file));
		WarningDialog::create(parent)
			->withTitle(tr("Failed to save file"))
			->withText(tr("You don't have sufficient privileges to write this file into folder %1").arg(file))
			->exec();
	}
	return file;
}

#define BIDI_CONTROLS \
	"\\x{061C}" /* ARABIC LETTER MARK */ \
	"\\x{200E}" /* LEFT-TO-RIGHT MARK */ \
	"\\x{200F}" /* RIGHT-TO-LEFT MARK */ \
	"\\x{202A}-\\x{202E}" /* LEFT-TO-RIGHT EMBEDDING, RIGHT-TO-LEFT EMBEDDING, POP DIRECTIONAL FORMATTING, LEFT-TO-RIGHT OVERRIDE, RIGHT-TO-LEFT OVERRIDE */ \
	"\\x{2066}-\\x{2069}" /* LEFT-TO-RIGHT ISOLATE, RIGHT-TO-LEFT ISOLATE, FIRST STRONG ISOLATE, POP DIRECTIONAL ISOLATE */

#define FILENAME_CONTROLS \
	"\\x{0000}-\\x{001F}" /* NUL can truncate native paths and line controls can split the displayed name. */ \
	"\\x{007F}-\\x{009F}" /* Invisible controls can affect display, including Qt's U+009C separator. */ \
	"\\x{2028}\\x{2029}" /* Unicode line and paragraph separators can hide the extension on a second line. */

QString FileDialog::normalized(const QString &data)
{
	static const QRegularExpression control(QStringLiteral(
		"["
		"\\x{009C}" // Qt treats STRING TERMINATOR as a length-variant separator
		BIDI_CONTROLS
		"]"));
	return data.normalized(QString::NormalizationForm_C).remove(control);
}

QString FileDialog::displayName(const QString &file)
{
	static const QRegularExpression controls(QStringLiteral("[" FILENAME_CONTROLS "]"));
	return normalized(QString(file).replace(controls, QStringLiteral("_")));
}

QString FileDialog::result(QString str)
{
#ifndef Q_OS_MACOS
	if(!str.isEmpty())
		Settings::LAST_PATH = QFileInfo(str).absolutePath();
#endif
	return str;
}

QString FileDialog::safeName(const QString &file)
{
	static const QRegularExpression controls(QStringLiteral(
		"["
		FILENAME_CONTROLS
		BIDI_CONTROLS
		"]"));
	QFileInfo info(QString(file).replace(controls, QStringLiteral("_")));
	QString filename = info.fileName();
#ifdef Q_OS_WIN
	static const QStringList disabled { "CON", "PRN", "AUX", "NUL",
		"COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
		"LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9" };
	if(disabled.contains(info.baseName(), Qt::CaseInsensitive))
		filename = QStringLiteral("___.") + info.suffix();
	static const QRegularExpression replace(QStringLiteral("[\\\\/*:?\"<>|]"));
#elifdef Q_OS_MACOS
	static const QRegularExpression replace(QStringLiteral("[\\\\/:]"));
#else
	static const QRegularExpression replace(QStringLiteral("[\\\\/]"));
#endif
	filename.replace(replace, QStringLiteral("_"));
	return filename.normalized(QString::NormalizationForm_C);
}
