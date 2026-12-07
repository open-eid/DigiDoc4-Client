// SPDX-FileCopyrightText: Estonian Information System Authority
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "DocumentModel.h"

#include "Application.h"
#include "Configuration.h"
#include "dialogs/FileDialog.h"
#include "dialogs/WarningDialog.h"

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>

QString DocumentModel::displayName(int row) const
{
	return FileDialog::displayName(rawName(row));
}

QString DocumentModel::saveName(int row) const
{
	return FileDialog::safeName(rawName(row));
}

void DocumentModel::clearTempFolder()
{
	if(m_tempDir)
	{
		QDirIterator it(m_tempDir->path(), QDir::Files, QDirIterator::Subdirectories);
		while(it.hasNext())
			FileDialog::setReadOnly(it.next(), false);
	}
	m_tempDir.reset();
	m_tempFiles.clear();
}

QString DocumentModel::saveTemp(int row) const
{
	if(row < 0 || row >= rowCount())
		return {};
	if(row < m_tempFiles.size() && QFileInfo(m_tempFiles.at(row)).isFile())
		return m_tempFiles.at(row);

	QString name = saveName(row);
	if(name.isEmpty() || name == QLatin1String(".") || name == QLatin1String(".."))
		return {};
	if(!m_tempDir)
		m_tempDir = std::make_unique<QTemporaryDir>(
			QDir::tempPath() + QDir::separator() + QCoreApplication::applicationName() + QStringLiteral("_XXXXXX"));
	if(!m_tempDir->isValid())
		return {};

	// Different entries can have the same sanitized name.
	QTemporaryDir entryDir(m_tempDir->filePath(QStringLiteral("XXXXXX")));
	if(!entryDir.isValid())
		return {};
	QString path = save(row, entryDir.filePath(name));
	if(path.isEmpty())
		return {};
	entryDir.setAutoRemove(false);
	if(row >= m_tempFiles.size())
		m_tempFiles.resize(row + 1);
	m_tempFiles[row] = path;
	return path;
}

void DocumentModel::removeTempFile(int row)
{
	if(row < 0 || row >= m_tempFiles.size())
		return;
	QString path = m_tempFiles.takeAt(row);
	if(path.isEmpty())
		return;
	FileDialog::setReadOnly(path, false);
	QFile::remove(path);
}

bool DocumentModel::addFileCheck(const QString &container, const QFileInfo &file) const
{
	// Check that container is not dropped into itself
	if(QFileInfo(container) == file)
	{
		WarningDialog::create()
			->withTitle(tr("Cannot add container to same container"))
			->withText(FileDialog::displayName(container))
			->setCancelText(WarningDialog::Cancel)
			->open();
		return false;
	}

	if(file.size() == 0)
	{
		WarningDialog::create()
			->withTitle(tr("Cannot add empty file to the container"))
			->withText(FileDialog::displayName(file.absoluteFilePath()))
			->open();
		return false;
	}
	QString fileName = file.fileName();
	for(int row = 0; row < rowCount(); row++)
	{
		if(fileName == rawName(row))
		{
			WarningDialog::create()
				->withTitle(tr("File is already in container"))
				->withText(FileDialog::displayName(fileName))
				->open();
			return false;
		}
	}

	return true;
}

void DocumentModel::open(int row)
{
	if(row >= rowCount())
		return;
	static const QJsonArray defaultArray {
			QStringLiteral("ddoc"), QStringLiteral("bdoc"), QStringLiteral("edoc"), QStringLiteral("adoc"), QStringLiteral("asice"), QStringLiteral("cdoc"), QStringLiteral("asics"),
			QStringLiteral("txt"), QStringLiteral("doc"), QStringLiteral("docx"), QStringLiteral("odt"), QStringLiteral("ods"), QStringLiteral("tex"), QStringLiteral("wks"), QStringLiteral("wps"),
			QStringLiteral("wpd"), QStringLiteral("rtf"), QStringLiteral("xlr"), QStringLiteral("xls"), QStringLiteral("xlsx"), QStringLiteral("pdf"), QStringLiteral("key"), QStringLiteral("odp"),
			QStringLiteral("pps"), QStringLiteral("ppt"), QStringLiteral("pptx"), QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("bmp"), QStringLiteral("ai"),
			QStringLiteral("gif"), QStringLiteral("ico"), QStringLiteral("ps"), QStringLiteral("psd"), QStringLiteral("tif"), QStringLiteral("tiff"), QStringLiteral("csv")};
#ifdef CONFIG_URL
	auto allowedExts = qApp->conf()->rawObject().value(QLatin1String("ALLOWED-EXTENSIONS")).toArray(defaultArray);
#else
	auto allowedExts = defaultArray;
#endif
	if(!allowedExts.contains(QJsonValue(QFileInfo(saveName(row)).suffix().toLower())))
	{
		WarningDialog::create()
			->withTitle(tr("Failed to open file"))
			->withText(tr("A file with this extension cannot be opened in the DigiDoc4 Client. Download the file to view it."))
			->setCancelText(WarningDialog::OK)
			->open();
		return;
	}
	QString path = saveTemp(row);
	if(path.isEmpty())
		return;
	FileDialog::setReadOnly(path);
	if(!containerName().endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive) && FileDialog::isSignedPDF(path))
		Application::showClient({ std::move(path) }, false, false, true);
	else
		QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

void DocumentModel::copyModel(DocumentModel *model)
{
	if(!model)
		return;
	for(int i = 0, rows = model->rowCount(); i < rows; ++i)
	{
		QString path = model->saveTemp(i);
		if(path.isEmpty())
			continue;
		addFile(path);
	}
	if(!m_tempDir)
	{
		m_tempDir = std::exchange(model->m_tempDir, nullptr);
		model->m_tempFiles.clear();
	}
}
