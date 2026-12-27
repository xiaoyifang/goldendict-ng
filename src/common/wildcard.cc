#include <QRegularExpression>
#include <string_view>
#include "wildcard.hh"

WildcardPattern::WildcardPattern( const std::u32string & pattern )
{
  // Parse before index folding: a single matched character such as ß can
  // expand to multiple index characters, and punctuation can disappear.
  std::u32string glob;
  glob.reserve( pattern.size() );
  constexpr std::u32string_view escapable = U"*?[]";
  bool inPrefix                           = true;
  for ( size_t i = 0; i < pattern.size(); ++i ) {
    char32_t ch = pattern[ i ];
    if ( ch == U'[' ) {
      // A leading ] after [ or [! is a member of the class.
      size_t first = i + 1;
      if ( first < pattern.size() && pattern[ first ] == U'!' ) {
        ++first;
      }
      if ( first < pattern.size() && pattern[ first ] == U']' ) {
        ++first;
      }
      const auto end = pattern.find( U']', first );
      if ( end == std::u32string::npos ) {
        glob.append( pattern, i );
        break;
      }
      glob.append( pattern, i, end - i + 1 );
      i        = end;
      inPrefix = false;
    }
    else if ( ch == U'*' || ch == U'?' ) {
      glob += ch;
      inPrefix = false;
      if ( ch == U'*' ) {
        continue;
      }
    }
    else {
      // Qt globs have no backslash escape. Use one-character classes.
      if ( ch == U'\\' && i + 1 < pattern.size() && escapable.find( pattern[ i + 1 ] ) != escapable.npos ) {
        ch = pattern[ ++i ];
        glob += U'[';
        glob += ch;
        glob += U']';
      }
      else {
        glob += ch;
      }
      if ( inPrefix ) {
        literalPrefix += ch;
      }
    }
    ++minLength;
  }
  regexp = QRegularExpression::wildcardToRegularExpression( QString::fromStdU32String( glob ),
                                                            QRegularExpression::UnanchoredWildcardConversion );
}

QString wildcardsToRegexp( const QString & wc_str )
{
  return WildcardPattern( wc_str.toStdU32String() ).regexp;
}
