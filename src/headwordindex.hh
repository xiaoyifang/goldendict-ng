/* Xapian-backed headword index for suffix and multi-word lookups.
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#pragma once

#include "dict/btreeidx.hh"

#include <QAtomicInt>
#include <QFuture>

#include <functional>
#include <string>
#include <vector>

namespace HeadwordIndex {

/// Schema version stored in the database metadata. Bump it whenever the term
/// layout, the tokenizer or the folding logic changes, so stale indexes get
/// rebuilt automatically.
constexpr const char * SchemaVersion = "hw-xapian-1";

/// Fold and reverse a word. Turns a suffix query into a prefix lookup, which
/// Xapian can answer from the term index instead of scanning everything.
std::string foldedReversed( const std::u32string & word );

/// Split folded text into index tokens. Latin runs stay whole words; CJK and
/// other scripts without word separators are split into unigrams and bigrams.
/// The same function is used when
/// indexing and when querying so both sides always agree.
std::vector< std::string > tokens( const std::u32string & folded );

/// True when the database at path exists, matches the current schema, was
/// built from the headword cache with the given mtime and its build finished.
bool isValidIndex( const std::string & path, const std::string & cacheMtime );

/// Called after every committed batch with (processed headwords, total headwords).
using ProgressCallback = std::function< void( uint32_t, uint32_t ) >;

/// Build the index from the headword cache at cachePath into finalPath.
/// Documents are committed in batches with a progress marker and the database
/// is written in place, so an interrupted build resumes instead of starting
/// over. A database whose build did not finish is kept but rejected by
/// isValidIndex(), so it is never used for lookups.
bool buildIndex( const std::string & cachePath,
                 const std::string & finalPath,
                 const std::string & cacheMtime,
                 QAtomicInt & isCancelled,
                 const ProgressCallback & progress = {} );

/// Answers Suffix / MultiWord lookups from the Xapian index.
class WordSearchRequest: public Dictionary::WordSearchRequest
{
  Q_OBJECT

public:

  WordSearchRequest( BtreeIndexing::BtreeDictionary & dict_,
                     const std::u32string & str_,
                     Dictionary::WordMatchMode mode_,
                     unsigned long maxResults_,
                     bool startRunnable = true );

  void run();

  void cancel() override
  {
    isCancelled.ref();
  }

  ~WordSearchRequest() override;

private:

  void findMatches();

  BtreeIndexing::BtreeDictionary & dict;
  std::u32string str;
  Dictionary::WordMatchMode mode;
  unsigned long maxResults;
  QAtomicInt isCancelled;
  QFuture< void > f;
};

} // namespace HeadwordIndex
