/* This file is part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#include "httpservice.hh"
#include "audiolink.hh"
#include "htmlescape.hh"
#include "text.hh"
#include "utils.hh"
#include "globalbroadcaster.hh"

#include <QUrl>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QDir>
#include <QFileInfo>

namespace HttpService {

using namespace Dictionary;
using std::string;
using std::vector;

namespace {

/// Expand %P:key%, %GDWORD% and %GDSEARCH% placeholders. When percentEncode
/// is set (URL templates), the query word gets percent-encoded.
QString expandTemplate( const QString & tmpl,
                        const QString & word,
                        const QString & searchBarText,
                        const Config::HttpService & svc,
                        bool percentEncode )
{
  QString result = tmpl;

  for ( const auto & p : svc.params ) {
    result.replace( "%P:" + p.first + "%", p.second );
  }

  if ( result.indexOf( "%GDWORD%" ) >= 0 ) {
    result.replace( "%GDWORD%", percentEncode ? QString::fromUtf8( QUrl::toPercentEncoding( word ) ) : word );
  }
  if ( result.indexOf( "%GDSEARCH%" ) >= 0 ) {
    result.replace( "%GDSEARCH%", percentEncode ? QString::fromUtf8( QUrl::toPercentEncoding( searchBarText ) )
                                                : searchBarText );
  }

  return result;
}

class HttpServiceDictionary: public Dictionary::Class
{
  Config::HttpService svc;
  QNetworkAccessManager & mgr;
  QString dictionaryDescription;

public:

  HttpServiceDictionary( const Config::HttpService & svc_, QNetworkAccessManager & mgr_ ):
    Dictionary::Class( svc_.id.toStdString(), vector< string >() ),
    svc( svc_ ),
    mgr( mgr_ )
  {
    dictionaryDescription = QObject::tr( "Http Service Url:" ) + svc.method + " " + svc.urlTemplate + "<br><br>"
      + QObject::tr( "In the request, \"%GDWORD%\" will be replaced with the word being searched, "
                     "\"%GDSEARCH%\" with the text in the search bar and \"%P:key%\" with the "
                     "corresponding value from the parameters table." );
  }

  const QString & getDescription() override
  {
    return dictionaryDescription;
  }

  string getName() noexcept override
  {
    return svc.name.toUtf8().data();
  }

  unsigned long getArticleCount() noexcept override
  {
    return 0;
  }

  unsigned long getWordCount() noexcept override
  {
    return 0;
  }

  sptr< WordSearchRequest > prefixMatch( const std::u32string & word, unsigned long ) override;

  sptr< DataRequest >
  getArticle( const std::u32string &, const vector< std::u32string > & alts, const std::u32string &, bool ) override;

  sptr< DataRequest > getResource( const string & name ) override;

protected:

  void loadIcon() noexcept override;
};

/// Performs the templated HTTP request and produces an article for
/// Html/PlainText service types.
class HttpServiceDataRequest: public DataRequest
{
  Q_OBJECT

  Config::HttpService svc;
  QNetworkReply * reply = nullptr;

public:

  HttpServiceDataRequest( const QString & word,
                          const QString & searchBarText,
                          const Config::HttpService & svc_,
                          QNetworkAccessManager & mgr ):
    svc( svc_ )
  {
    QString urlStr = expandTemplate( svc.urlTemplate, word, searchBarText, svc, true );

    QUrl url( urlStr );
    if ( !url.isValid() ) {
      setErrorString( QObject::tr( "Invalid URL: " ) + urlStr );
      finish();
      return;
    }

    QNetworkRequest request( url );
    request.setTransferTimeout( 30000 );

    for ( const auto & h : svc.headers ) {
      request.setRawHeader( h.first.toUtf8(), expandTemplate( h.second, word, searchBarText, svc, false ).toUtf8() );
    }

    if ( svc.method.compare( QLatin1String( "POST" ), Qt::CaseInsensitive ) == 0 ) {
      QByteArray body = expandTemplate( svc.bodyTemplate, word, searchBarText, svc, false ).toUtf8();
      reply           = mgr.post( request, body );
    }
    else {
      reply = mgr.get( request );
    }

    connect( reply, &QNetworkReply::finished, this, &HttpServiceDataRequest::replyFinished );
  }

  ~HttpServiceDataRequest() override
  {
    if ( reply ) {
      reply->deleteLater();
    }
  }

  void cancel() override
  {
    if ( reply ) {
      disconnect( reply, &QNetworkReply::finished, this, &HttpServiceDataRequest::replyFinished );
      reply->abort();
      reply->deleteLater();
      reply = nullptr;
    }
    finish();
  }

private slots:

  void replyFinished()
  {
    if ( isFinished() ) {
      return;
    }

    if ( reply->error() != QNetworkReply::NoError ) {
      setErrorString( reply->errorString() );
      finish();
      return;
    }

    QByteArray output = reply->readAll();

    string result;
    if ( svc.type == Config::HttpService::PlainText ) {
      result = R"(<div class="http_plaintext">)";
      result += Html::preformat( output.data() );
      result += "</div>";
    }
    else {
      result = R"(<div class="http_html">)";
      result += output.data();
      result += "</div>";
    }

    {
      QMutexLocker _( &dataMutex );
      data.resize( result.size() );
      memcpy( data.data(), result.data(), data.size() );
      hasAnyData = true;
    }

    finish();
  }
};

/// Performs the templated HTTP request and yields raw audio bytes, used by
/// the Audio service type when the user clicks the audio link.
class HttpServiceAudioRequest: public DataRequest
{
  Q_OBJECT

  QNetworkReply * reply = nullptr;

public:

  HttpServiceAudioRequest( const QString & word,
                           const Config::HttpService & svc,
                           QNetworkAccessManager & mgr )
  {
    QString urlStr = expandTemplate( svc.urlTemplate, word, QString(), svc, true );

    QUrl url( urlStr );
    if ( !url.isValid() ) {
      setErrorString( QObject::tr( "Invalid URL: " ) + urlStr );
      finish();
      return;
    }

    QNetworkRequest request( url );
    request.setTransferTimeout( 30000 );

    for ( const auto & h : svc.headers ) {
      request.setRawHeader( h.first.toUtf8(), expandTemplate( h.second, word, QString(), svc, false ).toUtf8() );
    }

    if ( svc.method.compare( QLatin1String( "POST" ), Qt::CaseInsensitive ) == 0 ) {
      QByteArray body = expandTemplate( svc.bodyTemplate, word, QString(), svc, false ).toUtf8();
      reply           = mgr.post( request, body );
    }
    else {
      reply = mgr.get( request );
    }

    connect( reply, &QNetworkReply::finished, this, &HttpServiceAudioRequest::replyFinished );
  }

  ~HttpServiceAudioRequest() override
  {
    if ( reply ) {
      reply->deleteLater();
    }
  }

  void cancel() override
  {
    if ( reply ) {
      disconnect( reply, &QNetworkReply::finished, this, &HttpServiceAudioRequest::replyFinished );
      reply->abort();
      reply->deleteLater();
      reply = nullptr;
    }
    finish();
  }

private slots:

  void replyFinished()
  {
    if ( isFinished() ) {
      return;
    }

    if ( reply->error() != QNetworkReply::NoError ) {
      setErrorString( reply->errorString() );
      finish();
      return;
    }

    QByteArray output = reply->readAll();

    {
      QMutexLocker _( &dataMutex );
      data.resize( output.size() );
      if ( !output.isEmpty() ) {
        memcpy( data.data(), output.constData(), output.size() );
      }
      hasAnyData = !output.isEmpty();
    }

    finish();
  }
};

sptr< WordSearchRequest > HttpServiceDictionary::prefixMatch( const std::u32string & /*word*/, unsigned long )
{
  sptr< WordSearchRequestInstant > sr = std::make_shared< WordSearchRequestInstant >();

  sr->setUncertain( true );

  return sr;
}

sptr< DataRequest > HttpServiceDictionary::getArticle( const std::u32string & str,
                                                       const vector< std::u32string > & /*alts*/,
                                                       const std::u32string & /*context*/,
                                                       bool /*ignoreDiacritics*/ )
{
  QString word = QString::fromStdU32String( str );

  if ( svc.type == Config::HttpService::Audio ) {
    string result = "<div class=\"audio-play\"><div class=\"audio-play-item\">";

    QUrl url;
    url.setScheme( "gdau" );
    url.setHost( QString::fromUtf8( getId().c_str() ) );
    url.setPath( Utils::Url::ensureLeadingSlash( word ) );

    string ref = string( "\"" ) + url.toEncoded().data() + "\"";

    addAudioLink( url.toEncoded(), getId() );

    result += "<a href=" + ref + R"( class="audio-play-icon"></a>)";
    result += "<a href=" + ref + ">" + Html::escape( Text::toUtf8( str ) ) + "</a>";
    result += "</div></div>";

    auto ret = std::make_shared< DataRequestInstant >( true );
    ret->appendString( result );
    return ret;
  }

  return std::make_shared< HttpServiceDataRequest >( word,
                                                     GlobalBroadcaster::instance()->translateLineText,
                                                     svc,
                                                     mgr );
}

sptr< DataRequest > HttpServiceDictionary::getResource( const string & name )
{
  if ( svc.type != Config::HttpService::Audio ) {
    return std::make_shared< DataRequestInstant >( false );
  }

  return std::make_shared< HttpServiceAudioRequest >( QString::fromUtf8( name.data() ), svc, mgr );
}

void HttpServiceDictionary::loadIcon() noexcept
{
  if ( dictionaryIconLoaded ) {
    return;
  }

  if ( !svc.iconFilename.isEmpty() ) {
    QFileInfo fInfo( QDir( Config::getConfigDir() ), svc.iconFilename );
    if ( fInfo.isFile() ) {
      loadIconFromFilePath( fInfo.absoluteFilePath() );
    }
  }
  if ( dictionaryIcon.isNull() ) {
    dictionaryIcon = QIcon( ":/icons/network.svg" );
  }
  dictionaryIconLoaded = true;
}

} // namespace

vector< sptr< Dictionary::Class > > makeDictionaries( const Config::HttpServices & services,
                                                      QNetworkAccessManager & mgr )

{
  vector< sptr< Dictionary::Class > > result;

  for ( const auto & service : services ) {
    if ( service.enabled ) {
      result.push_back( std::make_shared< HttpServiceDictionary >( service, mgr ) );
    }
  }

  return result;
}

} // namespace HttpService

// automoc include for Q_OBJECT should be at the very end of source code file, not inside a namespace
#include "httpservice.moc"
