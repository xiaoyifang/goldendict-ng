/* This file is part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#pragma once

#include "dictionary.hh"
#include "config.hh"
#include <QNetworkAccessManager>

/// Support for templated HTTP-based services (cloud TTS, online dictionary
/// APIs and so on). Only direct responses are handled: HTML, plain text or
/// raw audio bytes.
namespace HttpService {

using std::vector;

vector< sptr< Dictionary::Class > > makeDictionaries( const Config::HttpServices &, QNetworkAccessManager & );

} // namespace HttpService
