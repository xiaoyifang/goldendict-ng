/* Xapian-backed headword index for suffix and multi-word lookups.
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

// xapian.h must be included before any other header to avoid macro clashes,
// same as ftshelpers.cc.
#include "xapian.h"

#include "headwordindex.hh"

#include "folding.hh"
#include "headwordscache.hh"
#include "text.hh"
#include "utils.hh"

#include <QChar>
#include <QDebug>
#include <QDir>
#include <QString>
#include <QThread>
#include <QThreadPool>
#include <QtConcurrentRun>

#include <algorithm>
#include <exception>

namespace HeadwordIndex {

namespace {

bool usesNgrams( char32_t ch )
{
  switch ( QChar::script( ch ) ) {
    case QChar::Script_Han:
    case QChar::Script_Hiragana:
    case QChar::Script_Katakana:
    case QChar::Script_Hangul:
    case QChar::Script_Thai:
    case QChar::Script_Lao:
    case QChar::Script_Khmer:
    case QChar::Script_Myanmar:
      return true;
    default:
      return false;
  }
}

bool isSeparator( char32_t ch )
{
  // Keep letters, numbers and combining marks in words; split on all Unicode
  // whitespace, punctuation, symbols and control characters.
  return !QChar::isLetterOrNumber( ch ) && !QChar::isMark( ch );
}

/// Suffix / multi-word scans are the heavy ones, so keep them on a bounded
/// pool instead of the global one (mirrors BtreeWordSearchRequest).
QThreadPool & headwordSearchPool()
{
  static QThreadPool pool;
  static const bool configured = []() {
    pool.setMaxThreadCount( qMax( 2, QThread::idealThreadCount() / 2 ) );
    return true;
  }();
  Q_UNUSED( configured );
  return pool;
}

void flushWord( std::u32string & word, std::vector< std::string > & out )
{
  if ( !word.empty() ) {
    out.push_back( Text::toUtf8( word ) );
    word.clear();
  }
}

/// Fold case and diacritics but keep whitespace and punctuation, so word
/// boundaries survive for the multi-word tokenizer. Folding::apply() removes
/// them and would merge adjacent words.
std::u32string foldWords( const std::u32string & in )
{
  return Folding::applyDiacriticsOnly( Folding::applySimpleCaseOnly( in ) );
}

std::u32string foldForSuffix( const std::u32string & word )
{
  std::u32string folded = Folding::apply( word );
  if ( folded.empty() ) {
    folded = Folding::applyWhitespaceOnly( word );
  }
  return folded;
}

/// Xapian Glass rejects terms longer than 245 bytes. Keep the prefix and cut
/// the UTF-8 body only at a code point boundary.
std::string makeTerm( char prefix, const std::string & body )
{
  constexpr size_t MaxTermBytes = 245;
  constexpr size_t MaxBodyBytes = MaxTermBytes - 1;

  std::string term( 1, prefix );
  if ( body.size() <= MaxBodyBytes ) {
    term += body;
    return term;
  }

  size_t cut = MaxBodyBytes;
  while ( cut > 0 && ( static_cast< unsigned char >( body[ cut ] ) & 0xC0 ) == 0x80 ) {
    --cut;
  }
  term.append( body, 0, cut );
  return term;
}

} // namespace

std::string foldedReversed( const std::u32string & word )
{
  const std::u32string folded = foldForSuffix( word );
  std::u32string reversed( folded.rbegin(), folded.rend() );
  return Text::toUtf8( reversed );
}

std::vector< std::string > tokens( const std::u32string & folded )
{
  std::vector< std::string > out;
  std::u32string word;

  for ( size_t i = 0; i < folded.size(); ++i ) {
    const char32_t ch = folded[ i ];

    if ( usesNgrams( ch ) ) {
      flushWord( word, out );
      out.push_back( Text::toUtf8( std::u32string( 1, ch ) ) ); // unigram
      if ( i + 1 < folded.size() && usesNgrams( folded[ i + 1 ] ) ) {
        out.push_back( Text::toUtf8( folded.substr( i, 2 ) ) ); // bigram
      }
    }
    else if ( isSeparator( ch ) ) {
      flushWord( word, out );
    }
    else {
      word.push_back( ch );
    }
  }
  flushWord( word, out );

  return out;
}

bool isValidIndex( const std::string & path, const std::string & cacheMtime )
{
  if ( path.empty() ) {
    return false;
  }

  try {
    const Xapian::Database db( path );
    if ( db.get_metadata( "schema" ) != SchemaVersion ) {
      return false;
    }
    if ( !cacheMtime.empty() && db.get_metadata( "source_mtime" ) != cacheMtime ) {
      return false;
    }
    return true;
  }
  catch ( const Xapian::Error & ) {
    return false;
  }
  catch ( ... ) {
    return false;
  }
}

bool buildIndex( const std::string & cachePath,
                 const std::string & finalPath,
                 const std::string & cacheMtime,
                 QAtomicInt & isCancelled )
{
  HeadwordCache::HeadwordCache cache;
  if ( !cache.open( cachePath ) ) {
    return false;
  }

  const QString tmpPath    = QString::fromStdString( finalPath + "_temp" );
  const QString finalQPath = QString::fromStdString( finalPath );

  QDir( tmpPath ).removeRecursively();

  try {
    Xapian::WritableDatabase db( tmpPath.toStdString(), Xapian::DB_CREATE | Xapian::DB_BACKEND_GLASS );

    const uint32_t count = cache.count();
    for ( uint32_t i = 0; i < count; ++i ) {
      if ( Utils::AtomicInt::loadAcquire( isCancelled ) ) {
        db.close();
        QDir( tmpPath ).removeRecursively();
        return false;
      }

      const QString headword = cache.at( i );
      if ( headword.isEmpty() ) {
        continue;
      }

      const QByteArray utf8 = headword.toUtf8();

      Xapian::Document doc;
      doc.set_data( utf8.toStdString() );
      doc.add_value( 0, utf8.toStdString() );

      const std::u32string raw = headword.toStdU32String();

      // Reversed whole word -> suffix queries become prefix wildcards.
      doc.add_boolean_term( makeTerm( 'R', foldedReversed( raw ) ) );

      // Word / CJK n-gram tokens -> multi-word queries become an AND.
      // Word boundaries must be preserved here.
      for ( const auto & token : tokens( foldWords( raw ) ) ) {
        doc.add_boolean_term( makeTerm( 'T', token ) );
      }

      db.add_document( doc );
    }

    db.set_metadata( "schema", SchemaVersion );
    db.set_metadata( "source_mtime", cacheMtime );
    db.commit();

    // Only replace the previous index once the new one is fully built.
    QDir( finalQPath ).removeRecursively();
    db.compact( finalPath );
    db.close();

    QDir( tmpPath ).removeRecursively();
    return true;
  }
  catch ( const Xapian::Error & e ) {
    qWarning() << "headword Xapian index build failed:" << QString::fromStdString( e.get_description() );
  }
  catch ( const std::exception & e ) {
    qWarning() << "headword Xapian index build failed:" << e.what();
  }
  catch ( ... ) {
    qWarning() << "headword Xapian index build failed";
  }

  QDir( tmpPath ).removeRecursively();
  return false;
}

// ================================================================
// WordSearchRequest
// ================================================================

WordSearchRequest::WordSearchRequest( BtreeIndexing::BtreeDictionary & dict_,
                                      const std::u32string & str_,
                                      Dictionary::WordMatchMode mode_,
                                      unsigned long maxResults_,
                                      bool startRunnable ):
  dict( dict_ ),
  str( str_ ),
  mode( mode_ ),
  maxResults( maxResults_ )
{
  if ( startRunnable ) {
    f = QtConcurrent::run( &headwordSearchPool(), [ this ]() {
      this->run();
    } );
  }
}

WordSearchRequest::~WordSearchRequest()
{
  isCancelled.ref();
  f.waitForFinished();
}

void WordSearchRequest::run()
{
  if ( Utils::AtomicInt::loadAcquire( isCancelled ) ) {
    finish();
    return;
  }

  if ( dict.ensureInitDone().size() ) {
    setErrorString( QString::fromUtf8( dict.ensureInitDone().c_str() ) );
    finish();
    return;
  }

  findMatches();

  finish();
}

void WordSearchRequest::findMatches()
{
  using Dictionary::WordMatchMode;

  std::u32string foldedSuffix;
  std::vector< std::u32string > requiredSubstrings;
  std::vector< Xapian::Query > queries;

  try {
    if ( mode == WordMatchMode::Suffix ) {
      foldedSuffix = foldForSuffix( str );
      if ( foldedSuffix.empty() ) {
        return;
      }

      queries.emplace_back( Xapian::Query( Xapian::Query::OP_WILDCARD,
                                           makeTerm( 'R', foldedReversed( str ) ),
                                           50000,
                                           Xapian::Query::WILDCARD_LIMIT_FIRST ) );
    }
    else if ( mode == WordMatchMode::MultiWord ) {
      std::vector< std::u32string > words;
      std::u32string current;

      for ( char32_t ch : str ) {
        if ( QChar::isSpace( ch ) ) {
          if ( !current.empty() ) {
            words.push_back( current );
            current.clear();
          }
        }
        else {
          current.push_back( ch );
        }
      }
      if ( !current.empty() ) {
        words.push_back( current );
      }
      if ( words.empty() ) {
        return;
      }

      for ( const auto & word : words ) {
        const std::u32string folded = foldWords( word );
        if ( folded.empty() ) {
          continue;
        }

        requiredSubstrings.push_back( folded );
        for ( const auto & token : tokens( folded ) ) {
          queries.emplace_back( makeTerm( 'T', token ) );
        }
      }

      if ( queries.empty() ) {
        return;
      }
    }
    else {
      // Only suffix and multi-word are answered here; everything else keeps
      // using the btree path.
      return;
    }

    const Xapian::Database db( dict.headwordsXapianPath() );

    const Xapian::Query query( Xapian::Query::OP_AND, queries.begin(), queries.end() );

    Xapian::Enquire enquire( db );
    enquire.set_query( query );

    const unsigned long limit = maxResults > 0 ? maxResults : 100;
    const Xapian::MSet mset   = enquire.get_mset( 0, static_cast< Xapian::doccount >( limit * 4 + 32 ) );

    for ( auto it = mset.begin(); it != mset.end(); ++it ) {
      if ( Utils::AtomicInt::loadAcquire( isCancelled ) ) {
        break;
      }

      const std::string data = it.get_document().get_value( 0 );
      const QString headword = QString::fromUtf8( data.data(), static_cast< int >( data.size() ) );
      if ( headword.isEmpty() ) {
        continue;
      }

      const std::u32string folded = ( mode == WordMatchMode::Suffix ) ? foldForSuffix( headword.toStdU32String() ) :
                                                                        foldWords( headword.toStdU32String() );

      bool ok = true;
      if ( mode == WordMatchMode::Suffix ) {
        ok = folded.size() >= foldedSuffix.size()
          && folded.compare( folded.size() - foldedSuffix.size(), foldedSuffix.size(), foldedSuffix ) == 0;
      }
      else {
        for ( const auto & token : requiredSubstrings ) {
          if ( folded.find( token ) == std::u32string::npos ) {
            ok = false;
            break;
          }
        }
      }

      if ( !ok ) {
        continue;
      }

      addMatch( Dictionary::WordMatch( headword.toStdU32String() ) );

      if ( maxResults > 0 && matches.size() >= maxResults ) {
        break;
      }
    }
  }
  catch ( const Xapian::Error & e ) {
    qWarning( "headword Xapian search failed for \"%s\": %s", dict.getName().c_str(), e.get_description().c_str() );
  }
  catch ( const std::exception & e ) {
    qWarning( "headword Xapian search failed for \"%s\": %s", dict.getName().c_str(), e.what() );
  }
  catch ( ... ) {
    qWarning( "headword Xapian search failed for \"%s\"", dict.getName().c_str() );
  }
}

} // namespace HeadwordIndex
