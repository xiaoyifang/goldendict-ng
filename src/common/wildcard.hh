#pragma once

#include <QString>
#include <string>

struct WildcardPattern
{
  explicit WildcardPattern( const std::u32string & pattern );

  QString regexp;
  std::u32string literalPrefix;
  size_t minLength = 0;
};

QString wildcardsToRegexp( const QString & wc_str );
