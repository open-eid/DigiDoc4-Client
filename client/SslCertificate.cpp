// SPDX-FileCopyrightText: Estonian Information System Authority
// SPDX-License-Identifier: LGPL-2.1-or-later

#include "SslCertificate.h"

#include "CheckConnection.h"
#include "Common.h"
#include "Utils.h"

#include <digidocpp/Exception.h>
#include <digidocpp/crypto/X509Cert.h>

#include <QtCore/QDebug>
#include <QtCore/QRegularExpression>
#include <QtCore/QStringList>
#include <QtCore/QTimer>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#include <QtNetwork/QSslKey>

#include <openssl/core_names.h>
#include <openssl/ocsp.h>
#include <openssl/x509v3.h>

#include <utility>

template<typename> struct free_argument;
template<class T, class R>
struct free_argument<R (*)(T *)>
{
	using type = T;
};
template<class T, class R>
struct free_argument<R (&)(T *)>
{
	using type = T;
};

template<class T>
static auto toQByteArray(T &x)
{
    const auto *str = std::to_address(x);
    return QByteArray((const char*)ASN1_STRING_get0_data(str),
                      ASN1_STRING_length(str));
}

template <auto Func, auto Free>
static auto d2iDer(const QByteArray &der)
{
	const auto *p = (const unsigned char*)der.constData();
	auto result = make_unique_ptr<Free>(der.isEmpty() || !std::in_range<long>(der.size()) ?
		nullptr : Func(nullptr, &p, long(der.size())));
	if(p != (const unsigned char*)der.constEnd())
		result.reset();
	return result;
}

template <auto Func, typename Arg>
static QByteArray i2dDer(Arg arg)
{
	QByteArray der;
	if(!arg)
		return der;
	der.resize(Func(arg, nullptr));
	if(auto *p = (unsigned char*)der.data(); der.isEmpty() || Func(arg, &p) != der.size())
		der.clear();
	return der;
}

size_t qHash(const SslCertificate &cert) { return qHash(cert.digest()); }

SslCertificate::SslCertificate() = default;

SslCertificate::SslCertificate( const QByteArray &data, QSsl::EncodingFormat format )
: QSslCertificate( data, format ) {}

SslCertificate::SslCertificate( const QSslCertificate &cert )
: QSslCertificate( cert ) {}

QString SslCertificate::issuerInfo( const QByteArray &tag ) const
{ return QSslCertificate::issuerInfo(tag).join(' '); }

QString SslCertificate::issuerInfo( QSslCertificate::SubjectInfo subject ) const
 { return QSslCertificate::issuerInfo(subject).join(' '); }

QString SslCertificate::subjectInfo( const QByteArray &tag ) const
 { return QSslCertificate::subjectInfo(tag).join(' '); }

QString SslCertificate::subjectInfo( QSslCertificate::SubjectInfo subject ) const
{ return QSslCertificate::subjectInfo(subject).join(' '); }

template<auto D>
auto SslCertificate::extension(int nid) const
{
	using T = typename free_argument<decltype(D)>::type;
	return make_unique_ptr<D>(static_cast<T*>(handle() ? X509_get_ext_d2i((X509*)handle(), nid, nullptr, nullptr) : nullptr));
}

QMultiHash<SslCertificate::AuthorityInfoAccess, QString> SslCertificate::authorityInfoAccess() const
{
	QMultiHash<AuthorityInfoAccess, QString> result;
	auto info = extension<AUTHORITY_INFO_ACCESS_free>(NID_info_access);
	if(!info)
		return result;
	for(int i = 0; i < sk_ACCESS_DESCRIPTION_num(info.get()); ++i)
	{
		ACCESS_DESCRIPTION *ad = sk_ACCESS_DESCRIPTION_value(info.get(), i);
		if(ad->location->type != GEN_URI)
			continue;
		switch(OBJ_obj2nid(ad->method))
		{
		case NID_ad_OCSP:
			result.insert(ad_OCSP, toQByteArray(ad->location->d.uniformResourceIdentifier));
			break;
		case NID_ad_ca_issuers:
			result.insert(ad_CAIssuers, toQByteArray(ad->location->d.uniformResourceIdentifier));
			break;
		default: break;
		}
	}
	return result;
}

QByteArray SslCertificate::authorityKeyIdentifier() const
{
	auto id = extension<AUTHORITY_KEYID_free>(NID_authority_key_identifier);
	return id && id->keyid ? toQByteArray(id->keyid) : QByteArray();
}

QHash<SslCertificate::EnhancedKeyUsage,QString> SslCertificate::enhancedKeyUsage() const
{
	auto usage = extension<EXTENDED_KEY_USAGE_free>(NID_ext_key_usage);
	if(!usage)
		return { {All, tr("All application policies")} };

	QHash<EnhancedKeyUsage,QString> list;
	for(int i = 0; i < sk_ASN1_OBJECT_num(usage.get()); ++i)
	{
		ASN1_OBJECT *obj = sk_ASN1_OBJECT_value(usage.get(), i);
		switch( OBJ_obj2nid( obj ) )
		{
		case NID_client_auth:
			list[ClientAuth] = tr("Proves your identity to a remote computer"); break;
		case NID_server_auth:
			list[ServerAuth] = tr("Ensures the identity of a remote computer"); break;
		case NID_email_protect:
			list[EmailProtect] = tr("Protects email messages"); break;
		case NID_OCSP_sign:
			list[OCSPSign] = tr("OCSP signing"); break;
		case NID_time_stamp:
			list[TimeStamping] = tr("Time Stamping"); break;
		default: break;
		}
	}
	return list;
}

bool SslCertificate::isCA() const
{
	auto cons = extension<BASIC_CONSTRAINTS_free>(NID_basic_constraints);
	return cons && cons->ca > 0;
}

QString SslCertificate::keyName() const
{
	switch(publicKey().algorithm())
	{
	case QSsl::Dsa:
		return QStringLiteral("DSA (%1)").arg( publicKey().length() );
	case QSsl::Rsa:
		return QStringLiteral("RSA (%1)").arg( publicKey().length() );
	default:
#ifndef OPENSSL_NO_ECDSA
		if(X509 *c = (X509*)handle())
		{
			QByteArray group(64, 0);
			size_t size = group.size();
			EVP_PKEY *key = X509_get0_pubkey(c);
			if(EVP_PKEY_get_utf8_string_param(key, OSSL_PKEY_PARAM_GROUP_NAME, group.data(), group.size(), &size) == 1)
			{
				group.resize(size);
				return group;
			}
		}
#endif
	}
	return tr("Unknown");
}

QHash<SslCertificate::KeyUsage,QString> SslCertificate::keyUsage() const
{
	QHash<KeyUsage,QString> list;
	auto keyusage = extension<ASN1_BIT_STRING_free>(NID_key_usage);
	if(!keyusage)
		return list;
	for( int n = 0; n < 9; ++n )
	{
		if(!ASN1_BIT_STRING_get_bit(keyusage.get(), n))
			continue;
		switch( n )
		{
		case DigitalSignature: list[KeyUsage(n)] = tr("Digital signature"); break;
		case NonRepudiation: list[KeyUsage(n)] = tr("Non repudiation"); break;
		case KeyEncipherment: list[KeyUsage(n)] = tr("Key encipherment"); break;
		case DataEncipherment: list[KeyUsage(n)] = tr("Data encipherment"); break;
		case KeyAgreement: list[KeyUsage(n)] = tr("Key agreement"); break;
		case KeyCertificateSign: list[KeyUsage(n)] = tr("Key certificate sign"); break;
		case CRLSign: list[KeyUsage(n)] = tr("CRL sign"); break;
		case EncipherOnly: list[KeyUsage(n)] = tr("Encipher only"); break;
		case DecipherOnly: list[KeyUsage(n)] = tr("Decipher only"); break;
		default: break;
		}
	}
	return list;
}

QString SslCertificate::personalCode() const
{
	// https://www.etsi.org/deliver/etsi_en/319400_319499/31941201/01.01.01_60/en_31941201v010101p.pdf
	static const QStringList types {"PAS", "IDC", "PNO", "TAX", "TIN"};
	QString data = subjectInfo(QSslCertificate::SerialNumber);
	if(data.size() > 6 && (types.contains(data.left(3)) || data[2] == ':') && data[5] == '-')
		return data.mid(6);
	if(!data.isEmpty())
		return data;
	return QString(serialNumber()).remove(':');
}

QStringList SslCertificate::policies() const
{
	QStringList list;
	auto cp = extension<CERTIFICATEPOLICIES_free>(NID_certificate_policies);
	if( !cp )
		return list;

	for(int i = 0; i < sk_POLICYINFO_num(cp.get()); ++i)
	{
		POLICYINFO *pi = sk_POLICYINFO_value(cp.get(), i);
		QByteArray buf(OBJ_obj2txt(nullptr, 0, pi->policyid, 1), 0);
		if(!buf.isEmpty() && OBJ_obj2txt(buf.data(), int(buf.size() + 1), pi->policyid, 1) == buf.size())
			list.append(buf);
	}
	return list;
}

bool SslCertificate::showCN() const
{ return subjectInfo( "GN" ).isEmpty() && subjectInfo( "SN" ).isEmpty(); }

QString SslCertificate::signatureAlgorithm() const
{
	if(!handle())
		return {};
	const X509_ALGOR *algo = nullptr;
	X509_get0_signature(nullptr, &algo, (X509*)handle());
	QByteArray buf(50, 0);
	i2t_ASN1_OBJECT(buf.data(), buf.size(), algo->algorithm);
	return buf;
}

QByteArray SslCertificate::subjectKeyIdentifier() const
{
	auto id = extension<ASN1_OCTET_STRING_free>(NID_subject_key_identifier);
	return !id ? QByteArray() : toQByteArray(id);
}

QString SslCertificate::toString( const QString &format ) const
{
	static const QRegularExpression r(QStringLiteral("[a-zA-Z]+"));
	QString ret = format;
	QRegularExpressionMatch match;
	for(int pos = 0; (match = r.match(ret, pos)).hasMatch(); ) {
		QString cap = match.captured();
		QString si = cap == QLatin1String("serialNumber") ? personalCode() : subjectInfo(cap.toLatin1());
		ret.replace(match.capturedStart(), cap.size(), si);
		pos = match.capturedStart() + si.size();
	}
	return ret;
}

SslCertificate::CertType SslCertificate::type() const
{
	// https://www.id.ee/sites/default/files/documents/2026-10/cp_esteid_01.10.2018_v1.0.pdf
	for(const QString &policy: policies())
	{
		QStringView p = policy;
		if(p.startsWith(QLatin1String("2.999.")))
			p = p.sliced(6);
		if(p.startsWith(QLatin1String("1.3.6.1.4.1.10015.1.3")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.10015.11.1")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.10015.3.3")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.10015.3.11")))
			return MobileIDType;
		if(p.startsWith(QLatin1String("1.3.6.1.4.1.10015.7.1")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.10015.7.3")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.10015.2.1")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.10015.3.7")))
			return TempelType;
		if(p.startsWith(QLatin1String("1.3.6.1.4.1.51361.1.1.3")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.51361.1.2.3")))
			return DigiIDType;
		if(p.startsWith(QLatin1String("1.3.6.1.4.1.51361.1.1.4")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.51361.1.2.4")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.51361.2.1.6")))
			return EResidentType;
		if(p.startsWith(QLatin1String("1.3.6.1.4.1.51361.1.1")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.51361.1.2")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.51361.2.1")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.51455.1.1")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.51455.1.2")) ||
			p.startsWith(QLatin1String("1.3.6.1.4.1.51455.2.1")))
			return EstEidType;
	}

	// Check qcStatements extension according to ETSI EN 319 412-5
	if(QByteArray der = toDer(); !der.isNull())
	{
		try {
			digidoc::X509Cert x509Cert((const unsigned char*)der.constData(),
									   size_t(der.size()), digidoc::X509Cert::Der);
			for(const std::string &statement: x509Cert.qcStatements())
			{
				if(statement == digidoc::X509Cert::QCT_ESEAL)
					return TempelType;
			}
		} catch (const digidoc::Exception &e) {
			qWarning() << "digidoc::X509Cert error:" << QString::fromStdString(e.msg());
		}
	}
	return UnknownType;
}

static SslCertificate::Validity validateResponse(const QByteArray &respData, X509 *issuerCert, OCSP_REQUEST *ocspReq, OCSP_CERTID *certId)
{
	using enum SslCertificate::Validity;
	// Parse response
	auto resp = d2iDer<d2i_OCSP_RESPONSE, OCSP_RESPONSE_free>(respData);
	if(!resp || OCSP_response_status(resp.get()) != OCSP_RESPONSE_STATUS_SUCCESSFUL)
		return Error;

	// Validate response
	auto basic = make_unique_ptr<OCSP_BASICRESP_free>(OCSP_response_get1_basic(resp.get()));
	if(!basic)
		return Error;
	auto store = make_unique_ptr<X509_STORE_free>(X509_STORE_new());
	if(!store || !X509_STORE_add_cert(store.get(), issuerCert))
		return Error;
	if(OCSP_basic_verify(basic.get(), nullptr, store.get(), OCSP_PARTIAL_CHAIN) <= 0)
		return Invalid;
	if(OCSP_check_nonce(ocspReq, basic.get()) == 0)
		return Invalid;
	int status = -1;
	ASN1_GENERALIZEDTIME *thisUpdate{}, *nextUpdate{};
	if(OCSP_resp_find_status(basic.get(), certId, &status, nullptr, nullptr, &thisUpdate, &nextUpdate) <= 0)
		return Unknown;
	if(OCSP_check_validity(thisUpdate, nextUpdate, 5 * 60, 15 * 60) != 1)
		return Invalid;
	return SslCertificate::Validity(status);
}

void SslCertificate::validateOnline(QObject *context, std::function<void (Validity)> &&callback) const
{
	QMultiHash<SslCertificate::AuthorityInfoAccess,QString> urls = authorityInfoAccess();
	QString issuerUrl = urls.value(ad_CAIssuers), ocspUrl = urls.value(ad_OCSP);
	if(issuerUrl.isEmpty() || ocspUrl.isEmpty())
		return callback(Error);

	// Deleting the context cancels the requests and the callback
	auto *m = new LimitedNAM(context);
	auto done = [m, callback = std::move(callback)](Validity result) {
		m->deleteLater();
		callback(result);
	};

	// Get issuer
	QNetworkRequest r(issuerUrl);
	r.setRawHeader("User-Agent", QStringLiteral("%1/%2 (%3)")
		.arg(QCoreApplication::applicationName(), QCoreApplication::applicationVersion(), Common::applicationOs()).toUtf8());
	r.setTransferTimeout(15000);
	QNetworkReply *repl = m->get(r);
	// The transfer timeout restarts with every byte, so a trickling response needs a deadline
	QTimer::singleShot(30000, repl, &QNetworkReply::abort);
	QObject::connect(repl, &QNetworkReply::finished, m, [self = *this, ocspUrl, r, repl, m, done]() mutable {
		QSslCertificate issuer(repl->readAll(), QSsl::Der);
		repl->deleteLater();
		if(issuer.isNull())
			return done(Error);

		// Verify cert
		auto *cert = static_cast<X509 *>(self.handle());
		auto *issuerCert = static_cast<X509 *>(issuer.handle());
		if(EVP_PKEY *issuerKey = X509_get0_pubkey(issuerCert);
			!issuerKey ||
			X509_check_issued(issuerCert, cert) != X509_V_OK ||
			X509_verify(cert, issuerKey) != 1)
			return done(Invalid);

		// Build request
		std::shared_ptr<OCSP_REQUEST> ocspReq(OCSP_REQUEST_new(), OCSP_REQUEST_free);
		if(!ocspReq)
			return done(Error);
		OCSP_CERTID *certId = OCSP_cert_to_id(nullptr, cert, issuerCert);
		if(!OCSP_request_add0_id(ocspReq.get(), certId) ||
			!OCSP_request_add1_nonce(ocspReq.get(), nullptr, -1))
			return done(Error);

		// Send request
		r.setUrl(ocspUrl);
		r.setHeader(QNetworkRequest::ContentTypeHeader, "application/ocsp-request");
		QNetworkReply *ocspRepl = m->post(r, i2dDer<i2d_OCSP_REQUEST>(ocspReq.get()));
		QTimer::singleShot(30000, ocspRepl, &QNetworkReply::abort);
		QObject::connect(ocspRepl, &QNetworkReply::finished, m, [ocspRepl, issuer, ocspReq, certId, done] {
			ocspRepl->deleteLater();
			done(validateResponse(ocspRepl->readAll(), static_cast<X509 *>(issuer.handle()), ocspReq.get(), certId));
		});
	});
}
