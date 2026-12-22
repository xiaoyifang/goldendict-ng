/* This file is (c) 2014 Abs62
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */
//xapian.h must at the first in the  include header files to avoid collision with other macro definition.
#include "xapian.h"
#include <cstdlib>
#include "fulltextsearch.hh"
#include "folding.hh"
#include "ftshelpers.hh"
#include "dictfile.hh"
#include "utils.hh"

#include <QFileInfo>
#include <QCryptographicHash>

#include <charconv>
#include <cstdint>
#include <vector>
#include <string>

using std::vector;
using std::string;

DEF_EX( exUserAbort, "User abort", Dictionary::Ex )

namespace FtsHelpers {
// finished  reversed   dehsinif
const static std::string finish_mark = std::string( "dehsinif" );

// Metadata keys of the temporary index database. Metadata is written atomically
// in the same commit as the documents, so the recorded progress always matches
// the actual database content. Unlike the data of the last document, it cannot be
// polluted by the finishing-mark document and does not rely on docid ordering.
const static std::string stampKey     = std::string( "fts.source_stamp" );
const static std::string progressKey  = std::string( "fts.last_committed_offset" );
const static std::string completedKey = std::string( "fts.completed" );

// Commit once every this many documents, so an interrupted build can resume from the last commit.
constexpr int commitInterval = 2000;

// Drop the per-document term list: it is only needed for termlist iteration and
// spelling suggestions, neither of which this index uses. Measured saving is
// 17% (Latin text) to 33% (CJK text) of the index size.
// DB_NO_TERMLIST was added in Xapian 1.4.18; older versions fall back to the default.
#if XAPIAN_MAJOR_VERSION > 1 || XAPIAN_MINOR_VERSION > 4 \
  || ( XAPIAN_MAJOR_VERSION == 1 && XAPIAN_MINOR_VERSION == 4 && XAPIAN_REVISION >= 18 )
constexpr int createDbFlags = Xapian::DB_CREATE_OR_OPEN | Xapian::DB_NO_TERMLIST;
#else
constexpr int createDbFlags = Xapian::DB_CREATE_OR_OPEN;
#endif

namespace {

// Article addresses are uint32_t. Parsing them with atoi truncates values above
// INT_MAX (dictionaries larger than 2GB) and is undefined behavior, so parse as unsigned.
bool parseArticleOffset( const std::string & data, uint32_t & offset )
{
  if ( data.empty() ) {
    return false;
  }
  uint64_t value    = 0;
  const auto result = std::from_chars( data.data(), data.data() + data.size(), value );
  if ( result.ec != std::errc() || result.ptr != data.data() + data.size() || value > UINT32_MAX ) {
    return false;
  }
  offset = static_cast< uint32_t >( value );
  return true;
}

// Source files fingerprint: path + size + modification time. needToRebuildIndex()
// only checks the final index, not _temp, so verify that a leftover temporary
// database really belongs to the current version of the dictionary data.
std::string sourceFilesStamp( const std::vector< std::string > & files )
{
  QCryptographicHash hash( QCryptographicHash::Md5 );
  for ( const auto & file : files ) {
    const QFileInfo info( QString::fromStdString( file ) );
    hash.addData( QByteArray::fromStdString( file ) );
    hash.addData( QByteArray::number( info.size() ) );
    hash.addData( QByteArray::number( info.lastModified().toMSecsSinceEpoch() ) );
  }
  return hash.result().toHex().toStdString();
}

} // namespace

bool ftsIndexIsOldOrBad( BtreeIndexing::BtreeDictionary * dict )
{
  try {
    const QByteArray encodedPath = QFile::encodeName( QString::fromStdString( dict->ftsIndexName() ) );
    const Xapian::Database db( encodedPath.toStdString() );

    auto docid = db.get_lastdocid();
    if ( docid == 0 ) {
      return true; // No documents in database
    }
    auto document = db.get_document( docid );

    const string lastDoc = document.get_data();
    return lastDoc != finish_mark;
    //use a special document to mark the end of the index.
  }
  catch ( Xapian::Error & e ) {
    qWarning() << e.get_description().c_str();
    //the file is corrupted,remove it.
    Utils::Fs::removeDirectory( dict->ftsIndexName() );
    return true;
  }
  catch ( ... ) {
    return true;
  }
}

void makeFTSIndex( BtreeIndexing::BtreeDictionary * dict, QAtomicInt & isCancelled )
{
  // Dictionaries with deferred initialization (DSL, MDX) open their btree
  // index there, which may not have happened yet when the background FTS
  // indexer runs. The traversal below needs the index, so wait for the init
  // to complete and bail out if it failed.
  if ( !dict->ensureInitDone().empty() ) {
    qWarning( "makeFTSIndex: dictionary init failed, skipping \"%s\"", dict->getName().c_str() );
    return;
  }

  const QMutexLocker _( &dict->getFtsMutex() );

  //check the index again.
  if ( dict->haveFTSIndex() ) {
    qDebug() << "fts index already exists";
    return;
  }

  try {
    if ( Utils::AtomicInt::loadAcquire( isCancelled ) ) {
      qDebug() << "user abort the fts index creation";
      throw exUserAbort();
    }

    // Open the database for update, creating a new database if necessary.
    const std::string path       = dict->ftsIndexName() + "_temp";
    const QByteArray encodedPath = QFile::encodeName( QString::fromStdString( path ) );
    Xapian::WritableDatabase db( encodedPath.toStdString(), createDbFlags );

    // A leftover temporary database from another version of the dictionary (or from an older
    // build) must not be resumed; drop and rebuild it.
    const std::string sourceStamp = sourceFilesStamp( dict->getDictionaryFilenames() );
    if ( db.get_metadata( stampKey ) != sourceStamp ) {
      const bool hasData = db.get_lastdocid() > 0;
      if ( hasData ) {
        db.close();
        Utils::Fs::removeDirectory( path );
        db = Xapian::WritableDatabase( encodedPath.toStdString(), createDbFlags );
      }
      db.set_metadata( stampKey, sourceStamp );
      db.commit();
    }

    Xapian::TermGenerator indexer;
    //  Xapian::Stem stemmer("english");
    //  indexer.set_stemmer(stemmer);
    //  indexer.set_stemming_strategy(indexer.STEM_SOME_FULL_POS);
    indexer.set_flags( Xapian::TermGenerator::FLAG_CJK_NGRAM );

    BtreeIndexing::IndexedWords indexedWords;

    QSet< uint32_t > setOfOffsets;
    setOfOffsets.reserve( dict->getArticleCount() );

    dict->findArticleLinks( nullptr, &setOfOffsets, nullptr, &isCancelled );

    if ( Utils::AtomicInt::loadAcquire( isCancelled ) ) {
      throw exUserAbort();
    }

    // More efficient way to get a sorted list of offsets
    std::vector< uint32_t > offsets;
    offsets.assign( setOfOffsets.begin(), setOfOffsets.end() );
    // Sort offsets to allow for binary search resume
    std::sort( offsets.begin(), offsets.end() );

    // Free memory
    setOfOffsets.clear();

    if ( Utils::AtomicInt::loadAcquire( isCancelled ) ) {
      throw exUserAbort();
    }

    // All documents were written last time but compaction did not happen: just finish up.
    const bool alreadyCompleted = db.get_metadata( completedKey ) == "1";

    // Incremental build of the index: resume after the last committed address.
    long indexedDoc = 0L;

    auto start_it = offsets.cbegin();
    if ( !alreadyCompleted ) {
      const std::string lastCommitted = db.get_metadata( progressKey );
      uint32_t lastAddress            = 0;
      if ( parseArticleOffset( lastCommitted, lastAddress ) ) {
        start_it         = std::upper_bound( offsets.cbegin(), offsets.cend(), lastAddress );
        long num_skipped = std::distance( offsets.cbegin(), start_it );
        qDebug() << "Resuming FTS indexing from offset"
                 << ( start_it != offsets.cend() ? QString::number( *start_it ) : QStringLiteral( "-1" ) ) << "at index"
                 << num_skipped;
        indexedDoc += num_skipped;
      }
    }
    else {
      start_it = offsets.cend();
    }

    long addedSinceCommit = 0;

    if ( !alreadyCompleted ) {
      // Indexing runs in explicit transactions: documents added since the last checkpoint are
      // rolled back on abort or crash, so they are not indexed twice when the build resumes.
      db.begin_transaction();
    }

    for ( auto it = start_it; it != offsets.cend(); ++it ) {
      const auto & address = *it;
      indexedDoc++;

      if ( Utils::AtomicInt::loadAcquire( isCancelled ) || !dict->canFTS() ) {
        qDebug() << "user abort the fts index creation" << isCancelled << "canFTS:" << dict->canFTS();
        // Discard the uncommitted documents of the current chunk, so the temporary database
        // contains exactly the state of the last committed progress marker.
        db.cancel_transaction();
        throw exUserAbort();
      }

      QString headword, articleStr;

      dict->getArticleText( address, headword, articleStr );

      Xapian::Document doc;

      indexer.set_document( doc );

      indexer.index_text( Folding::applyForIndex( articleStr ) );
      indexer.index_text( Folding::applyForIndex( headword ) );

      doc.set_data( std::to_string( address ) );
      // Add the document to the database.
      db.add_document( doc );
      dict->setIndexedFtsDoc( indexedDoc );

      if ( ++addedSinceCommit >= commitInterval ) {
        // Documents and the progress marker are committed in one transaction, so an abnormal
        // exit can resume from here without indexing anything twice.
        db.set_metadata( progressKey, std::to_string( address ) );
        db.commit_transaction();
        db.begin_transaction();
        addedSinceCommit = 0;
      }
    }

    if ( !alreadyCompleted ) {
      // add a special document to mark the end of the index.
      Xapian::Document doc;
      doc.set_data( finish_mark );
      // Add the document to the database.
      db.add_document( doc );
      // The completed flag is committed in the same transaction as the finish mark, so a crash
      // after the mark is persisted cannot trigger reindexing of everything.
      db.set_metadata( completedKey, "1" );
      db.commit_transaction();
    }

    // Free memory
    offsets.clear();

    const QByteArray encodedFtsPath = QFile::encodeName( QString::fromStdString( dict->ftsIndexName() ) );
    db.compact( encodedFtsPath.toStdString() );

    db.close();

    Utils::Fs::removeDirectory( dict->ftsIndexName() + "_temp" );
  }
  catch ( exUserAbort & ) {
    // User abort: keep _temp so that the next indexing run can resume from the last commit.
    throw;
  }
  catch ( Xapian::Error & e ) {
    qWarning() << "create xapian index failed:" << QString::fromStdString( e.get_description() );
    Utils::Fs::removeDirectory( dict->ftsIndexName() );
    Utils::Fs::removeDirectory( dict->ftsIndexName() + "_temp" );
    throw;
  }
  catch ( ... ) {
    Utils::Fs::removeDirectory( dict->ftsIndexName() + "_temp" );
    throw;
  }
}

void FTSResultsRequest::run()
{
  if ( !dict.ensureInitDone().empty() ) {
    setErrorString( QString::fromUtf8( dict.ensureInitDone().c_str() ) );
    finish();
    return;
  }

  try {
    if ( dict.haveFTSIndex() ) {
      //no need to parse the search string,  use xapian directly.
      //if the search mode is wildcard, change xapian search query flag?
      // Open the database for searching.
      const QByteArray encodedPath = QFile::encodeName( QString::fromStdString( dict.ftsIndexName() ) );
      Xapian::Database db( encodedPath.toStdString() );

      // Start an enquire session.
      Xapian::Enquire enquire( db );

      // Combine the rest of the command line arguments with spaces between
      // them, so that simple queries don't have to be quoted at the shell
      // level.
      string query_string( Folding::applyForIndex( searchString ) );

      // Parse the query string to produce a Xapian::Query object.
      Xapian::QueryParser qp;
      qp.set_database( db );
      qp.set_default_op( Xapian::Query::op::OP_AND );
      int flag =
        Xapian::QueryParser::FLAG_DEFAULT | Xapian::QueryParser::FLAG_PURE_NOT | Xapian::QueryParser::FLAG_CJK_NGRAM;
      if ( searchMode == FTS::Wildcards ) {
        flag = flag | Xapian::QueryParser::FLAG_WILDCARD;
        qp.set_max_expansion( 1 );
      }
      Xapian::Query query = qp.parse_query( query_string, flag );
      qDebug() << "Parsed query is: " << query.get_description().c_str();

      // Find the top 100 results for the query.
      enquire.set_query( query );
      Xapian::MSet matches = enquire.get_mset( 0, 100 );

      emit matchCount( matches.get_matches_estimated() );
      // Display the results.
      qDebug() << matches.get_matches_estimated() << " results found.\n";
      qDebug() << "Matches " << matches.size() << ":\n\n";
      QList< uint32_t > offsetsForHeadwords;
      for ( Xapian::MSetIterator i = matches.begin(); i != matches.end(); ++i ) {
        qDebug() << i.get_rank() + 1 << ": " << i.get_weight() << " docid=" << *i << " ["
                 << i.get_document().get_data().c_str() << "]";
        if ( i.get_document().get_data() == finish_mark ) {
          continue;
        }
        uint32_t offset = 0;
        if ( parseArticleOffset( i.get_document().get_data(), offset ) ) {
          offsetsForHeadwords.append( offset );
        }
      }

      if ( !offsetsForHeadwords.isEmpty() ) {
        QList< QString > headwords;
        QMutexLocker _( &dataMutex );
        QString id = QString::fromUtf8( dict.getId().c_str() );
        dict.getHeadwordsFromOffsets( offsetsForHeadwords, headwords, &isCancelled );
        for ( const auto & headword : std::as_const( headwords ) ) {
          foundHeadwords->append( FTS::FtsHeadword( headword, id, QStringList(), matchCase ) );
        }
      }
    }
    else {
      //if no fulltext index,just returned.
      qWarning() << "There is no fulltext index right now.";
      finish();
      return;
    }

    if ( foundHeadwords && !foundHeadwords->empty() ) {
      QMutexLocker _( &dataMutex );
      data.resize( sizeof( foundHeadwords ) );
      memcpy( &data.front(), &foundHeadwords, sizeof( foundHeadwords ) );
      foundHeadwords = nullptr;
      hasAnyData     = true;
    }
  }
  catch ( const Xapian::Error & e ) {
    qWarning() << e.get_description().c_str();
  }
  catch ( std::exception & ex ) {
    qWarning( "FTS: Failed full-text search for \"%s\", reason: %s", dict.getName().c_str(), ex.what() );
    // Results not loaded -- we don't set the hasAnyData flag then
  }

  finish();
}

} // namespace FtsHelpers
