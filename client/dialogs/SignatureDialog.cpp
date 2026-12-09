// SPDX-FileCopyrightText: Estonian Information System Authority
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "SignatureDialog.h"
#include "ui_SignatureDialog.h"

#include "DateTime.h"
#include "SslCertificate.h"
#include "dialogs/CertificateDetails.h"
#include "effects/Overlay.h"

#include <QTextDocument>
#include <QTextFrame>

SignatureDialog::SignatureDialog(const DigiDocSignature &s, QWidget *parent)
:	QDialog( parent )
{
	Ui::SignatureDialog ui;
	auto *d = &ui;
	d->setupUi( this );
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowFlags(windowFlags()|Qt::FramelessWindowHint);
	d->showErrors->hide();
	d->error->hide();
	connect(d->showErrors, &QCheckBox::toggled, d->showRole, [showRole = d->showRole, showErrors = d->showErrors, error = d->error](bool open) {
		showRole->setChecked(!open);
		error->setVisible(open && !showErrors->isHidden());
	});
	connect(d->showRole, &QCheckBox::toggled, d->showErrors, [showErrors = d->showErrors, role = d->role](bool open) {
		showErrors->setChecked(!open);
		role->setVisible(open);
	});

	new Overlay(this);

	const bool isTS = s.profile() == QLatin1String("TimeStampToken");
	d->warning->hide();
	auto setValid = [d, isTS] {
		d->status->setLabel(QStringLiteral("good"));
		d->status->setText(QCoreApplication::translate("SignatureItem", isTS ? "Timestamp is valid" : "Signature is valid"));
	};
	auto setNotice = [d, &s, &setValid](const char *warning, const QString &info) {
		setValid();
		d->warning->show();
		d->warning->setText(QCoreApplication::translate("SignatureItem", warning));
		d->lblNotice->setLabel(QStringLiteral("warning"));
		d->error->setPlainText(s.lastError());
		d->info->setText(info);
	};
	auto setInvalid = [d, &s](const char *status, const QString &info) {
		d->status->setLabel(QStringLiteral("error"));
		d->status->setText(QCoreApplication::translate("SignatureItem", status));
		d->error->setPlainText(s.lastError().isEmpty() ? tr("Unknown error") : s.lastError());
		d->lblNotice->setLabel(QStringLiteral("error"));
		d->info->setText(info);
	};
	switch(s.status())
	{
	case DigiDocSignature::Valid:
		setValid();
		break;
	case DigiDocSignature::Warning:
		setNotice(QT_TRANSLATE_NOOP("SignatureItem", "Warnings"), s.warning() & DigiDocSignature::DigestWeak ?
			tr("The signature is technically correct, but it is based on the currently weak hash algorithm SHA-1, "
				"therefore it is not protected against forgery or alteration.") :
			tr("The signature is valid, but the container has a specific feature. Usually, this feature has arisen accidentally "
				"when containers were created. However, as it is not possible to edit a container without invalidating the signature, "
				"<a href='https://www.id.ee/en/article/digital-signing-and-electronic-signatures/'>a warning</a> is displayed."));
		break;
	case DigiDocSignature::NonQSCD:
		setNotice(QT_TRANSLATE_NOOP("SignatureItem", "Restrictions"), tr(
			"This e-Signature is not equivalent with handwritten signature and therefore "
			"can be used only in transactions where Qualified e-Signature is not required."));
		break;
	case DigiDocSignature::Invalid:
		setInvalid(isTS ? "Timestamp is not valid" : "Signature is not valid", tr(
			"This is an invalid signature or malformed digitally signed file. The signature is not valid."));
		break;
	case DigiDocSignature::Unknown:
		setInvalid(isTS ? "Timestamp is unknown" : "Signature is unknown", tr(
			"Signature status is displayed \"unknown\" if you don't have all validity confirmation "
			"service certificates and/or certificate authority certificates installed into your computer "
			"(<a href='https://www.id.ee/en/article/digidoc4-client-error-ocsp-responder-is-not-trusted-no-certificate-for-this-responder-in-local-certstore/'>additional information</a>)."));
		break;
	}
	bool noError = d->error->toPlainText().isEmpty();
	if(noError && d->info->text().isEmpty())
	{
		d->lblNotice->hide();
		d->info->hide();
	}
	else if(!noError)
		d->showErrors->show();

	SslCertificate c = s.cert();
	d->title->setText(!c.isNull() ? c.toString(c.showCN() ? QStringLiteral("CN serialNumber") : QStringLiteral("GN SN serialNumber")) : s.signedBy());
	connect(d->close, &QPushButton::clicked, this, &SignatureDialog::accept);

	const auto l = s.location();
	auto setMargins = [](QTextEdit *field, qreal top, qreal bottom) {
		QTextFrameFormat format = field->document()->rootFrame()->frameFormat();
		format.setLeftMargin(13);
		format.setTopMargin(top);
		format.setRightMargin(13);
		format.setBottomMargin(bottom);
		field->document()->rootFrame()->setFrameFormat(format);
	};
	auto setAddress = [&setMargins](QTextEdit *field, const QString &value) {
		field->setPlainText(value.simplified());
		setMargins(field, 8, 0);
		field->moveCursor(QTextCursor::Start);
	};
	setAddress(d->signerCity, l.city);
	setAddress(d->signerState, l.stateOrProvince);
	setAddress(d->signerZip, l.postalCode);
	setAddress(d->signerCountry, l.countryName);
	setAddress(d->signerStreet, l.streetAddress);

	const QString roles = s.roles().join(QStringLiteral(", "));
	d->signerRoles->setPlainText(roles);
	setMargins(d->signerRoles, 9, 9);
	auto setFocus = [](QLabel *lbl, QWidget *cnt, const QString &text) {
		auto policy = text.isEmpty() ? Qt::NoFocus : Qt::TabFocus;
		lbl->setFocusPolicy(policy);
		cnt->setFocusPolicy(policy);
	};
	setFocus(d->labelRoles, d->signerRoles, roles);
	setFocus(d->labelStreet, d->signerStreet, l.streetAddress);
	setFocus(d->labelCity, d->signerCity, l.city);
	setFocus(d->labelState, d->signerState, l.stateOrProvince);
	setFocus(d->labelCountry, d->signerCountry, l.countryName);
	setFocus(d->labelZip, d->signerZip, l.postalCode);
	if(l.streetAddress.isEmpty())
	{
		d->labelStreet->hide();
		d->signerStreet->hide();
		d->roleLayout->removeItem(d->signerStreetLayout);
		int i = 2;
		for(QLayout *layout: {d->signerCityLayout, d->signerStateLayout, d->signerCountryLayout, d->signerZipLayout})
		{
			d->roleLayout->removeItem(layout);
			d->roleLayout->addLayout(layout, i / 2, i % 2);
			++i;
		}
	}

	// Certificate info
	QHeaderView *header = d->signatureView->header();
	header->setFixedHeight(34);
	header->setSectionResizeMode(0, QHeaderView::Fixed);
	header->resizeSection(0, 270);

	QTreeWidget *t = d->signatureView;
	auto addCert = [t](const QString &title, const QString &title2, const QSslCertificate &cert) {
		if(cert.isNull())
			return;
		addItem(t, title, cert);
		addItem(t, title2, cert.issuerInfo(QSslCertificate::CommonName).join(' '));
	};
	auto addTime = [t](const QString &title, const QDateTime &time) {
		if(time.isNull())
			return;
		addItem(t, title, time.toLocalTime());
		addItem(t, title + QStringLiteral(" (UTC)"), time);
	};

	addCert(tr("Signer's Certificate"), tr("Signer's Certificate issuer"), c);
	addItem(t, tr("Signature method"), s.signatureMethod());
	addItem(t, tr("Container format"), s.container()->mediaType());
	addItem(t, tr("Signature format"), s.profile());
	if( !s.policy().isEmpty() )
	{
		auto toVer = [](auto elem) { return elem->toUInt() - 1; };
		if(QStringList ver = s.policy().split('.'); ver.size() >= 3)
			addItem(t, tr("Signature policy"), QStringLiteral("%1.%2.%3").arg(toVer(ver.end()-3)).arg(toVer(ver.end()-2)).arg(toVer(ver.end()-1)));
		else
			addItem(t, tr("Signature policy"), s.policy());
	}
	addItem(t, tr("Signed file count"), QString::number(s.container()->documentModel()->rowCount()));
	addItem(t, QStringLiteral("SPUri"), s.spuri());
	addTime(tr("Signature Timestamp"), s.tsTime());
	addCert(tr("TS Certificate"), tr("TS Certificate issuer"), s.tsCert());
	addItem(t, tr("Hash value of signature"), s.messageImprint().toHex(' ').toUpper());
	addCert(tr("OCSP Certificate"), tr("OCSP Certificate issuer"), s.ocspCert());
	addTime(tr("OCSP time"), s.ocspTime());
	addItem(t, tr("Signing time (UTC)"), s.trustedTime());
	addItem(t, tr("Claimed signing time (UTC)"), s.claimedTime());
	for(const auto &[cert, time]: s.archiveTimeStamps())
	{
		addTime(tr("Archive Timestamp"), time);
		addCert(tr("Archive TS Certificate"), tr("Archive TS Certificate issuer"), cert);
	}

	QWidget *prev = d->lblSignatureHeader;
	for(int i = 0; i < t->topLevelItemCount(); ++i)
	{
		for(int column: {0, 1})
		{
			QWidget *w = t->itemWidget(t->topLevelItem(i), column);
			setTabOrder(prev, w);
			prev = w;
		}
	}
	setTabOrder(prev, d->close);
}

void SignatureDialog::addItem(QTreeWidget *view, const QString &variable, QWidget *value)
{
	auto *i = new QTreeWidgetItem(view);
	QLabel *header = itemLabel(variable);
	header->setProperty("attributeColumn", true);
	view->setItemWidget(i, 0, header);
	view->setItemWidget(i, 1, value);
}

void SignatureDialog::addItem(QTreeWidget *view, const QString &variable, const QString &value)
{
	if(!value.isEmpty())
		addItem(view, variable, itemLabel(value));
}

void SignatureDialog::addItem(QTreeWidget *view, const QString &variable, const QDateTime &value)
{
	addItem(view, variable, DateTime(value).toStringZ(QStringLiteral("dd.MM.yyyy hh:mm:ss")));
}

void SignatureDialog::addItem(QTreeWidget *view, const QString &variable, SslCertificate value)
{
	auto *button = new QPushButton(value.toString(value.showCN() ? QStringLiteral("CN") : QStringLiteral("GN,SN,serialNumber")));
	button->setCursor(QCursor(Qt::PointingHandCursor));
	connect(button, &QPushButton::clicked, button, [button, c = std::move(value)]{ CertificateDetails::showCertificate(c, button->window()); });
	addItem(view, variable, button);
}

QLabel* SignatureDialog::itemLabel(const QString &text)
{
	auto *label = new QLabel(text);
	label->setTextFormat(Qt::PlainText);
	label->setToolTip(Qt::convertFromPlainText(text));
	label->setFocusPolicy(Qt::TabFocus);
	label->setTextInteractionFlags(Qt::TextSelectableByMouse|Qt::TextSelectableByKeyboard);
	return label;
}
