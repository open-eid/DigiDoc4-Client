// SPDX-FileCopyrightText: Estonian Information System Authority
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "DigiDoc.h"

#include <QDialog>

class QDateTime;
class QLabel;
class QTreeWidget;
class SslCertificate;

class SignatureDialog final : public QDialog
{
	Q_OBJECT

public:
	explicit SignatureDialog(const DigiDocSignature &signature, QWidget *parent = nullptr);

private:
	static QLabel *itemLabel(const QString &text);
	static void addItem(QTreeWidget *view, const QString &variable, QWidget *value);
	static void addItem(QTreeWidget *view, const QString &variable, const QString &value);
	static void addItem(QTreeWidget *view, const QString &variable, const QDateTime &value);
	static void addItem(QTreeWidget *view, const QString &variable, SslCertificate cert);
};
