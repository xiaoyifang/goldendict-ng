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
#include <charconv>
#include <exception>

namespace HeadwordIndex {

namespace {

// Metadata of the index database. Schema and source mtime identify the build,
// the progress marker makes an interrupted build resumable and the completed
// flag marks a database that is ready to be moved into place.
const std::string schemaKey    = std::string( "schema" );
const std::string mtimeKey     = std::string( "source_mtime" );
const std::string progressKey  = std::string( "hw.last_indexed_row" );
const std::string completedKey = std::string( "hw.completed" );

// Commit once every this many headwords, so an interrupted build resumes from
// the last checkpoint instead of starting over.
constexpr uint32_t commitInterval = 2000;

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
    if ( db.get_metadata( schemaKey ) != SchemaVersion ) {
      return false;
    }
    if ( !cacheMtime.empty() && db.get_metadata( mtimeKey ) != cacheMtime ) {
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
                 QAtomicInt & isCancelled,
                 const ProgressCallback & progress )
{
  HeadwordCache::HeadwordCache cache;
  if ( !cache.open( cachePath ) ) {
    qWarning() << "headword Xapian index build failed: cannot open headword cache"
               << QString::fromStdString( cachePath );
    return false;
  }

  const QString tmpPath    = QString::fromStdString( finalPath + "_temp" );
  const QString finalQPath = QString::fromStdString( finalPath );

  try {
    Xapian::WritableDatabase db( tmpPath.toStdString(),
                                 Xapian::DB_CREATE_OR_OPEN | Xapian::DB_BACKEND_GLASS );

    // A leftover temporary database built from another version of the headword
    // cache (or from an older schema) must not be resumed; drop and rebuild it.
    if ( db.get_metadata( schemaKey ) != SchemaVersion || db.get_metadata( mtimeKey ) != cacheMtime ) {
      const bool hasData = db.get_lastdocid() > 0;
      if ( hasData ) {
        db.close();
        QDir( tmpPath ).removeRecursively();
        db = Xapian::WritableDatabase( tmpPath.toStdString(),
                                       Xapian::DB_CREATE_OR_OPEN | Xapian::DB_BACKEND_GLASS );
      }
      db.set_metadata( schemaKey, SchemaVersion );
      db.set_metadata( mtimeKey, cacheMtime );
      db.commit();
    }

    const uint32_t count       = cache.count();
    const bool alreadyComplete = db.get_metadata( completedKey ) == "1";

    if ( count == 0 ) {
      // An empty cache is not usable for suffix / multi-word lookups, so do not
      // publish an empty index as if it were complete.
      qWarning() << "headword Xapian index build failed: empty headword cache for"
                 << QString::fromStdString( cachePath );
      db.close();
      QDir( tmpPath ).removeRecursively();
      return false;
    }

    // All documents were written last time but the move did not happen: finish up.
    uint32_t startRow = alreadyComplete ? count : 0;

    if ( !alreadyComplete ) {
      const std::string lastRow = db.get_metadata( progressKey );
      uint32_t value            = 0;
      const auto result         = std::from_chars( lastRow.data(), lastRow.data() + lastRow.size(), value );
      if ( !lastRow.empty() && result.ec == std::errc() && result.ptr == lastRow.data() + lastRow.size()
           && value <= count ) {
        startRow = value;
        qDebug() << "makeHeadwordsXapianIndex: resuming at" << value << "of" << count;
      }
    }

    if ( progress ) {
      progress( startRow, count );
    }

    if ( !alreadyComplete ) {
      // Documents and the progress marker are committed together, so an
      // abnormal exit can resume from the last checkpoint without writing
      // anything twice.
      db.begin_transaction();

      uint32_t addedSinceCommit = 0;

      for ( uint32_t i = startRow; i < count; ++i ) {
        if ( Utils::AtomicInt::loadAcquire( isCancelled ) ) {
          db.cancel_transaction();
          qDebug() << "makeHeadwordsXapianIndex: cancelled at" << i << "of" << count;
          return false; // keep _temp so the next run resumes
        }

        const QString headword = cache.at( i );
        if ( !headword.isEmpty() ) {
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

        if ( ++addedSinceCommit >= commitInterval ) {
          db.set_metadata( progressKey, std::to_string( i + 1 ) );
          db.commit_transaction();
          db.begin_transaction();
          addedSinceCommit = 0;
          if ( progress ) {
            progress( i + 1, count );
          }
        }
      }

      db.set_metadata( progressKey, std::to_string( count ) );
      db.set_metadata( completedKey, "1" );
      db.commit_transaction();
    }

    db.close();

    if ( progress ) {
      progress( count, count );
    }

    // The freshly built database is already compact, so move it into place
    // instead of copying the whole index again with compact().
    QDir( finalQPath ).removeRecursively();
    if ( !QDir().rename( tmpPath, finalQPath ) ) {
      // Keep _temp: the next run only has to retry the move, not the build.
      qWarning() << "headword Xapian index build failed: cannot move" << tmpPath << "to" << finalQPath;
      return false;
    }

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

  // The temporary database cannot be trusted after an error.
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
