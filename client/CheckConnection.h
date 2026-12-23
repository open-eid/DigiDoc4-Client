// SPDX-FileCopyrightText: Estonian Information System Authority
// SPDX-License-Identifier: LGPL-2.1-or-later

#pragma once

#include <QtNetwork/QNetworkReply>

class LimitedNAM final: public QNetworkAccessManager
{
public:
	using QNetworkAccessManager::QNetworkAccessManager;
protected:
	QNetworkReply *createRequest(Operation op, const QNetworkRequest &req, QIODevice *data) final
	{
		constexpr qint64 MAX_REPLY_SIZE = 1024 * 1024;
		QNetworkRequest limitedReq = req;
		limitedReq.setDecompressedSafetyCheckThreshold(MAX_REPLY_SIZE);
		auto *reply = QNetworkAccessManager::createRequest(op, limitedReq, data);
		reply->setReadBufferSize(MAX_REPLY_SIZE + 1);
		QObject::connect(reply, &QNetworkReply::metaDataChanged, reply, [reply]() {
			if(reply->header(QNetworkRequest::ContentLengthHeader).toLongLong() > MAX_REPLY_SIZE)
				reply->abort();
		});
		QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply]() {
			if(reply->bytesAvailable() > MAX_REPLY_SIZE)
				reply->abort();
		});
		QObject::connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64 total) {
			if(received > MAX_REPLY_SIZE || total > MAX_REPLY_SIZE)
				reply->abort();
		});
		return reply;
	}
};

class CheckConnection
{
public:
	bool check(const QUrl &url = QStringLiteral("https://id.eesti.ee/config.json"));
	QString errorString() const;
	QString errorDetails() const;

	static QNetworkAccessManager* setupNAM(QNetworkRequest &req, const QByteArray &add = {});
	static QSslConfiguration sslConfiguration(const QByteArray &add = {});

private:
	QNetworkReply::NetworkError m_error = QNetworkReply::NoError;
	QString qtmessage;
};
