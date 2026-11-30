/* This file is (c) 2008-2012 Konstantin Isakov <ikm@goldendict.org>
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#pragma once

#include <list>
#include <map>
#include <atomic>
#include <QTimer>
#include <QRunnable>
#include "dict/dictionary.hh"
#include "concurrent_list.hh"

/// This component takes care of finding words. The search is asynchronous.
/// This means the GUI doesn't get blocked during the sometimes lenghtly
/// process of finding words.
class WordFinder: public QObject
{
  Q_OBJECT

public:

  using SearchResults = std::vector< std::pair< QString, bool > >; // bool is a "was suggested" flag

private:

  SearchResults searchResults;
  QString searchErrorString;
  bool searchResultsUncertain;
  concurrent_list< sptr< Dictionary::WordSearchRequest > > queuedRequests;
  std::atomic_bool searchInProgress;
  QMutex mutex;

  QTimer updateResultsTimer;

  // Saved search params
  QString inputWord;
  enum SearchType {
    PrefixMatch,
    StemmedMatch,
    ExpressionMatch
  } searchType;
  Dictionary::WordMatchMode matchMode = Dictionary::WordMatchMode::Prefix;
  unsigned long requestedMaxResults;
  Dictionary::Features requestedFeatures;
  unsigned stemmedMinLength;
  unsigned stemmedMaxSuffixVariation;

  const std::vector< sptr< Dictionary::Class > > * inputDicts;

  std::vector< std::u32string > _allWordWritings; // All writings of the inputWord

  struct RankFeatures
  {
    int baseScore;
    int lengthDelta;

    RankFeatures():
      baseScore( 0 ),
      lengthDelta( INT_MAX )
    {
    }
    RankFeatures( int score, int delta ):
      baseScore( score ),
      lengthDelta( delta )
    {
    }
  };

  struct OneResult
  {
    std::u32string word;
    int rank;
    bool wasSuggested;
    RankFeatures rankFeatures;
  };

  // Maps lowercased string to the original one. This catches all duplicates
  // without case sensitivity. Made as an array and a map indexing that array.
  using ResultsArray = std::list< OneResult >;
  using ResultsIndex = std::map< std::u32string, ResultsArray::iterator >;
  ResultsArray resultsArray;
  ResultsIndex resultsIndex;

  /// Mutex to protect the vector of allWordWritings
  std::vector< std::u32string > getAllWordWritings()
  {
    QMutexLocker locker( &mutex );
    return _allWordWritings;
  }

  void setAllWordWritings( std::vector< std::u32string > writings )
  {
    QMutexLocker locker( &mutex );
    _allWordWritings = std::move( writings );
  }

public:

  WordFinder( QObject * parent );
  ~WordFinder();

  /// Do the standard prefix-match search in the given list of dictionaries.
  /// Some dictionaries might only support exact matches -- for them, only
  /// the exact matches would be found. All search results are put into a single
  /// list containing the exact matches first, then the prefix ones. Duplicate
  /// matches from different dictionaries are merged together.
  /// If a list of features is specified, the search will only be performed in
  /// the dictionaries which possess all the features requested.
  /// If there already was a prefixMatch operation underway, it gets cancelled
  /// and the new one replaces it.
  void prefixMatch( const QString &,
                    const std::vector< sptr< Dictionary::Class > > &,
                    unsigned long maxResults             = 40,
                    Dictionary::Features                 = Dictionary::NoFeatures,
                    Dictionary::WordMatchMode matchMode_ = Dictionary::WordMatchMode::Prefix );

  /// Do a stemmed-match search in the given list of dictionaries. All comments
  /// from prefixMatch() generally apply as well.
  void stemmedMatch( const QString &,
                     const std::vector< sptr< Dictionary::Class > > &,
                     unsigned minLength          = 3,
                     unsigned maxSuffixVariation = 3,
                     unsigned long maxResults    = 30,
                     Dictionary::Features        = Dictionary::NoFeatures );

  /// Do the expression-match search in the given list of dictionaries.
  /// Function find exact matches for one of spelling suggestions.
  void expressionMatch( const QString &,
                        const std::vector< sptr< Dictionary::Class > > &,
                        unsigned long maxResults = 40,
                        Dictionary::Features     = Dictionary::NoFeatures );

  /// Returns the vector containing search results from the last operation.
  /// If it didn't finish yet, the result is not final and may be changing
  /// over time.
  const SearchResults & getResults() const
  {
    return searchResults;
  }

  /// Returns a human-readable error string for the last finished request. Empty
  /// string means it finished without any error.
  const QString & getErrorString()
  {
    return searchErrorString;
  }

  /// Returns true if the search was inconclusive -- that is, there may be more
  /// results than the ones returned.
  bool wasSearchUncertain() const
  {
    return searchResultsUncertain;
  }

  /// Returns true while a search operation is in progress.
  bool isSearchInProgress() const
  {
    return searchInProgress.load();
  }

  /// Cancels any pending search operation, if any.
  void cancel();

  /// Cancels any pending search operation, if any, and makes sure no pending
  /// requests exist, and hence no dictionaries are used anymore. Unlike
  /// cancel(), this may take some time to finish.
  void clear();
signals:

  /// Indicates that the search has got some more results, and continues
  /// searching.
  void updated();

  /// Indicates that the search has finished.
  void finished();

private slots:

  /// Called each time one of the requests gets finished
  void requestFinished();

  /// Called by updateResultsTimer to update searchResults and signal updated()
  void updateResults();

private:

  // Starts the previously queued search.
  void startSearch();

  // Cancels all searches. Useful to do before destroying them all, since they
  // would cancel in parallel.
  void cancelSearches();

  struct SortByRankFeatures
  {
    bool operator()( const OneResult & first, const OneResult & second )
    {
      if ( first.rankFeatures.baseScore != second.rankFeatures.baseScore ) {
        return first.rankFeatures.baseScore > second.rankFeatures.baseScore;
      }

      if ( first.rankFeatures.lengthDelta != second.rankFeatures.lengthDelta ) {
        return first.rankFeatures.lengthDelta < second.rankFeatures.lengthDelta;
      }

      return first.word < second.word;
    }
  };
};
