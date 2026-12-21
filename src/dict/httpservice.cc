/* This file is part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#include "httpservice.hh"
#include "audiolink.hh"
#include "htmlescape.hh"
#include "text.hh"
#include "globalbroadcaster.hh"

#include <QUrl>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QStringDecoder>
#include <QDir>
#include <QFileInfo>

namespace HttpService {

using namespace Dictionary;
using std::string;
using std::vector;

namespace {

/// Expand %P:key%, %GDWORD% and %GDSEARCH% placeholders in a single pass over
/// the original template, so that replacement values are never rescanned.
/// When percentEncode is set (URL templates), the query word and the search
/// text get percent-encoded. Unknown parameter keys are left untouched.
QString expandTemplate( const QString & tmpl,
                        const QString & word,
                        const QString & searchBarText,
                        const Config::HttpService & svc,
                        bool percentEncode )
{
  static const QRegularExpression placeholderRx( QStringLiteral( "%P:([^%]+)%|%GDWORD%|%GDSEARCH%" ) );

  QString result;
  qsizetype pos = 0;

  auto it = placeholderRx.globalMatch( tmpl );
  while ( it.hasNext() ) {
    auto match = it.next();
    result += tmpl.mid( pos, match.capturedStart() - pos );

    QString value = match.captured( 0 );
    if ( value.startsWith( QLatin1String( "%P:" ) ) ) {
      // Trimmed here so that templates like "%P: token %" match the
      // parameter keys the editor saves (it trims on collection too).
      const QString key = match.captured( 1 ).trimmed();
      for ( const auto & p : svc.params ) {
        if ( p.first == key ) {
          value = p.second;
          break;
        }
      }
    }
    else if ( value == QLatin1String( "%GDWORD%" ) ) {
      value = percentEncode ? QString::fromUtf8( QUrl::toPercentEncoding( word ) ) : word;
    }
    else {
      value = percentEncode ? QString::fromUtf8( QUrl::toPercentEncoding( searchBarText ) ) : searchBarText;
    }

    result += value;
    pos = match.capturedEnd();
  }

  result += tmpl.mid( pos );
  return result;
}

/// Decode the response body to UTF-8 text according to the charset declared
/// in the Content-Type header; fall back to the raw bytes (assumed UTF-8).
string decodeBody( const QNetworkReply * reply, const QByteArray & output )
{
  const QString contentType = QString::fromLatin1( reply->header( QNetworkRequest::ContentTypeHeader ).toByteArray() );
  const qsizetype idx       = contentType.indexOf( QLatin1String( "charset=" ), 0, Qt::CaseInsensitive );
  if ( idx >= 0 ) {
    qsizetype start = idx + static_cast< qsizetype >( strlen( "charset=" ) );
    qsizetype end   = start;
    while ( end < contentType.size() && contentType[ end ] != QLatin1Char( ';' )
            && contentType[ end ] != QLatin1Char( ' ' ) ) {
      ++end;
    }
    QString charset = contentType.mid( start, end - start );
    if ( charset.startsWith( QLatin1Char( '"' ) ) && charset.endsWith( QLatin1Char( '"' ) ) && charset.size() >= 2 ) {
      charset = charset.mid( 1, charset.size() - 2 );
    }

    const QByteArray charsetName = charset.toLatin1();
    QStringDecoder decoder( charsetName.constData() );
    if ( decoder.isValid() ) {
      QString decoded = decoder.decode( output );
      // Embedded NUL bytes would be silently truncated by consumers that
      // treat the text as a C string (e.g. Html::preformat).
      decoded.remove( QChar( 0 ) );
      return decoded.toStdString();
    }
  }

  QString fallback = QString::fromUtf8( output );
  fallback.remove( QChar( 0 ) );
  return fallback.toStdString();
}

/// Strip active content from a remote HTML fragment before it is inserted
/// into the article document: <script> elements (the article view executes
/// JavaScript, so untrusted scripts must never reach its context), inline
/// event-handler attributes and javascript: URLs. Passive markup (styles,
/// images, nested iframes) is kept.
string sanitizeHtml( const string & html )
{
  static const QRegularExpression scriptRx( QStringLiteral( "<script\\b[^>]*>[\\s\\S]*?</script>|<script\\b[^>]*/?>" ),
                                            QRegularExpression::CaseInsensitiveOption );
  static const QRegularExpression onAttrRx( QStringLiteral( "\\son\\w+\\s*=\\s*(\"[^\"]*\"|'[^']*'|[^\\s>]+)" ),
                                            QRegularExpression::CaseInsensitiveOption );
  static const QRegularExpression jsUrlRx( QStringLiteral( "href\\s*=\\s*(\"|')\\s*javascript:[^\"']*(\"|')" ),
                                           QRegularExpression::CaseInsensitiveOption );

  QString text = QString::fromStdString( html );
  text.remove( scriptRx );
  text.remove( onAttrRx );
  text.replace( jsUrlRx, QStringLiteral( "href=\"#\"" ) );
  return text.toStdString();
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

sptr< WordSearchRequest > HttpServiceDictionary::prefixMatch( const std::u32string & /*word*/, unsigned long )
{
  sptr< WordSearchRequestInstant > sr = std::make_shared< WordSearchRequestInstant >();

  sr->setUncertain( true );

  return sr;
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
    dictionaryIcon = QIcon( ":/icons/icon32_http.svg" );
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

// Out-of-line definitions for the request classes declared in
// httpservice.hh.

HttpServiceDataRequest::HttpServiceDataRequest( const QString & word,
                                                const QString & searchBarText,
                                                const Config::HttpService & svc_,
                                                QNetworkAccessManager & mgr ):
  svc( svc_ )
{
  QString urlStr = HttpService::expandTemplate( svc.urlTemplate, word, searchBarText, svc, true );

  QUrl url( urlStr );
  if ( !url.isValid() ) {
    setErrorString( QObject::tr( "Invalid URL: " ) + urlStr );
    finish();
    return;
  }

  QNetworkRequest request( url );
  request.setTransferTimeout( 30000 );

  for ( const auto & h : svc.headers ) {
    request.setRawHeader( h.first.toUtf8(),
                          HttpService::expandTemplate( h.second, word, searchBarText, svc, false ).toUtf8() );
  }

  if ( svc.method.compare( QLatin1String( "POST" ), Qt::CaseInsensitive ) == 0 ) {
    QByteArray body = HttpService::expandTemplate( svc.bodyTemplate, word, searchBarText, svc, false ).toUtf8();
    reply           = mgr.post( request, body );
  }
  else {
    reply = mgr.get( request );
  }

  connect( reply, &QNetworkReply::finished, this, &HttpServiceDataRequest::replyFinished );
}

HttpServiceDataRequest::~HttpServiceDataRequest()
{
  if ( reply ) {
    reply->deleteLater();
  }
}

void HttpServiceDataRequest::cancel()
{
  if ( reply ) {
    disconnect( reply, &QNetworkReply::finished, this, &HttpServiceDataRequest::replyFinished );
    reply->abort();
    reply->deleteLater();
    reply = nullptr;
  }
  finish();
}

void HttpServiceDataRequest::replyFinished()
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

  std::string result;
  if ( svc.type == Config::HttpService::PlainText ) {
    result = R"(<div class="http_plaintext">)";
    result += Html::preformat( HttpService::decodeBody( reply, output ) );
    result += "</div>";
  }
  else {
    // Insert the response HTML directly into the article so that it inherits
    // article-wide features (DarkReader, zoom, selection). Active content is
    // stripped first -- see HttpService::sanitizeHtml().
    result = R"(<div class="http_html">)";
    result += HttpService::sanitizeHtml( HttpService::decodeBody( reply, output ) );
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

HttpServiceAudioRequest::HttpServiceAudioRequest( const QString & word,
                                                  const Config::HttpService & svc,
                                                  QNetworkAccessManager & mgr )
{
  // Take the search bar text at playback time, so %GDSEARCH% works for
  // audio requests as well.
  const QString searchBarText = GlobalBroadcaster::instance()->translateLineText;

  QString urlStr = HttpService::expandTemplate( svc.urlTemplate, word, searchBarText, svc, true );

  QUrl url( urlStr );
  if ( !url.isValid() ) {
    setErrorString( QObject::tr( "Invalid URL: " ) + urlStr );
    finish();
    return;
  }

  QNetworkRequest request( url );
  request.setTransferTimeout( 30000 );

  for ( const auto & h : svc.headers ) {
    request.setRawHeader( h.first.toUtf8(),
                          HttpService::expandTemplate( h.second, word, searchBarText, svc, false ).toUtf8() );
  }

  if ( svc.method.compare( QLatin1String( "POST" ), Qt::CaseInsensitive ) == 0 ) {
    QByteArray body = HttpService::expandTemplate( svc.bodyTemplate, word, searchBarText, svc, false ).toUtf8();
    reply           = mgr.post( request, body );
  }
  else {
    reply = mgr.get( request );
  }

  connect( reply, &QNetworkReply::finished, this, &HttpServiceAudioRequest::replyFinished );
}

HttpServiceAudioRequest::~HttpServiceAudioRequest()
{
  if ( reply ) {
    reply->deleteLater();
  }
}

void HttpServiceAudioRequest::cancel()
{
  if ( reply ) {
    disconnect( reply, &QNetworkReply::finished, this, &HttpServiceAudioRequest::replyFinished );
    reply->abort();
    reply->deleteLater();
    reply = nullptr;
  }
  finish();
}

void HttpServiceAudioRequest::replyFinished()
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

// Reopen the anonymous namespace to define the dictionary methods that
// instantiate the request classes declared above.

namespace HttpService {
namespace {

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
    // Always prepend a slash: the playback resolver strips exactly one
    // leading slash from the path. The word itself is percent-encoded into
    // an opaque path token so that filesystem-hostile spellings (leading
    // slashes, ".." segments, backslashes) can never reach the resource
    // name validation; getResource() decodes it back.
    url.setPath( "/" + QString::fromUtf8( QUrl::toPercentEncoding( word ) ) );

    string ref = string( "\"" ) + url.toEncoded().data() + "\"";

    addAudioLink( url.toEncoded(), getId() );

    result += "<a href=" + ref + R"( class="audio-play-icon"></a>)";
    result += "<a href=" + ref + ">" + Html::escape( QString::fromStdU32String( str ) ) + "</a>";
    result += "</div></div>";

    auto ret = std::make_shared< DataRequestInstant >( true );
    ret->appendString( result );
    return ret;
  }

  return std::make_shared< HttpServiceDataRequest >( word, GlobalBroadcaster::instance()->translateLineText, svc, mgr );
}

sptr< DataRequest > HttpServiceDictionary::getResource( const string & name )
{
  if ( svc.type != Config::HttpService::Audio ) {
    return std::make_shared< DataRequestInstant >( false );
  }

  // The audio link carries the word percent-encoded as an opaque resource
  // token (see getArticle); decode it back into the actual query word.
  return std::make_shared< HttpServiceAudioRequest >(
    QUrl::fromPercentEncoding( QByteArray( name.data(), name.size() ) ),
    svc,
    mgr );
}

} // namespace
} // namespace HttpService
