// SPDX-FileCopyrightText: Estonian Information System Authority
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "CertificateDetails.h"

#include "SslCertificate.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QTemporaryFile>

#import <QuickLookUI/QuickLookUI.h>

#include <memory>

@interface CertPreview : NSResponder <QLPreviewPanelDataSource>
{
@public
	std::unique_ptr<QTemporaryFile> file;
}
@end

@implementation CertPreview

- (NSInteger)numberOfPreviewItemsInPreviewPanel:(QLPreviewPanel *)panel
{
	return file ? 1 : 0;
}

- (id<QLPreviewItem>)previewPanel:(QLPreviewPanel *)panel previewItemAtIndex:(NSInteger)index
{
	Q_UNUSED(panel)
	return file ? [NSURL fileURLWithPath:file->fileName().toNSString()] : nil;
}

@end


void CertificateDetails::showCertificate(const QSslCertificate &cert, QWidget *parent)
{
	const QByteArray pem = cert.toPem();
	auto file = std::make_unique<QTemporaryFile>(QDir::tempPath() + QStringLiteral("/XXXXXX.cer"));
	if(!file->open() || file->write(pem) != pem.size() || !file->flush())
	{
		showError(parent, file->errorString());
		return;
	}

	static CertPreview *cp;
	static dispatch_once_t onceToken;
	dispatch_once(&onceToken, ^{
		cp = [CertPreview new];
		[NSNotificationCenter.defaultCenter addObserverForName:NSWindowWillCloseNotification
			object:QLPreviewPanel.sharedPreviewPanel queue:nil usingBlock:^(NSNotification *) {
				cp->file.reset();
			}];
		QObject::connect(qApp, &QCoreApplication::aboutToQuit, qApp, [] { cp->file.reset(); });
	});

	cp->file = std::move(file);

	auto qlPanel = QLPreviewPanel.sharedPreviewPanel;
	if (qlPanel.isVisible)
		[qlPanel reloadData];
	else
	{
		qlPanel.dataSource = cp;
		[qlPanel makeKeyAndOrderFront:nil];
	}
}
