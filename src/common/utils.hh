/* Thin wrappers for retaining compatibility for both Qt6.x and Qt5.x */

#pragma once

#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QString>
#include <QTextDocument>
#include <QUrl>
#include <QUrlQuery>
#include <QRegularExpression>
#include <QFileInfo>
#include <QDir>
#include <QStringList>
#include <QWidget>
#include "filetype.hh"
#include <string>


using std::string;

namespace Utils {

/// Checks if the application is running under a Wayland session.
bool isWayland();
QMap< QString, QString > str2map( const QString & contextsEncoded );

inline bool isCJKChar( ushort ch )
{
  if ( ( ch >= 0x3400 && ch <= 0x9FFF ) || ( ch >= 0xF900 && ch <= 0xFAFF ) || ( ch >= 0xD800 && ch <= 0xDFFF ) )
    return true;

  return false;
}

/// Returns true when \a name, decoded from a custom-scheme resource URL path
/// (with the leading slash already removed), is safe to join onto a base
/// directory: non-empty and containing no ".." segments, treating both '/' and
/// '\\' as separators. Leading separators are permitted, because some formats
/// (e.g. MDict) conventionally use names like "\\img\\x.png"; such names still
/// stay inside the base directory -- only ".." segments can escape it.
inline bool isSafeResourceName( const QString & name )
{
  if ( name.isEmpty() ) {
    return false;
  }
  QString normalized = name;
  normalized.replace( QLatin1Char( '\\' ), QLatin1Char( '/' ) );
  const QStringList segments = normalized.split( QLatin1Char( '/' ) );
  for ( const QString & segment : segments ) {
    if ( segment == QLatin1String( ".." ) ) {
      return false;
    }
  }
  return true;
}

/// Stricter variant of isSafeResourceName() for user files: the name must in
/// addition be strictly relative -- no absolute paths (including Windows drive
/// and UNC forms, which QDir::filePath() would silently honor) and no leading
/// separators, so that "bres://user//etc/passwd" or "..%2F" style requests
/// cannot escape the user's directory.
inline bool isSafeUserFileName( const QString & name )
{
  if ( !isSafeResourceName( name ) ) {
    return false;
  }
  QString normalized = name;
  normalized.replace( QLatin1Char( '\\' ), QLatin1Char( '/' ) );
  return !QDir::isAbsolutePath( normalized );
}

/**
 * remove right end space
 */
inline QString rstrip( const QString & str )
{
  int n = str.size() - 1;
  for ( ; n >= 0; --n ) {
    if ( !str.at( n ).isSpace() ) {
      return str.left( n + 1 );
    }
  }
  return {};
}

inline uint32_t leadingSpaceCount( const QString & str )
{
  for ( int i = 0; i < str.size(); i++ ) {
    if ( str.at( i ).isSpace() ) {
      continue;
    }
    else {
      return i;
    }
  }
  return 0;
}

inline QString trimQuotes( const QString & str )
{
  const auto * begin = str.cbegin();
  const auto * end   = str.cend();
  while ( begin < end && ( end[ -1 ] == '\'' || end[ -1 ] == '\"' ) ) {
    --end;
  }
  while ( begin < end && ( *begin == '\'' || *begin == '\"' ) ) {
    begin++;
  }
  return str.sliced( begin - str.cbegin(), end - begin );
}

std::string c_string( const QString & str );
bool endsWithIgnoreCase( QByteArrayView str, QByteArrayView extension );
/**
 * remove punctuation , space, symbol
 *
 *
 * " abc, '" should be "abc"
 */
inline QString trimNonChar( const QString & str )
{
  QString remain;
  int n = str.size() - 1;
  for ( ; n >= 0; --n ) {
    auto c = str.at( n );
    if ( !c.isSpace() && !c.isSymbol() && !c.isNonCharacter() && !c.isPunct() && !c.isNull() ) {
      remain = str.left( n + 1 );
      break;
    }
  }

  n = 0;
  for ( ; n < remain.size(); n++ ) {
    auto c = remain.at( n );
    if ( !c.isSpace() && !c.isSymbol() && !c.isNonCharacter() && !c.isPunct() ) {
      return remain.mid( n );
    }
  }

  return "";
}

/**
 * str="abc\r\n\u0000" should be returned as "abc"
 * @brief rstripnull
 * @param str
 * @return
 */
inline QString rstripnull( const QString & str )
{
  int n = str.size() - 1;
  for ( ; n >= 0; --n ) {
    auto c = str.at( n );
    if ( !c.isSpace() && !c.isNull() ) {
      return str.left( n + 1 );
    }
  }
  return "";
}

inline bool isExternalLink( const QUrl & url )
{
  return url.scheme() == "http" || url.scheme() == "https" || url.scheme() == "ftp" || url.scheme() == "mailto"
    || url.scheme() == "file" || url.toString().startsWith( "//" );
}

inline bool isHtmlResources( const QUrl & url )
{
  auto fileName   = url.fileName();
  qsizetype index = fileName.lastIndexOf( "." );
  QStringList extensions{ ".css", ".woff", ".woff2", ".ttf", ".otf", ".bmp", ".jpg",  ".png", ".gif", ".tif",
                          ".wav", ".ogg",  ".oga",   ".mp3", ".mp4", ".aac", ".flac", ".mid", ".wv",  ".ape" };

  if ( index > -1 ) {
    auto ext = fileName.mid( index );
    if ( extensions.contains( ext, Qt::CaseInsensitive ) )
      return true;
  }
  // some url has the form like  https://xxxx/audio?file=***.mp3&a=1 etc links.
  for ( QString extension : extensions ) {
    if ( url.url().contains( extension, Qt::CaseInsensitive ) )
      return true;
  }
  return false;
}

inline QString escape( const QString & plain )
{
  return plain.toHtmlEscaped();
}

// should ignore key event.
inline bool ignoreKeyEvent( QKeyEvent * keyEvent )
{
  if ( keyEvent->key() == Qt::Key_Space || keyEvent->key() == Qt::Key_Backspace || keyEvent->key() == Qt::Key_Tab
       || keyEvent->key() == Qt::Key_Backtab || keyEvent->key() == Qt::Key_Escape )
    return true;
  return false;
}

inline QString json2String( const QJsonObject & json )
{
  return QString( QJsonDocument( json ).toJson( QJsonDocument::Compact ) );
}

inline QString json2String( const QJsonArray & json )
{
  return QString( QJsonDocument( json ).toJson( QJsonDocument::Compact ) );
}

inline QString json2String( const QString & str )
{
  return QString( QJsonDocument( QJsonArray{ str } ).toJson( QJsonDocument::Compact ) ).mid( 1 ).chopped( 1 );
}

inline QStringList repeat( const QString str, const int times )
{
  QStringList list;
  for ( int i = 0; i < times; i++ ) {
    list << str;
  }
  return list;
}

namespace AtomicInt {

inline int loadAcquire( const QAtomicInt & ref )
{
  return ref.loadAcquire();
}

} // namespace AtomicInt

/**
 * Get MIME type for audio file based on file path
 * @param path File path to determine MIME type for
 * @param extension Output parameter for the file extension
 * @return The determined MIME type
 */
QString getAudioMimeType( const QString & path, QString & extension );

namespace Url {

// This wrapper is created due to behavior change of the setPath() method
// See: https://bugreports.qt-project.org/browse/QTBUG-27728
//       https://codereview.qt-project.org/#change,38257
inline QString ensureLeadingSlash( const QString & path )
{
  QLatin1Char slash( '/' );
  if ( path.startsWith( slash ) )
    return path;
  return slash + path;
}

inline bool hasQueryItem( const QUrl & url, const QString & key )
{
  return QUrlQuery( url ).hasQueryItem( key );
}

inline QString queryItemValue( const QUrl & url, const QString & item )
{
  return QUrlQuery( url ).queryItemValue( item, QUrl::FullyDecoded );
}

inline QByteArray encodedQueryItemValue( const QUrl & url, const QString & item )
{
  return QUrlQuery( url ).queryItemValue( item, QUrl::FullyEncoded ).toLatin1();
}

inline void addQueryItem( QUrl & url, const QString & key, const QString & value )
{
  QUrlQuery urlQuery( url );
  urlQuery.addQueryItem( key, value );
  url.setQuery( urlQuery );
}

inline QString getWordFromPathOrHost( const QUrl & url )
{
  // Use FullyDecoded so percent-encoded headwords (CJK, diacritics, spaces)
  // are returned as their original characters instead of %XX sequences.
  auto path = url.path( QUrl::FullyDecoded );
  if ( !path.isEmpty() ) {
    return path.startsWith( "/" ) ? path.mid( 1 ) : path;
  }
  auto host = url.host( QUrl::FullyDecoded );
  return host != "localhost" ? host : QString();
}

inline void removeQueryItem( QUrl & url, const QString & key )
{
  QUrlQuery urlQuery( url );
  urlQuery.removeQueryItem( key );
  url.setQuery( urlQuery );
}

inline void setQueryItems( QUrl & url, const QList< std::pair< QString, QString > > & query )
{
  QUrlQuery urlQuery( url );
  urlQuery.setQueryItems( query );
  url.setQuery( urlQuery );
}

inline QString path( const QUrl & url )
{
  return url.path( QUrl::FullyDecoded );
}

/// Reconstruct the dictionary resource name from a custom resource URL.
///
/// Resource names are everything after the dictionary id. Older dictionary
/// links may leave '?' or '#' unencoded in resource names, in which case QUrl
/// parses the tail into query/fragment; restore them so lookups see the
/// original name. Note that QUrl::FullyDecoded preserves a literal '+' in the
/// query (unlike QUrlQuery, which applies form-encoded '+' -> space rules).
inline QString resourceNameFromUrl( const QUrl & url )
{
  QString name = path( url );
  if ( name.startsWith( '/' ) ) {
    name.remove( 0, 1 );
  }

  if ( url.hasQuery() ) {
    name += '?' + url.query( QUrl::FullyDecoded );
  }
  if ( url.hasFragment() ) {
    name += '#' + url.fragment( QUrl::FullyDecoded );
  }
  return name;
}

/// Strips a trailing zip-entry offset suffix ("#z123") from a restored
/// resource name. The offset is a routing marker the dictionary strips again
/// in getResource(), so it must not reach name-based consumers such as
/// extension/MIME detection, where "mp3#z123" would no longer report "mp3".
/// Only the 'z'-marked form is stripped; a bare numeric tail is treated as
/// part of the name.
inline QString stripOffsetSuffix( const QString & name )
{
  static const QRegularExpression offsetRx( "#z[0-9]+$" );
  const auto match = offsetRx.match( name );
  return match.hasMatch() ? name.left( match.capturedStart() ) : name;
}

inline void setFragment( QUrl & url, const QString & fragment )
{
  url.setFragment( fragment, QUrl::DecodedMode );
}

inline QString fragment( const QUrl & url )
{
  return url.fragment( QUrl::FullyDecoded );
}

// get the query word of bword and gdlookup scheme.
// if the scheme is gdlookup or scheme ,the first value of pair is true,otherwise is false;
inline std::pair< bool, QString > getQueryWord( const QUrl & url )
{
  QString word;
  bool validScheme = false;
  if ( url.scheme().compare( "gdlookup" ) == 0 ) {
    validScheme = true;
    if ( hasQueryItem( url, "word" ) ) {
      word = queryItemValue( url, "word" );
    }
    else {
      word = Url::getWordFromPathOrHost( url );
    }
  }
  if ( url.scheme().compare( "bword" ) == 0 || url.scheme().compare( "entry" ) == 0 ) {
    validScheme = true;
    word        = Url::getWordFromPathOrHost( url );
  }
  if ( url.scheme().compare( "gdwiki" ) == 0 ) {
    validScheme = true;
    word        = url.path( QUrl::FullyDecoded );
    if ( word.startsWith( '/' ) ) {
      word = word.mid( 1 );
    }
  }
  return std::make_pair( validScheme, word );
}

inline QString getParams( const QUrl & url, const QString & key )
{
  if ( url.scheme().compare( "gdlookup" ) == 0 ) {
    if ( hasQueryItem( url, key ) ) {
      return queryItemValue( url, key );
    }
    return Url::getWordFromPathOrHost( url );
  }
  if ( url.scheme().compare( "bword" ) == 0 || url.scheme().compare( "entry" ) == 0 ) {
    return Url::getWordFromPathOrHost( url );
  }
  return QString();
}

inline bool isAudioUrl( const QUrl & url )
{
  if ( !url.isValid() ) {
    return false;
  }

  // gdau links are known to be audios, (sometimes they may not have file extension).
  if ( url.scheme() == "gdau" || url.scheme() == "gdprg" || url.scheme() == "gdtts" ) {
    return true;
  }

  // Note: we check for forvo sound links explicitly, as they don't have extensions
  return ( url.scheme() == "http" || url.scheme() == "https" )
    && ( Filetype::isNameOfSound( url.path().toUtf8().data() ) || url.host() == "apifree.forvo.com" );
}

inline bool isWebAudioUrl( const QUrl & url )
{
  if ( !url.isValid() ) {
    return false;
  }
  // Note: we check for forvo sound links explicitly, as they don't have extensions

  return ( url.scheme() == "http" || url.scheme() == "https" )
    && ( Filetype::isNameOfSound( url.path().toUtf8().data() ) || url.host() == "apifree.forvo.com" );
}

/// Uses some heuristics to chop off the first domain name from the host name,
/// but only if it's not too base. Returns the resulting host name.
inline QString getHostBase( const QString & host )
{
  QStringList domains = host.split( '.' );

  int left = domains.size();

  // Skip last <=3-letter domain name
  if ( left && domains[ left - 1 ].size() <= 3 ) {
    --left;
  }

  // Skip another <=3-letter domain name
  if ( left && domains[ left - 1 ].size() <= 3 ) {
    --left;
  }

  if ( left > 1 ) {
    // We've got something like www.foobar.co.uk -- we can chop off the first
    // domain

    return host.mid( domains[ 0 ].size() + 1 );
  }
  else {
    return host;
  }
}

inline QString getHostBaseFromUrl( const QUrl & url )
{
  QString host = url.host();

  return getHostBase( host );
}

/// \brief Extract the base domain from a given domain string.
///
/// This method handles several cases:
/// 1. Standard domains like "example.com" -> "example.com"
/// 2. Subdomains like "www.example.com" -> "example.com"
/// 3. Generic patterns like ".com.xx", ".co.xx", ".org.xx" where xx is a 2-3 character TLD -> "example.com"
///
/// Examples:
/// - "www.example.com.jp" -> "example.com"
/// - "subdomain.example.org.uk" -> "example.org"
///
/// \param domain The domain string to process
/// \return The extracted base domain
QString extractBaseDomain( const QString & domain );

QString getSchemeAndHost( const QUrl & url );

inline QString decodeUrlEncodedWord( QString word )
{
  if ( word.startsWith( QStringLiteral( "xn--" ) ) ) {
    word = QUrl::fromAce( word.toLatin1(), QUrl::IgnoreIDNWhitelist );
  }
  else if ( word.contains( QStringLiteral( "%" ) ) ) {
    word = QUrl::fromPercentEncoding( word.toLatin1() );
  }
  return word;
}

inline QString extractWordFromUrl( const QUrl & url )
{
  QString word = url.authority();

  if ( word.isEmpty() && !url.path().isEmpty() ) {
    word = url.path().startsWith( "/" ) ? url.path().mid( 1 ) : url.path();
  }

  if ( word.endsWith( "/" ) ) {
    word.chop( 1 );
  }

  return word;
}

inline QString extractWordFromUrl( const QString & urlStr )
{
  QString word = extractWordFromUrl( QUrl( urlStr ) );

  if ( word.isEmpty() ) {
    auto schemePos = urlStr.indexOf( "://" );
    if ( schemePos != -1 ) {
      int startPos = schemePos + 3;
      int endPos   = urlStr.indexOf( "/", startPos );

      word = ( endPos == -1 ) ? urlStr.mid( startPos ) : urlStr.mid( startPos, endPos - startPos );
    }
  }

  return decodeUrlEncodedWord( word );
}

} // namespace Url

namespace Path {
QString combine( const QString & path1, const QString & path2 );
}

namespace Widget {
void setNoResultColor( QWidget * widget, bool noResult );

/// Activate the window, granting it the foreground even when the application
/// runs in the background (Windows). A no-op on other platforms.
void acquireForeground( QWidget * widget );
}

namespace Html {
// See Issue #271: A mechanism to clean-up invalid HTML cards.
std::string getHtmlCleaner();
} // namespace Html

/// Utilities to convert a wide string or an utf8 string to the local 8bit
/// encoding of the file system, and to do other manipulations on the file
/// names.
namespace Fs {

using std::string;

/// Returns the filesystem separator (/ on Unix and clones, \ on Windows).
char separator();

/// Returns the name part of the given filename.
string basename( const string & );
void removeDirectory( const QString & directory );

void removeDirectory( const string & directory );

inline QString findFirstExistingFile( std::initializer_list< QString > filePaths )
{
  for ( const QString & filePath : filePaths ) {
    if ( QFileInfo::exists( filePath ) ) {
      return filePath;
    }
  }
  return QString();
}

inline std::string findFirstExistingFile( std::initializer_list< std::string > filePaths )
{
  for ( const std::string & filePath : filePaths ) {
    auto fp = QString::fromStdString( filePath );
    if ( QFileInfo::exists( fp ) ) {
      return filePath;
    }
  }
  return {};
}

inline bool anyExistingFile( std::initializer_list< std::string > filePaths )
{
  for ( const std::string & filePath : filePaths ) {
    auto fp = QString::fromStdString( filePath );
    if ( QFileInfo::exists( fp ) ) {
      return true;
    }
  }
  return false;
}

// used for std::string and char*
inline bool exists( std::string_view filename ) noexcept
{
  return QFileInfo::exists( QString::fromUtf8( filename.data(), filename.size() ) );
}

} // namespace Fs

namespace WebSite {
QString urlReplaceWord( const QString url, QString word );
}

QString escapeAmps( const QString & str );

QString unescapeAmps( const QString & str );

/**
 * Ellipsize a string to a maximum length, adding ellipsis if necessary
 * @param str The string to ellipsize
 * @param maxLength The maximum length of the ellipsized string
 * @return The ellipsized string
 */
QString ellipsizeString( const QString & str, int maxLength );

} // namespace Utils
