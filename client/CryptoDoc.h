// SPDX-FileCopyrightText: Estonian Information System Authority
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include "common_enums.h"
#include "DocumentModel.h"

#include <QtNetwork/QSslCertificate>

#include <memory>

#include <cdoc/Lock.h>

class QCryptoBackend;

//
// A wrapper structure for UI that contains either:
// - lock information for decryption
// - recipient certificate for encryption
//

struct CKey {
	CKey(const libcdoc::Lock& _lock) : lock(_lock) {}
	CKey(QSslCertificate rcpt_cert);

	libcdoc::Lock lock;
    QSslCertificate rcpt_cert;

	bool canDecrypt(const QSslCertificate &cert) const;
	bool isSupported() const;
	bool operator== (const CKey& rhs) const;
};

class CryptoDoc final: public QObject
{
	Q_OBJECT
public:
	CryptoDoc(QObject *parent = nullptr);
	~CryptoDoc() final;

	bool supportsSymmetricKeys() const;
	bool addEncryptionKey(const CKey& key);
	void clear(const QString &file = {}, int version = -1);
	bool decrypt(const libcdoc::Lock &lock, QByteArray secret, std::unique_ptr<QCryptoBackend> &&backend);
	bool encrypt(const QString &filename = {}, const QString& label = {}, QByteArray secret = {});
	DocumentModel* documentModel() const;
	QString fileName() const;
	const std::vector<CKey>& keys() const;
	bool move(const QString &to);
	bool open(const QString &file);
	void removeKey(unsigned int id);
	void clearKeys();
	bool saveCopy(const QString &filename);
	ria::qdigidoc4::ContainerState state() const;

private:
	struct Private;
	Private *d;

	friend class CDocumentModel;
};

class CDocumentModel final: public DocumentModel
{
	Q_OBJECT
public:
	bool addFile(const QString &file, const QString &mime = QStringLiteral("application/octet-stream")) final;
	quint64 fileSize(int row) const final;
	void open(int row) final;
	bool removeRow(int row) final;
	int rowCount() const final;
	QString save(int row, const QString &path) const final;

private:
	CDocumentModel(CryptoDoc::Private *doc);
	Q_DISABLE_COPY(CDocumentModel)

	QString containerName() const final;
	QString rawName(int row) const final;
	QString copy(int row, const QString &dst) const;

	CryptoDoc::Private *d;

	friend class CryptoDoc;
};
