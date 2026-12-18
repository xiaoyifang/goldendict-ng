/* This file is part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#pragma once

#include "dictionary.hh"
#include "config.hh"
#include <QNetworkAccessManager>
#include <QNetworkReply>

/// Support for templated HTTP-based services (cloud TTS, online dictionary
/// APIs and so on). Only direct responses are handled: HTML, plain text or
/// raw audio bytes.
namespace HttpService {

using std::vector;

vector< sptr< Dictionary::Class > > makeDictionaries( const Config::HttpServices &, QNetworkAccessManager & );

} // namespace HttpService

// The Q_OBJECT request classes must be declared in a header so that automoc
// picks them up; their implementation lives in httpservice.cc.

/// Performs the templated HTTP request and produces an article for
/// Html/PlainText service types.
class HttpServiceDataRequest: public Dictionary::DataRequest
{
  Q_OBJECT

  Config::HttpService svc;
  QNetworkReply * reply = nullptr;

public:

  HttpServiceDataRequest( const QString & word,
                          const QString & searchBarText,
                          const Config::HttpService & svc_,
                          QNetworkAccessManager & mgr );
  ~HttpServiceDataRequest() override;
  void cancel() override;

private slots:

  void replyFinished();
};

/// Performs the templated HTTP request and yields raw audio bytes, used by
/// the Audio service type when the user clicks the audio link.
class HttpServiceAudioRequest: public Dictionary::DataRequest
{
  Q_OBJECT

  QNetworkReply * reply = nullptr;

public:

  HttpServiceAudioRequest( const QString & word, const Config::HttpService & svc, QNetworkAccessManager & mgr );
  ~HttpServiceAudioRequest() override;
  void cancel() override;

private slots:

  void replyFinished();
};
