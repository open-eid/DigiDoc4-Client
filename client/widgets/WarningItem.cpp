// SPDX-FileCopyrightText: Estonian Information System Authority
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "WarningItem.h"
#include "ui_WarningItem.h"

#include "VerifyCert.h"

#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>

using namespace ria::qdigidoc4;

WarningItem::WarningItem(WarningText warningText, QWidget *parent)
	: StyledWidget(parent)
	, ui(new Ui::WarningItem)
	, warnText(std::move(warningText))
{
	ui->setupUi(this);
	lookupWarning();
	connect(ui->warningAction, &QToolButton::clicked, this, [this] {
		if(url.startsWith(QLatin1String("http")))
			QDesktopServices::openUrl(QUrl(url));
		else if(warnText.cb)
			warnText.cb();
	});
}

WarningItem::~WarningItem()
{
	delete ui;
}

int WarningItem::page() const
{
	return _page;
}

void WarningItem::changeEvent(QEvent* event)
{
	if (event->type() == QEvent::LanguageChange)
	{
		ui->retranslateUi(this);
		lookupWarning();
	}
}

void WarningItem::mousePressEvent(QMouseEvent */*event*/)
{
	// this warning should not be closed if there are zero-byte(empty) files in the container
	if (warnText.type != WarningText::EmptyFileWarning)
		deleteLater();
}

void WarningItem::lookupWarning()
{
	switch(warnText.type)
	{
		using enum WarningText::WarningType;
		using enum MainWindow::Pages;
	case CertExpiredError:
		setObjectName("WarningItemError");
		ui->warningText->setText(tr("Certificates have expired!"));
		url = tr("https://www.politsei.ee/en/instructions/applying-for-an-id-card-for-an-adult/");
		_page = MyEid;
		break;
	case CertExpiryWarning:
		ui->warningText->setText(tr("Certificates expire soon!"));
		url = tr("https://www.politsei.ee/en/instructions/applying-for-an-id-card-for-an-adult/");
		_page = MyEid;
		break;
	case Pin1PukBlockedWarning:
		ui->warningText->setText(VerifyCert::tr("PIN%1 has been blocked because PIN%1 code has been entered incorrectly 3 times.").arg(1));
		url = tr("https://www.politsei.ee/en/instructions/applying-for-an-id-card-for-an-adult/");
		_page = MyEid;
		break;
	case Pin1PukBlockedResetWarning:
		ui->warningText->setText(VerifyCert::tr("PIN%1 has been blocked because PIN%1 code has been entered incorrectly 3 times.").arg(1));
		url = tr("https://www.politsei.ee/en/instructions/applying-for-an-id-card-for-an-adult/reminders-for-id-card-holders/");
		_page = MyEid;
		break;
	case Pin2PukBlockedWarning:
		ui->warningText->setText(VerifyCert::tr("PIN%1 has been blocked because PIN%1 code has been entered incorrectly 3 times.").arg(2));
		url = tr("https://www.politsei.ee/en/instructions/applying-for-an-id-card-for-an-adult/");
		_page = MyEid;
		break;
	case Pin2PukBlockedResetWarning:
		ui->warningText->setText(VerifyCert::tr("PIN%1 has been blocked because PIN%1 code has been entered incorrectly 3 times.").arg(2));
		url = tr("https://www.politsei.ee/en/instructions/applying-for-an-id-card-for-an-adult/reminders-for-id-card-holders/");
		_page = MyEid;
		break;
	case UnblockPin1Warning:
		ui->warningText->setText(QStringLiteral("%1 %2").arg(
			VerifyCert::tr("PIN%1 has been blocked because PIN%1 code has been entered incorrectly 3 times.").arg(1),
			VerifyCert::tr("Unblock to reuse PIN%1.").arg(1)));
		ui->warningAction->setText(VerifyCert::tr("Unblock"));
		_page = MyEid;
		break;
	case UnblockPin2Warning:
		ui->warningText->setText(QStringLiteral("%1 %2").arg(
			VerifyCert::tr("PIN%1 has been blocked because PIN%1 code has been entered incorrectly 3 times.").arg(2),
			VerifyCert::tr("Unblock to reuse PIN%1.").arg(2)));
		ui->warningAction->setText(VerifyCert::tr("Unblock"));
		_page = MyEid;
		break;
	case ActivatePin2Warning:
		ui->warningText->setText(tr("Signing with an ID-card isn't possible yet. PIN%1 code must be changed in order to sign.").arg(2));
		ui->warningAction->setText(tr("Additional information"));
		url = tr("https://www.id.ee/en/means-eid/id-card/id-card-pin-and-puk-codes#muutmine");
		_page = MyEid;
		break;
	// SignDetails
	case InvalidSignatureError:
		setObjectName("WarningItemError");
		ui->warningText->setText(tr("%n signatures are not valid!", nullptr, warnText.counter));
		url = tr("https://www.id.ee/en/help-and-instructions/signing-id-software/user-guides#different-levels-of-");
		_page = SignDetails;
		break;
	case InvalidTimestampError:
		setObjectName("WarningItemError");
		ui->warningText->setText(tr("%n timestamps are not valid!", nullptr, warnText.counter));
		url = tr("https://www.id.ee/en/help-and-instructions/signing-id-software/user-guides#different-levels-of-");
		_page = SignDetails;
		break;
	case UnknownSignatureWarning:
		ui->warningText->setText(tr("%n signatures are unknown!", nullptr, warnText.counter));
		url = tr("https://www.id.ee/en/help-and-instructions/signing-id-software/user-guides#different-levels-of-");
		_page = SignDetails;
		break;
	case UnknownTimestampWarning:
		ui->warningText->setText(tr("%n timestamps are unknown!", nullptr, warnText.counter));
		url = tr("https://www.id.ee/en/help-and-instructions/signing-id-software/user-guides#different-levels-of-");
		_page = SignDetails;
		break;
	case UnsupportedAsicSWarning:
		ui->warningText->setText(tr("This ASiC-S container contains XAdES signature. "
			"You are not allowed to add or remove signatures to this container."));
		url = tr("https://www.id.ee/en/developer-and-administrator/developers/digidoc-libraries#toetatud-failiformaadid");
		_page = SignDetails;
		break;
	case UnsupportedAsicCadesWarning:
		ui->warningText->setText(tr("This container contains CAdES signature. "
			"You are not allowed to add or remove signatures to this container."));
		url = tr("https://www.id.ee/en/developer-and-administrator/developers/digidoc-libraries#toetatud-failiformaadid");
		_page = SignDetails;
		break;
	case UnsupportedDDocWarning:
		ui->warningText->setText(tr("The current file is a DigiDoc container that is not supported officially any longer. "
			"You are not allowed to add or remove signatures to this container."));
		url = tr("https://www.id.ee/en/developer-and-administrator/developers/digidoc-libraries#toetatud-failiformaadid");
		_page = SignDetails;
		break;
	case EmptyFileWarning:
		ui->warningText->setText(tr("An empty file is attached to the container. "
			"Remove the empty file from the container to sign."));
		ui->warningAction->hide();
		_page = SignDetails;
		break;
	// CryptoDetails
	case UnsupportedCDocWarning:
		ui->warningText->setText(tr("The encrypted container contains a cryptographic algorithm or recipient type that is not supported in this DigiDoc4 application version. "
			"Please make sure that you are using the latest DigiDoc4 application version."));
		url = tr("https://www.id.ee/en/id-software/id-software-computers/installing-digidoc4-application");
		_page = CryptoDetails;
		break;
	case NoWarning:
		break;
	}
}

WarningText::WarningType WarningItem::warningType() const
{
	return warnText.type;
}
