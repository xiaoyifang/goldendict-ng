#include <QRegularExpression>
#include "wildcard.hh"

static QString expandWildcardEscapes( const QString & wc_str )
{
  // Qt globs have no backslash escape. Express each escaped wildcard as a
  // one-character class instead, e.g. \? becomes [?] and \] becomes []].
  QString glob;
  qsizetype start = 0;
  for ( qsizetype i = 0; i + 1 < wc_str.size(); ++i ) {
    if ( wc_str[ i ] == '[' ) {
      // Leave existing classes alone. A leading ] after [ or [! is a member.
      ++i;
      if ( wc_str[ i ] == '!' ) {
        ++i;
      }
      if ( i < wc_str.size() && wc_str[ i ] == ']' ) {
        ++i;
      }
      i = wc_str.indexOf( ']', i );
      if ( i < 0 ) {
        break;
      }
    }
    else if ( wc_str[ i ] == '\\' && QStringLiteral( "*?[]" ).contains( wc_str[ i + 1 ] ) ) {
      glob += QStringView( wc_str ).mid( start, i - start );
      glob += '[';
      glob += wc_str[ ++i ];
      glob += ']';
      start = i + 1;
    }
  }
  if ( start == 0 ) {
    return wc_str;
  }
  glob += QStringView( wc_str ).mid( start );
  return glob;
}

QString wildcardsToRegexp( const QString & wc_str )
{
  const auto glob = expandWildcardEscapes( wc_str );
  return QRegularExpression::wildcardToRegularExpression( glob, QRegularExpression::UnanchoredWildcardConversion );
}
