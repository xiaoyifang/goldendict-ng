/* This file is (c) 2008-2012 Konstantin Isakov <ikm@goldendict.org>
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#include "articleview.hh"
#include "dict/programs.hh"
#include "folding.hh"
#include "gestures.hh"
#include "globalbroadcaster.hh"
#include "globalregex.hh"
#include "speechclient.hh"
#include "utils.hh"
#include "webmultimediadownload.hh"
#include "htmlescape.hh"
#include "article_maker.hh"
#include "articlewebpage.hh"
#include <QBuffer>
#include <QClipboard>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileDialog>
#include <QMimeDatabase>
#include <QKeyEvent>
#include <QMenu>
#include <QMessageBox>
#include <QRegularExpression>
#include <QUuid>
#include <QTimer>
#include <QVariant>
#include <QDateTime>
#include <QJsonObject>
#include <QJsonArray>
#include <QWebChannel>
#include <QWebEngineHistory>
#include <QWebEngineScriptCollection>
#include <QWebEngineSettings>
#include <map>
#include <QApplication>
#include <QRandomGenerator>
#include <QWebEngineContextMenuRequest>
#include <QWebEngineFindTextResult>
#include <QStyleHints>
#include <utility>
#ifdef Q_OS_WIN32
  #include <windows.h>
  #include <QPainter>
#endif

using std::map;
using std::list;


namespace {

const char * const scrollToPrefix = "gdfrom-";

// Schemes of the top-level ArticleView document that are allowed to use the
// "articleview" QWebChannel bridge. Dictionary content is rendered into a
// gdlookup://localhost document, so these are the only schemes that should
// ever host it. Everything else - websites opened in the view, documents
// reached through a meta refresh, file:// pages, etc. - is untrusted content
// and must not be able to invoke native actions through the bridge.
bool isTrustedDocumentScheme( const QUrl & url )
{
  static const QSet< QString > trustedSchemes = { QStringLiteral( "gdlookup" ),
                                                  QStringLiteral( "bword" ),
                                                  QStringLiteral( "entry" ),
                                                  QStringLiteral( "gdinternal" ),
                                                  QStringLiteral( "qrc" ),
                                                  QStringLiteral( "about" ) };
  // An empty URL means the view hasn't started loading anything yet.
  return url.isEmpty() || trustedSchemes.contains( url.scheme() );
}

bool isScrollTo( const QString & id )
{
  return id.startsWith( scrollToPrefix );
}

QString dictionaryIdFromScrollTo( const QString & scrollTo )
{
  Q_ASSERT( isScrollTo( scrollTo ) );
  constexpr int scrollToPrefixLength = 7;
  return scrollTo.mid( scrollToPrefixLength );
}

QString searchStatusMessageNoMatches()
{
  return ArticleView::tr( "Phrase not found" );
}

QString searchStatusMessage( int activeMatch, int matchCount )
{
  Q_ASSERT( matchCount > 0 );
  Q_ASSERT( activeMatch > 0 );
  Q_ASSERT( activeMatch <= matchCount );
  return ArticleView::tr( "%1 of %2 matches" ).arg( activeMatch ).arg( matchCount );
}

// Build the AnkiConnect audio object carrying embedded (base64) audio bytes.
QJsonObject buildAnkiAudioDataObject( const QString & textField,
                                      const QString & word,
                                      const QByteArray & data,
                                      const QString & url )
{
  QJsonObject audioObj;
  audioObj.insert( "data", QString::fromLatin1( data.toBase64() ) );

  QString ext = "mp3";
  if ( url.contains( ".wav", Qt::CaseInsensitive ) ) {
    ext = "wav";
  }
  else if ( url.contains( ".ogg", Qt::CaseInsensitive ) ) {
    ext = "ogg";
  }
  else if ( url.contains( ".opus", Qt::CaseInsensitive ) ) {
    ext = "opus";
  }

  audioObj.insert(
    "filename",
    QString( "%1_%2.%3" ).arg( Utils::trimNonChar( word ) ).arg( QDateTime::currentMSecsSinceEpoch() ).arg( ext ) );

  QJsonArray fields;
  fields.append( textField );
  audioObj.insert( "fields", fields );
  return audioObj;
}

} // unnamed namespace

QString ArticleView::scrollToFromDictionaryId( const QString & dictionaryId )
{
  Q_ASSERT( !isScrollTo( dictionaryId ) );
  return scrollToPrefix + dictionaryId;
}

ArticleView::ArticleView( QWidget * parent,
                          ArticleNetworkAccessManager & nm,
                          bool popupView_,
                          const Config::Class & cfg_,
                          const QLineEdit * translateLine_,
                          QAction * dictionaryBarToggled_,
                          unsigned int currentGroupId_ ):
  QWidget( parent ),
  articleNetMgr( nm ),
  audioPlayer( *GlobalBroadcaster::instance()->getAudioPlayer() ),
  dictionaryGroup( std::make_unique< DictionaryGroup >( *GlobalBroadcaster::instance()->getAllDictionaries(),
                                                        *GlobalBroadcaster::instance()->getGroups() ) ),
  popupView( popupView_ ),
  cfg( cfg_ ),
  pasteAction( this ),
  articleUpAction( this ),
  articleDownAction( this ),
  goBackAction( this ),
  goForwardAction( this ),
  selectCurrentArticleAction( this ),
  copyAsTextAction( this ),
  inspectAction( this ),
  dictionaryBarToggled( dictionaryBarToggled_ ),
  currentGroupId( currentGroupId_ ),
  translateLine( translateLine_ )
{
  // setup GUI
  webview = new ArticleWebView( this );
  webview->setPopup( popupView );
  ftsSearchPanel = new FtsSearchPanel( this );
  searchPanel    = new SearchPanel( this );
  searchPanel->hide();
  ftsSearchPanel->hide();
  // Layout
  auto * mainLayout = new QVBoxLayout( this );
  mainLayout->addWidget( webview );
  mainLayout->addWidget( ftsSearchPanel );
  mainLayout->addWidget( searchPanel );

  webview->setSizePolicy( QSizePolicy::Expanding, QSizePolicy::Expanding );
  ftsSearchPanel->setSizePolicy( QSizePolicy::Expanding, QSizePolicy::Minimum );
  searchPanel->setSizePolicy( QSizePolicy::Expanding, QSizePolicy::Minimum );

  mainLayout->setContentsMargins( 0, 0, 0, 0 );

  // end UI setup

  connect( searchPanel->previous, &QPushButton::clicked, this, &ArticleView::on_searchPrevious_clicked );
  connect( searchPanel->next, &QPushButton::clicked, this, &ArticleView::on_searchNext_clicked );
  connect( searchPanel->close, &QPushButton::clicked, this, &ArticleView::on_searchCloseButton_clicked );
  connect( searchPanel->caseSensitive, &QCheckBox::toggled, this, &ArticleView::on_searchCaseSensitive_clicked );
  connect( searchPanel->lineEdit, &QLineEdit::textEdited, this, &ArticleView::on_searchText_textEdited );
  connect( searchPanel->lineEdit, &QLineEdit::returnPressed, this, &ArticleView::on_searchText_returnPressed );
  connect( ftsSearchPanel->next, &QPushButton::clicked, this, &ArticleView::on_ftsSearchNext_clicked );
  connect( ftsSearchPanel->previous, &QPushButton::clicked, this, &ArticleView::on_ftsSearchPrevious_clicked );

  //

  webview->setUp( const_cast< Config::Class * >( &cfg ) );

  syncBackgroundColorWithCfgDarkReader();

  goBackAction.setShortcut( QKeySequence( "Alt+Left" ) );
  webview->addAction( &goBackAction );
  connect( &goBackAction, &QAction::triggered, this, &ArticleView::back );

  goForwardAction.setShortcut( QKeySequence( "Alt+Right" ) );
  webview->addAction( &goForwardAction );
  connect( &goForwardAction, &QAction::triggered, this, &ArticleView::forward );

  webview->pageAction( QWebEnginePage::Copy )->setShortcut( QKeySequence::Copy );
  webview->addAction( webview->pageAction( QWebEnginePage::Copy ) );

  QAction * selectAll = webview->pageAction( QWebEnginePage::SelectAll );
  selectAll->setShortcut( QKeySequence::SelectAll );
  selectAll->setShortcutContext( Qt::WidgetWithChildrenShortcut );
  webview->addAction( selectAll );

  webview->setContextMenuPolicy( Qt::CustomContextMenu );

  connect( webview, &QWebEngineView::loadFinished, this, &ArticleView::loadFinished );

  connect( webview, &ArticleWebView::linkClicked, this, &ArticleView::linkClicked );

  connect( webview->page(), &QWebEnginePage::titleChanged, this, &ArticleView::handleTitleChanged );

  connect( webview, &QWidget::customContextMenuRequested, this, &ArticleView::contextMenuRequested );

  connect( webview->page(), &QWebEnginePage::linkHovered, this, &ArticleView::linkHovered );

  connect( webview, &ArticleWebView::doubleClicked, this, &ArticleView::doubleClicked );

  connect( webview, &ArticleWebView::searchSelectedText, this, &ArticleView::searchSelectedText );

  pasteAction.setShortcut( QKeySequence::Paste );
  webview->addAction( &pasteAction );
  connect( &pasteAction, &QAction::triggered, this, &ArticleView::pasteTriggered );

  articleUpAction.setShortcut( QKeySequence( "Alt+Up" ) );
  webview->addAction( &articleUpAction );
  connect( &articleUpAction, &QAction::triggered, this, &ArticleView::moveOneArticleUp );

  articleDownAction.setShortcut( QKeySequence( "Alt+Down" ) );
  webview->addAction( &articleDownAction );
  connect( &articleDownAction, &QAction::triggered, this, &ArticleView::moveOneArticleDown );

  selectCurrentArticleAction.setShortcut( QKeySequence( "Ctrl+Shift+A" ) );
  selectCurrentArticleAction.setText( tr( "Select Current Article" ) );
  webview->addAction( &selectCurrentArticleAction );
  connect( &selectCurrentArticleAction, &QAction::triggered, this, &ArticleView::selectCurrentArticle );

  copyAsTextAction.setShortcut( QKeySequence( "Ctrl+Shift+C" ) );
  copyAsTextAction.setText( tr( "Copy as text" ) );
  webview->addAction( &copyAsTextAction );
  connect( &copyAsTextAction, &QAction::triggered, this, &ArticleView::copyAsText );

  inspectAction.setShortcut( QKeySequence( Qt::Key_F12 ) );
  inspectAction.setText( tr( "Inspect" ) );
  webview->addAction( &inspectAction );


  connect( &inspectAction, &QAction::triggered, this, &ArticleView::inspectElement );

  webview->installEventFilter( this );
  searchPanel->installEventFilter( this );
  ftsSearchPanel->installEventFilter( this );

  QWebEngineSettings * settings = webview->settings();
  // Unknown schemes (not registered via QWebEngineUrlScheme) may only be
  // navigated to as a result of real user interaction, never from scripts.
  // The actual handling of all link clicks happens in
  // ArticleWebPage::acceptNavigationRequest.
  settings->setUnknownUrlSchemePolicy(
    QWebEngineSettings::UnknownUrlSchemePolicy::AllowUnknownUrlSchemesFromUserInteraction );

  settings->setAttribute( QWebEngineSettings::LocalContentCanAccessRemoteUrls, true );
  // More secure settings to prevent XSS attacks and filesystem access
  settings->setAttribute( QWebEngineSettings::LocalContentCanAccessFileUrls, false );
  settings->setAttribute( QWebEngineSettings::ErrorPageEnabled, false );
  settings->setAttribute( QWebEngineSettings::LinksIncludedInFocusChain, false );
  settings->setAttribute( QWebEngineSettings::PlaybackRequiresUserGesture, false );
  settings->setAttribute( QWebEngineSettings::JavascriptCanAccessClipboard,
                          cfg.preferences.enableJavaScriptClipboardAccess );
  settings->setAttribute( QWebEngineSettings::JavascriptCanPaste, cfg.preferences.enableJavaScriptClipboardAccess );
  settings->setAttribute( QWebEngineSettings::PrintElementBackgrounds, false );

  expandOptionalParts = cfg.preferences.alwaysExpandOptionalParts;
#ifndef Q_OS_MACOS
  webview->grabGesture( Gestures::GDPinchGestureType );
  webview->grabGesture( Gestures::GDSwipeGestureType );
#endif

  connect( GlobalBroadcaster::instance(), &GlobalBroadcaster::dictionaryChanges, this, &ArticleView::setActiveDictIds );
  connect( GlobalBroadcaster::instance(), &GlobalBroadcaster::dictionaryClear, this, &ArticleView::dictionaryClear );

  channel = new QWebChannel( webview->page() );
  agent   = new ArticleViewAgent( this );
  attachWebChannelToHtml();
  // Keep the bridge only for trusted documents: navigating to a remote
  // website (or any other untrusted document) removes it, navigating back
  // to dictionary content restores it.
  connect( webview, &QWebEngineView::urlChanged, this, &ArticleView::updateWebChannelAccess );
  ankiConnector = new AnkiConnector( this, cfg );
  connect( ankiConnector, &AnkiConnector::errorText, this, [ this ]( const QString & errorText ) {
    emit statusBarMessage( errorText );
  } );

  // Set up an Anki action if Anki integration is enabled in settings.
  if ( cfg.preferences.ankiConnectServer.enabled ) {
    sendToAnkiAction.setShortcut( QKeySequence( "Ctrl+Shift+N" ) );
    webview->addAction( &sendToAnkiAction );
    connect( &sendToAnkiAction, &QAction::triggered, this, &ArticleView::handleAnkiAction );
  }
}

// explicitly report the minimum size, to avoid
// sidebar widgets' improper resize during restore
QSize ArticleView::minimumSizeHint() const
{
  return searchPanel->minimumSizeHint();
}

void ArticleView::setCurrentGroupId( unsigned currentGrgId )
{
  currentGroupId = currentGrgId;
}
unsigned ArticleView::getCurrentGroupId()
{
  return currentGroupId;
}

void ArticleView::setAudioLink( QString audioLink )
{
  if ( audioLink_ != audioLink ) {
    audioLink_ = audioLink;
    lastAudioData.clear();
    lastAudioUrl.clear();
  }
}

QString ArticleView::getAudioLink() const
{
  return audioLink_;
}

ArticleView::~ArticleView()
{
  cleanupTemp();
  audioPlayer->stop();
  //channel->deregisterObject(this);
#ifndef Q_OS_MACOS
  webview->ungrabGesture( Gestures::GDPinchGestureType );
  webview->ungrabGesture( Gestures::GDSwipeGestureType );
#endif
}

void ArticleView::showDefinition( const QString & word,
                                  unsigned group,
                                  const QString & scrollTo,
                                  const Contexts & contexts_ )
{
  GlobalBroadcaster::instance()->pronounce_engine.reset();
  audioLink_.clear();
  lastAudioData.clear();
  lastAudioUrl.clear();
  currentWord = word.trimmed();
  if ( currentWord.isEmpty() ) {
    return;
  }
  historyMode = false;
  currentActiveDictIds.clear();
  // first, let's stop the player
  audioPlayer->stop();
  audioLink_.clear();

  QUrl req;
  QUrlQuery reqQuery;
  Contexts contexts( contexts_ );

  req.setScheme( "gdlookup" );
  req.setHost( "localhost" );
  reqQuery.addQueryItem( "word", word );
  reqQuery.addQueryItem( "group", QString::number( group ) );
  if ( cfg.preferences.ignoreDiacritics ) {
    reqQuery.addQueryItem( "ignore_diacritics", "1" );
  }

  if ( scrollTo.size() ) {
    reqQuery.addQueryItem( "scrollto", scrollTo );
  }

  if ( delayedHighlightText.size() ) {
    reqQuery.addQueryItem( "regexp", delayedHighlightText );
    delayedHighlightText.clear();
  }

  if ( Contexts::Iterator pos = contexts.find( "gdanchor" ); pos != contexts.end() ) {
    reqQuery.addQueryItem( "gdanchor", contexts[ "gdanchor" ] );
    contexts.erase( pos );
  }

  if ( popupView ) {
    reqQuery.addQueryItem( "popup", "1" );
  }

  if ( contexts.size() ) {
    QBuffer buf;
    buf.open( QIODevice::WriteOnly );
    QDataStream stream( &buf );
    stream << contexts;
    buf.close();

    reqQuery.addQueryItem( "contexts", QString::fromLatin1( buf.buffer().toBase64() ) );
  }


  req.setQuery( reqQuery );

  // Any search opened is probably irrelevant now
  closeSearch();

  //log, req request
  qDebug() << "req url:" << req.toString();

  //QApplication::setOverrideCursor( Qt::WaitCursor );
  webview->setCursor( Qt::WaitCursor );
  load( req );

  // Update headwords history
  emit sendWordToHistory( word );
}

void ArticleView::showDefinition( const QString & word,
                                  const QStringList & dictIDs,
                                  const QString & searchRegExp,
                                  unsigned group,
                                  bool ignoreDiacritics )
{
  GlobalBroadcaster::instance()->pronounce_engine.reset();
  if ( dictIDs.isEmpty() ) {
    return;
  }
  currentWord = word.trimmed();
  if ( currentWord.isEmpty() ) {
    return;
  }
  historyMode = false;
  //clear founded dicts.
  currentActiveDictIds.clear();
  // first, let's stop the player
  audioPlayer->stop();
  audioLink_.clear();
  lastAudioData.clear();
  lastAudioUrl.clear();

  QUrl req;
  QUrlQuery reqQuery;

  req.setScheme( "gdlookup" );
  req.setHost( "localhost" );

  reqQuery.addQueryItem( "word", word );
  reqQuery.addQueryItem( "dictionaries", dictIDs.join( "," ) );
  reqQuery.addQueryItem( "regexp", searchRegExp );
  reqQuery.addQueryItem( "group", QString::number( group ) );
  if ( ignoreDiacritics ) {
    reqQuery.addQueryItem( "ignore_diacritics", "1" );
  }

  if ( popupView ) {
    reqQuery.addQueryItem( "popup", "1" );
  }

  req.setQuery( reqQuery );

  // Any search opened is probably irrelevant now
  closeSearch();

  webview->setCursor( Qt::WaitCursor );

  load( req );

  // Update headwords history
  emit sendWordToHistory( word );
}

void ArticleView::showDefinition( const QString & word,
                                  const QStringList & dictIDs,
                                  unsigned group,
                                  bool ignoreDiacritics )
{
  showDefinition( word, dictIDs, {}, group, ignoreDiacritics );
}

void ArticleView::sendToAnki( const QString & word,
                              const QString & dict_definition,
                              const QString & sentence,
                              const QByteArray & audioData,
                              const QString & audioFileName )
{
  // Allow users to opt out of automatic audio attachments.
  if ( !cfg.preferences.ankiConnectServer.addAudio ) {
    ankiConnector->sendToAnki( word, dict_definition, sentence, QJsonObject() );
    return;
  }

  QJsonObject audioObj;
  QByteArray data = audioData;
  QString url     = audioFileName;

  if ( data.isEmpty() && !lastAudioData.isEmpty() ) {
    data = lastAudioData;
    url  = lastAudioUrl;
  }

  // If no data yet, but we have a local sound link, try to fetch it first
  if ( data.isEmpty() && !audioLink_.isEmpty() && !Utils::Url::isWebAudioUrl( QUrl( audioLink_ ) ) ) {
    QUrl audioUrl( audioLink_ );
    if ( audioUrl.scheme() == "gdau" && fetchAnkiAudioAndSend( word, dict_definition, sentence, audioUrl ) ) {
      return;
    }
  }

  if ( !data.isEmpty() ) {
    audioObj = buildAnkiAudioDataObject( cfg.preferences.ankiConnectServer.text, word, data, url );
  }
  else if ( Utils::Url::isWebAudioUrl( QUrl( audioLink_ ) ) ) {
    audioObj.insert( "url", audioLink_ );
    audioObj.insert(
      "filename",
      QString( "%1_%2.mp3" ).arg( Utils::trimNonChar( word ) ).arg( QDateTime::currentMSecsSinceEpoch() ) );
    QJsonArray fields;
    fields.append( cfg.preferences.ankiConnectServer.text );
    audioObj.insert( "fields", fields );
  }

  ankiConnector->sendToAnki( word, dict_definition, sentence, audioObj );
}

bool ArticleView::fetchAnkiAudioAndSend( const QString & word,
                                         const QString & dict_definition,
                                         const QString & sentence,
                                         const QUrl & audioUrl )
{
  sptr< Dictionary::Class > dict = dictionaryGroup->getDictionaryById( audioUrl.host().toStdString() );
  if ( !dict ) {
    return false;
  }

  try {
    // Mirror playAudio(): restore '?'/'#' that QUrl may have parsed out of
    // the resource name, so dictionaries that key audio behind them resolve.
    const QString resourceName = Utils::Url::resourceNameFromUrl( audioUrl );

    if ( !Utils::isSafeResourceName( resourceName ) ) {
      qWarning() << "sendToAnki: blocked unsafe audio resource path" << audioUrl;
      return false;
    }

    qDebug() << "sendToAnki: fetching audio resource for" << word << "from" << audioUrl;

    sptr< Dictionary::DataRequest > req = dict->getResource( resourceName.toUtf8().data() );

    // Terminal dispatch must call ankiConnector directly, never re-enter
    // ArticleView::sendToAnki(): doing so with empty bytes would loop back
    // here (audioLink_ is still set) and recurse. A finished request with
    // dataSize() <= 0 carries no usable audio, so the note goes out without.
    auto sendNote =
      [ this, word, dict_definition, sentence, audioUrl ]( const sptr< Dictionary::DataRequest > & request ) {
        QJsonObject audioObj;
        if ( request->isFinished() && request->dataSize() > 0 ) {
          const vector< char > & bytes = request->getFullData();
          audioObj                     = buildAnkiAudioDataObject( cfg.preferences.ankiConnectServer.text,
                                                                   word,
                                                                   QByteArray( bytes.data(), bytes.size() ),
                                                                   audioUrl.toString() );
        }
        else {
          qDebug() << "sendToAnki: no audio data, sending note without audio for" << word;
        }
        ankiConnector->sendToAnki( word, dict_definition, sentence, audioObj );
      };

    if ( req->isFinished() ) {
      sendNote( req );
      return true;
    }

    // Guard the async audio fetch with a timeout. If the dictionary never
    // delivers the resource, fall back to sending the note without audio
    // instead of swallowing the Anki export silently.
    auto * timeout = new QTimer( this );
    timeout->setSingleShot( true );
    auto done = std::make_shared< bool >( false );

    connect( req.get(), &Dictionary::Request::finished, this, [ req, timeout, done, sendNote ]() {
      if ( *done ) {
        return;
      }
      *done = true;
      timeout->stop();
      timeout->deleteLater();
      sendNote( req );
    } );

    connect( timeout, &QTimer::timeout, this, [ word, req, timeout, done, sendNote ]() {
      if ( *done ) {
        return;
      }
      *done = true;
      timeout->deleteLater();
      if ( !req->isFinished() ) {
        qDebug() << "sendToAnki: audio fetch timed out for" << word;
      }
      sendNote( req );
    } );

    timeout->start( 5000 );
    return true;
  }
  catch ( std::exception & e ) {
    qDebug() << "sendToAnki: audio fetch failed:" << e.what() << "- sending note without audio";
    return false;
  }
}


void ArticleView::inspectElement()
{
  emit inspectSignal( webview->page() );
}

void ArticleView::loadFinished( bool result )
{
  setZoomFactor( cfg.preferences.zoomFactor );
  webview->unsetCursor();
  if ( !result ) {
    auto * articlePage = qobject_cast< ArticleWebPage * >( webview->page() );
    if ( !articlePage || !articlePage->takeResourceClickRejection() ) {
      qWarning() << "article loaded unsuccessful:" << webview->url().toString();
    }
    return;
  }
  QUrl url = webview->url();
  if ( url.url() == "about:blank" ) {
    return;
  }
  const QString urlString = url.url();
  qDebug() << "article view loaded url:" << ( urlString.length() > 50 ? urlString.left( 50 ) + "..." : urlString )
           << result;

  // Skip dictionary-specific logic for website views
  if ( !isWebsiteView ) {
    if ( cfg.preferences.autoScrollToTargetArticle ) {
      const QString scrollTo = Utils::Url::queryItemValue( url, "scrollto" );
      if ( isScrollTo( scrollTo ) ) {
        setCurrentArticle( scrollTo, true );
      }
      else {
        setActiveArticleId( "" );
      }
    }
    else {
      //clear current active dictionary id;
      setActiveArticleId( "" );
    }

    // Expand collapsed article if only one loaded - only for dictionary views
    webview->page()->runJavaScript(
      QString( "if (typeof gdCheckArticlesNumber === 'function') { gdCheckArticlesNumber(); }" ) );

    if ( !Utils::Url::queryItemValue( url, "gdanchor" ).isEmpty() ) {
      const QString anchor = QUrl::fromPercentEncoding( Utils::Url::encodedQueryItemValue( url, "gdanchor" ) );

      // Find GD anchor on page
      url.clear();
      url.setFragment( anchor );
      webview->page()->runJavaScript(
        QString( "window.location.hash = \"%1\"" ).arg( QString::fromUtf8( url.toEncoded() ) ) );
    }

    // Only highlight FTS results for dictionary views
    if ( Utils::Url::hasQueryItem( webview->url(), "regexp" ) ) {
      highlightFTSResults();
    }
  }
  else {
    // Inject JavaScript for website views
    injectDarkModeJavaScript();
    injectWebsiteConfigScript();
  }

  // Clicking an audio/video resource link rejects the navigation in
  // ArticleWebPage::acceptNavigationRequest, which makes QtWebEngine emit
  // loadFinished(false). Only a real document load announces pageLoaded.
  if ( result ) {
    emit pageLoaded( this );
  }
}

void ArticleView::handleTitleChanged( const QString & title )
{
  // Use custom title if it's a website view and custom title is set; otherwise use the original title
  QString displayTitle = ( isWebsiteView && !customTitle.isEmpty() ) ? customTitle : title;

  if ( !displayTitle.isEmpty() && !displayTitle.contains( "://" ) ) {
    emit titleChanged( this, displayTitle );
  }
}

unsigned ArticleView::getGroup( const QUrl & url )
{
  if ( url.scheme() == "gdlookup" && Utils::Url::hasQueryItem( url, "group" ) ) {
    return Utils::Url::queryItemValue( url, "group" ).toUInt();
  }

  return 0;
}

QStringList ArticleView::getArticlesList()
{
  return currentActiveDictIds;
}

QString ArticleView::getActiveArticleId()
{
  return activeDictId;
}

void ArticleView::setActiveArticleId( const QString & dictId )
{
  this->activeDictId = dictId;
}

QString ArticleView::getCurrentArticle()
{
  const QString dictId = getActiveArticleId();
  return scrollToFromDictionaryId( dictId );
}

void ArticleView::jumpToDictionary( const QString & id, bool force )
{
  // Skip dictionary jump for website views
  if ( isWebsiteView ) {
    return;
  }

  // jump only if neceessary, or when forced
  if ( const QString targetArticle = scrollToFromDictionaryId( id ); force && targetArticle != getCurrentArticle() ) {
    setCurrentArticle( targetArticle, true );
  }
}

bool ArticleView::setCurrentArticle( const QString & id, bool moveToIt )
{
  // Skip dictionary article navigation for website views
  if ( isWebsiteView ) {
    return false;
  }

  if ( !isScrollTo( id ) ) {
    return false; // Incorrect id
  }

  if ( !webview->isVisible() ) {
    return false; // No action on background page, scrollIntoView there don't work
  }

  if ( moveToIt ) {
    QString dictId = id.mid( 7 );
    if ( dictId.isEmpty() ) {
      return false;
    }
    QString script =
      QString(
        "var elem=document.getElementById('%1'); "
        "if(elem!=undefined){elem.scrollIntoView(true);} if(typeof gdMakeArticleActive !='undefined') gdMakeArticleActive('%2',true);" )
        .arg( id, dictId );
    onJsActiveArticleChanged( id );
    webview->page()->runJavaScript( script );
    setActiveArticleId( dictId );
  }
  return true;
}

void ArticleView::selectCurrentArticle()
{
  // Skip dictionary article selection for website views
  if ( isWebsiteView ) {
    return;
  }

  webview->page()->runJavaScript(
    QString(
      "gdSelectArticle( '%1' );var elem=document.getElementById('%2'); if(elem!=undefined){elem.scrollIntoView(true);}" )
      .arg( getActiveArticleId(), getCurrentArticle() ) );
}

void ArticleView::isFramedArticle( const QString & ca, const std::function< void( bool ) > & callback )
{
  if ( ca.isEmpty() ) {
    callback( false );
  }

  webview->page()->runJavaScript( QString( "!!document.getElementById('gdexpandframe-%1');" ).arg( ca.mid( 7 ) ),
                                  [ callback ]( const QVariant & res ) {
                                    callback( res.toBool() );
                                  } );
}

void ArticleView::tryMangleWebsiteClickedUrl( QUrl & url, Contexts & contexts )
{
  // Don't try mangling audio urls, even if they are from the framed websites

  if ( !url.isValid() ) {
    return;
  }
  if ( ( url.scheme() == "http" || url.scheme() == "https" ) && !Utils::Url::isWebAudioUrl( url ) ) {
    // Maybe a link inside a website was clicked?

    QString ca = getCurrentArticle();
    isFramedArticle( ca, []( bool framed ) {} );
  }
}

void ArticleView::load( const QUrl & url, const QString & customTitle )
{
  // Save custom title if provided
  this->customTitle = customTitle;

  // Auto-detect if this is a website URL
  if ( url.scheme() == "http" || url.scheme() == "https" ) {
    isWebsiteView = true;
    setWebsiteHost( url.host() );
  }
  else {
    isWebsiteView = false;
  }
  webview->load( url );
}

void ArticleView::cleanupTemp()
{
  // Clean up desktop opened temporary files
  auto it = desktopOpenedTempFiles.begin();
  while ( it != desktopOpenedTempFiles.end() ) {
    if ( QFile::remove( *it ) ) {
      it = desktopOpenedTempFiles.erase( it );
    }
    else {
      ++it;
    }
  }

  // Clean up audio temporary files for clipboard
  it = audioTempFiles.begin();
  while ( it != audioTempFiles.end() ) {
    if ( QFile::remove( *it ) ) {
      it = audioTempFiles.erase( it );
    }
    else {
      ++it;
    }
  }
}

void ArticleView::injectDarkModeJavaScript()
{
  // Check if dark reader mode is enabled for website views
  if ( !isDarkModeEnabled() ) {
    return;
  }

  const auto & dr         = cfg.preferences.darkReader;
  QString injectionScript = QStringLiteral(
                              R"(
    (function() {
      // Prevent duplicate injection
      if (window.gdDarkModeInjected) return;
      window.gdDarkModeInjected = true;

      // Function to inject Dark Reader
      function injectDarkReader() {
        // Check if Dark Reader is already loaded
        if (typeof DarkReader === 'undefined') {
          // Create script element for darkreader
          var script = document.createElement('script');
          script.type = 'text/javascript';
          script.src = 'qrc:///scripts/darkreader.js';
          script.onload = function() {
            if (window.DarkReader) {
              // Set fetch method with no-cors mode to bypass CORS restrictions
              if (typeof window.DarkReader.setFetchMethod !== 'undefined') {
                // Custom fetch wrapper with no-cors mode
                const customFetch = (url, options = {}) => {
                  const fetchOptions = {...options, mode: 'no-cors'};
                  return window.fetch(url, fetchOptions);
                };
                window.DarkReader.setFetchMethod(customFetch);
              }
              window.DarkReader.enable({
                mode: 1,
                brightness: %1,
                contrast: %2,
                sepia: %3,
                grayscale: %4
              });
            }
          };
          script.onerror = function() {
            console.warn('Failed to load Dark Reader');
          };
          document.head.appendChild(script);
        } else {
          // Dark Reader already exists, enable it
          // Set fetch method with no-cors mode to bypass CORS restrictions
          if (typeof window.DarkReader.setFetchMethod !== 'undefined') {
            // Custom fetch wrapper with no-cors mode
            const customFetch = (url, options = {}) => {
              const fetchOptions = {...options, mode: 'no-cors'};
              return window.fetch(url, fetchOptions);
            };
            window.DarkReader.setFetchMethod(customFetch);
          }
          window.DarkReader.enable({
            mode: 1,
            brightness: %1,
            contrast: %2,
            sepia: %3,
            grayscale: %4
          });
        }
      }

      // Inject after page load
      if (document.readyState === 'loading') {
        document.addEventListener('DOMContentLoaded', injectDarkReader);
      } else {
        injectDarkReader();
      }
    })();
  )" )
                              .arg( dr.brightness )
                              .arg( dr.contrast )
                              .arg( dr.sepia )
                              .arg( dr.grayscale );

  webview->page()->runJavaScript( injectionScript );
}

void ArticleView::injectWebsiteConfigScript()
{
  // Skip if not a website view
  if ( !isWebsiteView ) {
    return;
  }

  // Find website configuration for current host
  const QString host = websiteHost;
  QString scriptConfigValue;

  // Look for website configuration matching the current host
  for ( const auto & website : cfg.webSites ) {
    if ( website.enabled && website.url.contains( host, Qt::CaseInsensitive ) ) {
      scriptConfigValue = website.script;
      break;
    }
  }

  // If no script found for this host, return
  if ( scriptConfigValue.isEmpty() ) {
    return;
  }

  // Check if scriptConfigValue is a file path
  QFileInfo scriptFile( scriptConfigValue );

  // If it's a relative path, look in the config directory
  if ( scriptFile.isRelative() ) {
    scriptFile.setFile( QDir( Config::getConfigDir() ), scriptConfigValue );
  }

  QString finalScriptContent;

  // If the file exists, load the script content from the file
  if ( scriptFile.exists() ) {
    QFile file( scriptFile.absoluteFilePath() );
    if ( file.open( QIODevice::ReadOnly | QIODevice::Text ) ) {
      finalScriptContent = file.readAll();
      file.close();
    }
  }
  else {
    // If not a file, use the config value directly as script content
    finalScriptContent = scriptConfigValue;
  }

  // Inject the website-specific script
  webview->page()->runJavaScript( finalScriptContent );
}

// This method has been moved to GlobalBroadcaster::isDarkReaderModeEnabled()
// To check dark reader mode status, use GlobalBroadcaster::instance()->isDarkReaderModeEnabled() instead
bool ArticleView::isDarkModeEnabled() const
{
  return GlobalBroadcaster::instance()->isDarkReaderModeEnabled();
}


bool ArticleView::handleF3( QObject * /*obj*/, QEvent * ev )
{
  if ( ev->type() == QEvent::ShortcutOverride || ev->type() == QEvent::KeyPress ) {
    QKeyEvent * ke = static_cast< QKeyEvent * >( ev );
    if ( ke->key() == Qt::Key_F3 && isSearchOpened() ) {
      if ( !ke->modifiers() ) {
        if ( ev->type() == QEvent::KeyPress ) {
          on_searchNext_clicked();
        }

        ev->accept();
        return true;
      }

      if ( ke->modifiers() == Qt::ShiftModifier ) {
        if ( ev->type() == QEvent::KeyPress ) {
          on_searchPrevious_clicked();
        }

        ev->accept();
        return true;
      }
    }
    if ( ke->key() == Qt::Key_F3 && ftsSearchPanel->isVisible() ) {
      if ( !ke->modifiers() ) {
        if ( ev->type() == QEvent::KeyPress ) {
          on_ftsSearchNext_clicked();
        }

        ev->accept();
        return true;
      }

      if ( ke->modifiers() == Qt::ShiftModifier ) {
        if ( ev->type() == QEvent::KeyPress ) {
          on_ftsSearchPrevious_clicked();
        }

        ev->accept();
        return true;
      }
    }
  }

  return false;
}

bool ArticleView::eventFilter( QObject * obj, QEvent * ev )
{
#ifdef Q_OS_MACOS

  if ( ev->type() == QEvent::NativeGesture ) {
    qDebug() << "it's a Native Gesture!";
    // handle Qt::ZoomNativeGesture Qt::SmartZoomNativeGesture here
    // ignore swipe left/right.
    // QWebEngine can handle Qt::SmartZoomNativeGesture.
  }

#else
  if ( ev->type() == QEvent::Gesture ) {
    Gestures::GestureResult result;
    QPoint pt;

    bool handled = Gestures::handleGestureEvent( obj, ev, result, pt );

    if ( handled ) {
      if ( result == Gestures::ZOOM_IN )
        emit zoomIn();
      else if ( result == Gestures::ZOOM_OUT )
        emit zoomOut();
      else if ( result == Gestures::SWIPE_LEFT )
        back();
      else if ( result == Gestures::SWIPE_RIGHT )
        forward();
      else if ( result == Gestures::SWIPE_UP || result == Gestures::SWIPE_DOWN ) {
        int delta        = result == Gestures::SWIPE_UP ? -120 : 120;
        QWidget * widget = static_cast< QWidget * >( obj );

        QPoint angleDelta( 0, delta );
        QPoint pixelDetal;
        QWidget * child = widget->childAt( widget->mapFromGlobal( pt ) );
        if ( child ) {
          QWheelEvent whev( child->mapFromGlobal( pt ),
                            pt,
                            pixelDetal,
                            angleDelta,
                            Qt::NoButton,
                            Qt::NoModifier,
                            Qt::NoScrollPhase,
                            false );
          qApp->sendEvent( child, &whev );
        }
        else {
          QWheelEvent whev( widget->mapFromGlobal( pt ),
                            pt,
                            pixelDetal,
                            angleDelta,
                            Qt::NoButton,
                            Qt::NoModifier,
                            Qt::NoScrollPhase,
                            false );
          qApp->sendEvent( widget, &whev );
        }
      }
    }

    return handled;
  }

  if ( ev->type() == QEvent::MouseMove ) {
    if ( Gestures::isFewTouchPointsPresented() ) {
      ev->accept();
      return true;
    }
  }
#endif

  if ( handleF3( obj, ev ) ) {
    return true;
  }

  if ( obj == webview ) {

    if ( ev->type() == QEvent::KeyPress ) {
      auto keyEvent = static_cast< QKeyEvent * >( ev );

      if ( keyEvent->modifiers() & ( Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier ) ) {
        return false; // A non-typing modifier is pressed
      }

      if ( Utils::ignoreKeyEvent( keyEvent ) || keyEvent->key() == Qt::Key_Return
           || keyEvent->key() == Qt::Key_Enter ) {
        return false; // Those key have other uses than to start typing
      }

      QString text = keyEvent->text();

      if ( text.size() ) {
        emit typingEvent( text );
        return true;
      }
    }
    else if ( ev->type() == QEvent::Wheel ) {
      QWheelEvent * pe = static_cast< QWheelEvent * >( ev );
      if ( pe->modifiers().testFlag( Qt::ControlModifier ) ) {
        if ( pe->angleDelta().y() > 0 ) {
          zoomIn();
        }
        else {
          zoomOut();
        }
      }
    }
  }
  else {
    return QWidget::eventFilter( obj, ev );
  }

  return false;
}

void ArticleView::linkHovered( const QString & link )
{
  QString msg;
  QUrl url( link );

  if ( url.scheme() == "bres" ) {
    msg = tr( "Resource" );
  }
  else if ( url.scheme() == "gdtts" ) {
    msg = tr( "TTS Voice" );
  }
  else if ( url.scheme() == "gdau" || Utils::Url::isAudioUrl( url ) ) {
    msg = tr( "Audio" );
  }

  else if ( url.scheme() == "gdvideo" ) {
    if ( url.path().isEmpty() ) {
      msg = tr( "Video" );
    }
    else {
      QString path = url.path();
      if ( path.startsWith( '/' ) ) {
        path = path.mid( 1 );
      }
      msg = tr( "Video: %1" ).arg( path );
    }
  }
  else if ( url.scheme() == "gdlookup" || url.scheme().compare( "bword" ) == 0
            || url.scheme().compare( "gdwiki" ) == 0 ) {
    QString def = url.path( QUrl::FullyDecoded );
    if ( def.startsWith( "/wiki/" ) ) {
      def = def.mid( 6 );
    }
    else if ( def.startsWith( "/" ) ) {
      def = def.mid( 1 );
    }

    if ( Utils::Url::hasQueryItem( url, "dict" ) ) {
      // Link to other dictionary
      QString dictName( Utils::Url::queryItemValue( url, "dict" ) );
      if ( !dictName.isEmpty() ) {
        msg = tr( "Definition from dictionary \"%1\": %2" ).arg( dictName, def );
      }
    }

    if ( msg.isEmpty() ) {
      if ( def.isEmpty() && url.hasFragment() ) {
        msg = '#' + url.fragment(); // this must be a citation, footnote or backlink
      }
      else {
        msg = tr( "Definition: %1" ).arg( def );
      }
    }
  }
  else {
    msg = link;
  }

  emit statusBarMessage( msg );
}

void ArticleView::attachWebChannelToHtml()
{
  // set the web channel to be used by the page
  // see http://doc.qt.io/qt-5/qwebenginepage.html#setWebChannel
  webview->page()->setWebChannel( channel, QWebEngineScript::MainWorld );

  // register QObjects to be exposed to JavaScript
  channel->registerObject( QStringLiteral( "articleview" ), agent );
  webChannelAttached = true;
}

bool ArticleView::isBridgeTrusted() const
{
  // Website views are dedicated to browsing remote content.
  if ( isWebsiteView ) {
    return false;
  }
  return isTrustedDocumentScheme( webview->url() );
}

void ArticleView::updateWebChannelAccess()
{
  const bool trusted = isBridgeTrusted();
  if ( trusted == webChannelAttached ) {
    return;
  }

  if ( trusted ) {
    channel->registerObject( QStringLiteral( "articleview" ), agent );
  }
  else {
    // Untrusted top-level document (a website opened in the view, a page
    // reached through a meta refresh, etc.): remove the bridge so that such
    // content cannot invoke native actions like opening file:// URLs or
    // launching programs.
    qDebug() << "Revoking articleview webchannel for untrusted document:" << webview->url();
    channel->deregisterObject( agent );
  }
  webChannelAttached = trusted;
}

void ArticleView::linkClicked( const QUrl & url_ )
{
  Qt::KeyboardModifiers kmod = QApplication::keyboardModifiers();

  // Lock jump on links while Alt key is pressed
  if ( kmod & Qt::AltModifier ) {
    return;
  }

  QUrl url( url_ );
  Contexts contexts;

  tryMangleWebsiteClickedUrl( url, contexts );

  // Dispatch native actions directly, bypassing the modifier-based new-tab
  // path. These are synthetic commands, not document links, so opening them
  // in a new tab would fail anyway.
  if ( url.scheme() == "gdinternal" && url.host() == "action" ) {
    // Only the application-owned welcome page may trigger native actions.
    // Third-party dictionary articles and external pages must not be able to
    // pop up native dialogs through injected gdinternal://action links.
    const QUrl current     = webview->url();
    const bool fromWelcome = current.scheme() == "gdinternal" && current.host() == "welcome-page";
    if ( fromWelcome ) {
      emit nativeActionRequested( url.path( QUrl::FullyDecoded ).mid( 1 ) );
    }
    webview->resetMidButtonPressed();
    return;
  }

  if ( !popupView && ( webview->isMidButtonPressed() || ( kmod & ( Qt::ControlModifier | Qt::ShiftModifier ) ) )
       && !isAudioLink( url ) ) {
    // Mid button or Control/Shift is currently pressed - open the link in new tab
    webview->resetMidButtonPressed();
    emit openLinkInNewTab( url, webview->url(), getCurrentArticle(), contexts );
  }
  else {
    openLink( url, webview->url(), getCurrentArticle(), contexts );
  }
}

void ArticleView::makeAnkiCardFromArticle( const QString & article_id )
{
  const auto js_code = QString( R"EOF(document.getElementById("gd-%1").innerText)EOF" ).arg( article_id );
  webview->page()->runJavaScript( js_code, [ this ]( const QVariant & article_text ) {
    sendToAnki( getWord(), article_text.toString(), translateLine->text() );
  } );
}

void ArticleView::openLink( const QUrl & url, const QUrl & ref, const QString & scrollTo, const Contexts & contexts_ )
{
  audioPlayer->stop();
  qDebug() << "open link url:" << url;

  // Native action links may be reached through the context-menu "Follow Link"
  // path as well as the normal click path. Dispatch them here too so they
  // never silently drop out of a context-menu navigation.
  if ( url.scheme() == "gdinternal" && url.host() == "action" ) {
    const QUrl current     = webview->url();
    const bool fromWelcome = current.scheme() == "gdinternal" && current.host() == "welcome-page";
    if ( fromWelcome ) {
      emit nativeActionRequested( url.path( QUrl::FullyDecoded ).mid( 1 ) );
    }
    return;
  }

  auto [ valid, word ] = Utils::Url::getQueryWord( url );
  if ( valid && word.isEmpty() ) {
    //if valid=true and word is empty,the url must be a invalid gdlookup url.
    //else if valid=false,the url should be external urls.
    return;
  }

  Contexts contexts( contexts_ );

  if ( url.scheme().compare( "ankisearch" ) == 0 ) {
    ankiConnector->ankiSearch( url.path() );
    return;
  }
  else if ( url.scheme().compare( "ankicard" ) == 0 ) {
    // If article id is set in path and selection is empty, use text from the current article.
    // Otherwise, grab currently selected text and use it as the definition.
    if ( !url.path().isEmpty() && webview->selectedText().isEmpty() ) {
      makeAnkiCardFromArticle( url.path() );
    }
    else {
      sendToAnki( webview->title(), webview->selectedText(), translateLine->text() );
    }
    qDebug() << "requested to make Anki card.";
    return;
  }
  else if ( url.scheme().compare( "bword" ) == 0 || url.scheme().compare( "entry" ) == 0 ) {
    if ( Utils::Url::hasQueryItem( ref, "dictionaries" ) ) {
      QStringList dictsList = Utils::Url::queryItemValue( ref, "dictionaries" ).split( ",", Qt::SkipEmptyParts );

      showDefinition( word, dictsList, getGroup( ref ), false );
    }
    else {
      showDefinition( word, getGroup( ref ), scrollTo, contexts );
    }
  }
  else if ( url.scheme() == "gdlookup" ) // Plain html links inherit gdlookup scheme
  {
    if ( url.hasFragment() ) {
      webview->page()->runJavaScript(
        QString( "window.location = \"%1\"" ).arg( QString::fromUtf8( url.toEncoded() ) ) );
    }
    else {
      if ( Utils::Url::hasQueryItem( url, "dictionaries" ) ) {
        // Specific dictionary group from full-text search
        QStringList dictsList = Utils::Url::queryItemValue( url, "dictionaries" ).split( ",", Qt::SkipEmptyParts );

        showDefinition( word, dictsList, getGroup( url ), false );
        return;
      }

      QString newScrollTo( scrollTo );
      if ( Utils::Url::hasQueryItem( url, "dict" ) ) {
        // Link to other dictionary
        QString dictName( Utils::Url::queryItemValue( url, "dict" ) );
        auto dict = dictionaryGroup->getDictionaryByName( dictName );
        if ( dict ) {
          newScrollTo = scrollToFromDictionaryId( QString::fromUtf8( dict->getId().c_str() ) );
        }
      }

      if ( Utils::Url::hasQueryItem( url, "gdanchor" ) ) {
        contexts[ "gdanchor" ] = Utils::Url::queryItemValue( url, "gdanchor" );
      }

      showDefinition( word, getGroup( ref ), newScrollTo, contexts );
    }
  }
  else if ( url.scheme() == "gdwiki" ) {
    // Wiki article links are rewritten by the MediaWiki dictionary to this
    // scheme so that the target title survives in the article HTML. Look the
    // word up in the current group, like a gdlookup link would do.
    if ( url.hasFragment() ) {
      contexts[ "gdanchor" ] = url.fragment( QUrl::FullyDecoded );
    }
    showDefinition( word, getGroup( ref ), scrollTo, contexts );
  }
  else if ( url.scheme() == "bres" || url.scheme() == "gdau" || url.scheme() == "gdvideo"
            || Utils::Url::isAudioUrl( url ) ) {
    playAudio( url );
  }
  else if ( Utils::isExternalLink( url ) ) {
    // Use the system handler for the conventional external links
    QDesktopServices::openUrl( url );
  }
}

void ArticleView::playAudio( const QUrl & url )
{
  audioPlayer->stop();
  qDebug() << "play audio [url]:" << url;

  if ( url.scheme() == "bres" || url.scheme() == "gdau" || url.scheme() == "gdvideo"
       || Utils::Url::isAudioUrl( url ) ) {

    // Download it
    if ( Utils::Url::isWebAudioUrl( url ) ) {
      sptr< Dictionary::DataRequest > req = std::make_shared< Dictionary::WebMultimediaDownload >( url, articleNetMgr );

      connect(
        req.get(),
        &Dictionary::Request::finished,
        this,
        [ req, this ]() {
          audioDownloadFinished( req );
        },
        Qt::SingleShotConnection );
    }
    else if ( url.scheme() == "gdau" ) {
      // Since searches should be limited to current group, we just do them
      // here ourselves since otherwise we'd need to pass group id to netmgr
      // and it should've been having knowledge of the current groups, too.

      sptr< Dictionary::Class > dict = dictionaryGroup->getDictionaryById( url.host().toStdString() );

      if ( dict ) {
        try {
          const QString resourceName = Utils::Url::resourceNameFromUrl( url );

          if ( !Utils::isSafeResourceName( resourceName ) ) {
            qWarning() << "playAudio: blocked unsafe audio resource path" << url;
            return;
          }

          sptr< Dictionary::DataRequest > req = dict->getResource( resourceName.toUtf8().data() );

          if ( !req->isFinished() ) {
            // Queued loading
            connect(
              req.get(),
              &Dictionary::Request::finished,
              this,
              [ req, this ]() {
                audioDownloadFinished( req );
              },
              Qt::SingleShotConnection );
          }
          else {
            // Immediate loading
            audioDownloadFinished( req );
          }
        }
        catch ( std::exception & e ) {
          emit statusBarMessage( tr( "ERROR: %1" ).arg( e.what() ), 10000, QPixmap( ":/icons/error.svg" ) );
        }
      }
      else {
        qWarning() << "playAudio: dictionary not found for audio url" << url;
      }
    }
    else if ( url.scheme() == "gdprg" ) {
      // Program. Run it.
      QString id( url.host() );

      for ( const auto & program : cfg.programs ) {
        if ( program.id == id ) {
          // Found the corresponding program.
          Programs::RunInstance * req = new Programs::RunInstance;

          connect( req, &Programs::RunInstance::finished, req, &QObject::deleteLater );

          QString error;

          // Delete the request if it fails to start
          if ( !req->start( program, url.path().mid( 1 ), GlobalBroadcaster::instance()->translateLineText, error ) ) {
            delete req;

            QMessageBox::critical( this, "GoldenDict", error );
          }

          return;
        }
      }

      // Still here? No such program exists.
      QMessageBox::critical( this, "GoldenDict", tr( "The referenced audio program doesn't exist." ) );
    }
    else if ( url.scheme() == "gdtts" ) {
#ifdef TTS_SUPPORT
      // Text to speech
      QString md5Id = Utils::Url::queryItemValue( url, "engine" );
      QString text( url.path().mid( 1 ) );

      for ( const auto & voiceEngine : cfg.voiceEngines ) {
        QString itemMd5Id =
          QString( QCryptographicHash::hash( voiceEngine.name.toUtf8(), QCryptographicHash::Md5 ).toHex() );

        if ( itemMd5Id == md5Id ) {
          SpeechClient * speechClient = new SpeechClient( voiceEngine, this );
          connect( speechClient, SIGNAL( finished() ), speechClient, SLOT( deleteLater() ) );
          speechClient->tell( text );
          break;
        }
      }
#else
      qDebug() << "gdtts:// is not supported due to missing TTS support";
#endif
    }
  }
}

ResourceToSaveHandler * ArticleView::saveResource( const QUrl & url, const QString & fileName, const QString & rootDir )
{
  ResourceToSaveHandler * handler = new ResourceToSaveHandler( this, fileName, rootDir );
  sptr< Dictionary::DataRequest > req;

  if ( url.scheme() == "bres" || url.scheme() == "gico" || url.scheme() == "gdau" || url.scheme() == "gdvideo" ) {
    // Normal resource download
    QString contentType;
    req = articleNetMgr.getResource( url, contentType );

    if ( req.get() ) {
      handler->addRequest( req );
    }
  }
  else {
    req = std::make_shared< Dictionary::WebMultimediaDownload >( url, articleNetMgr );

    handler->addRequest( req );
  }

  if ( handler->isEmpty() ) // No requests were queued
  {
    emit statusBarMessage( tr( "ERROR: %1" ).arg( tr( "The referenced resource doesn't exist." ) ),
                           10000,
                           QPixmap( ":/icons/error.svg" ) );
  }

  // Check already finished downloads
  handler->downloadFinished();

  return handler;
}

void ArticleView::updateMutedContents()
{
  if ( isWebsiteView ) {
    return;
  }

  QUrl currentUrl = webview->url();

  if ( currentUrl.scheme() != "gdlookup" ) {
    return;
  }

  unsigned group = getGroup( currentUrl );

  if ( !group ) {
    return; // No group in url -- do nothing
  }

  // We simply reload the article. ArticleNetworkAccessManager will use the updated muted settings.
  load( currentUrl );
  webview->setCursor( Qt::WaitCursor );
}

bool ArticleView::canGoBack()
{
  return webview->history()->canGoBack();
}

bool ArticleView::canGoForward()
{
  return webview->history()->canGoForward();
}

void ArticleView::setSelectionBySingleClick( bool set )
{
  webview->setSelectionBySingleClick( set );
}

void ArticleView::setDelayedHighlightText( const QString & text )
{
  delayedHighlightText = text;
}

void ArticleView::syncBackgroundColorWithCfgDarkReader() const
{
// Only works Qt6.6.3+ https://bugreports.qt.io/browse/QTBUG-112013
#if QT_VERSION >= QT_VERSION_CHECK( 6, 6, 3 )
  if ( cfg.preferences.darkReaderMode == Config::Dark::On ) {
    webview->page()->setBackgroundColor( QColor( 39, 40, 40 ) );
  }
  else {
    webview->page()->setBackgroundColor( Qt::white );
  }
#endif

  // Enforce GoldenDict-ng's active color scheme onto the embedded web view so
  // that prefers-color-scheme / color-scheme reflect the application theme
  // instead of the OS-level appearance. This is kept in sync here because
  // syncBackgroundColorWithCfgDarkReader() is invoked on init, on preference
  // changes and (via callers) before theme-triggered reloads.
  webview->updatePreferredColorSchemeScript( isDarkModeEnabled() );
}

QString ArticleView::getCurrentWord()
{
  return currentWord;
}

void ArticleView::setCurrentWord( const QString & word )
{
  currentWord = word;
}

void ArticleView::back()
{
  // Don't allow navigating back to page 0, which is usually the initial
  // empty page
  if ( canGoBack() ) {
    currentActiveDictIds.clear();
    historyMode = true;
    GlobalBroadcaster::instance()->pronounce_engine.reset();
    webview->back();
  }
}

void ArticleView::forward()
{
  currentActiveDictIds.clear();
  historyMode = true;
  GlobalBroadcaster::instance()->pronounce_engine.reset();
  webview->forward();
}

void ArticleView::handleAnkiAction()
{
  // React to the "send *word* to Anki" action.
  // If selected text is empty, use the whole article as the definition.
  if ( webview->selectedText().isEmpty() ) {
    makeAnkiCardFromArticle( getActiveArticleId() );
  }
  else {
    sendToAnki( getWord(), webview->selectedText(), translateLine->text() );
  }
}

void ArticleView::reload()
{
  webview->reload();
}

void ArticleView::applyColorSchemeAndReload()
{
  // Keep the prefers-color-scheme script in sync BEFORE the reload so the new
  // page does not carry a stale light/dark script (see issue #3077, Auto mode).
  syncBackgroundColorWithCfgDarkReader();
  reload();
}

void ArticleView::hasSound( const std::function< void( bool ) > & callback )
{
  callback( !audioLink_.isEmpty() );
}

void ArticleView::playSound()
{
  if ( !audioLink_.isEmpty() ) {
    playAudio( QUrl::fromEncoded( audioLink_.toUtf8() ) );
  }
}

void ArticleView::stopSound()
{
  audioPlayer->stop();
}

void ArticleView::toHtml( const std::function< void( QString & ) > & callback )
{
  webview->page()->toHtml( [ = ]( const QString & content ) {
    QString html = content;
    callback( html );
  } );
}

QWebEnginePage * ArticleView::page()
{
  return webview->page();
}

void ArticleView::setHtml( const QString & content, const QUrl & baseUrl )
{
  webview->page()->setHtml( content, baseUrl );
}

void ArticleView::setContent( const QByteArray & data, const QString & mimeType, const QUrl & baseUrl )
{
  webview->page()->setContent( data, mimeType, baseUrl );
}

QString ArticleView::getTitle()
{
  // Use custom title if it's a website view and custom title is set
  if ( isWebsiteView && !customTitle.isEmpty() ) {
    return customTitle;
  }

  auto title = webview->title();
  if ( title.contains( "://" ) ) {
    return {};
  }
  return webview->title();
}

QString ArticleView::getWord() const
{
  return webview->history()->currentItem().title();
  // return currentWord;
}

void ArticleView::print( QPrinter * printer ) const
{
  QEventLoop loop;
  bool result;
  auto printPreview = [ & ]( bool success ) {
    result = success;
    loop.quit();
  };

  connect( webview, &QWebEngineView::printFinished, &loop, std::move( printPreview ) );
  webview->print( printer );

  loop.exec();
  if ( !result ) {
    qDebug() << "print failed";
  }
}

void ArticleView::contextMenuRequested( const QPoint & pos )
{
  // Is that a link? Is there a selection?
  QWebEnginePage * r = webview->page();
  QMenu menu( this );

  QAction * followLink                = nullptr;
  QAction * followLinkExternal        = nullptr;
  QAction * followLinkWebExternal     = nullptr;
  QAction * openArticleWebExternal    = nullptr;
  QAction * followLinkNewTab          = nullptr;
  QAction * lookupSelection           = nullptr;
  QAction * lookupSelectionGr         = nullptr;
  QAction * lookupSelectionNewTab     = nullptr;
  QAction * lookupSelectionNewTabGr   = nullptr;
  QAction * maxDictionaryRefsAction   = nullptr;
  QAction * addWordToHistoryAction    = nullptr;
  QAction * addHeaderToHistoryAction  = nullptr;
  QAction * sendWordToInputLineAction = nullptr;
  QAction * saveImageAction           = nullptr;
  QAction * openImageAction           = nullptr;
  QAction * saveSoundAction           = nullptr;
  QAction * copySoundAction           = nullptr;
  QAction * saveBookmark              = nullptr;

  QWebEngineContextMenuRequest * menuData = webview->lastContextMenuRequest();
  QUrl targetUrl( menuData->linkUrl() );
  Contexts contexts;

  tryMangleWebsiteClickedUrl( targetUrl, contexts );

  // Returns the web page URL of the given word when the dictionary providing
  // the current article has one (e.g. MediaWiki-based wikis). Local
  // dictionaries have no web page and return an empty URL.
  const auto articleWebUrl = [ this ]( const QString & word ) -> QUrl {
    if ( word.isEmpty() ) {
      return {};
    }

    const QString dictId = getActiveArticleId();
    if ( dictId.isEmpty() ) {
      return {};
    }

    auto dict = dictionaryGroup->getDictionaryById( dictId.toUtf8().data() );
    if ( !dict ) {
      return {};
    }

    return QUrl( dict->getArticleWebUrl( word.toStdU32String() ) );
  };

  if ( !targetUrl.isEmpty() ) {
    if ( !Utils::isExternalLink( targetUrl ) ) {
      followLink = new QAction( tr( "Op&en Link" ), &menu );
      menu.addAction( followLink );

      if ( !popupView && !isAudioLink( targetUrl ) ) {
        followLinkNewTab = new QAction( QIcon( ":/icons/addtab.svg" ), tr( "Open Link in New &Tab" ), &menu );
        menu.addAction( followLinkNewTab );
      }

      // Wiki links are rewritten to the internal gdwiki scheme so that they can
      // be followed inside GoldenDict. Such a link keeps the id of the
      // dictionary which produced it, which is enough to reconstruct its page.
      const auto [ validScheme, linkedWord ] = Utils::Url::getQueryWord( targetUrl );
      QUrl webUrl;
      if ( validScheme ) {
        if ( targetUrl.scheme() == "gdwiki" ) {
          if ( auto dict = dictionaryGroup->getDictionaryById( targetUrl.host().toStdString() ) ) {
            webUrl = QUrl( dict->getArticleWebUrl( linkedWord.toStdU32String() ) );
          }
        }
        if ( webUrl.isEmpty() ) {
          webUrl = articleWebUrl( linkedWord );
        }
        if ( !webUrl.isEmpty() && targetUrl.hasFragment() ) {
          webUrl.setFragment( targetUrl.fragment( QUrl::FullyDecoded ), QUrl::DecodedMode );
        }
      }

      if ( !webUrl.isEmpty() ) {
        followLinkWebExternal = new QAction( tr( "Open Link in &External Browser" ), &menu );
        followLinkWebExternal->setData( webUrl );
        menu.addAction( followLinkWebExternal );
      }
    }

    if ( Utils::isExternalLink( targetUrl ) ) {
      followLinkExternal = new QAction( tr( "Open Link in &External Browser" ), &menu );
      menu.addAction( followLinkExternal );
      menu.addAction( webview->pageAction( QWebEnginePage::CopyLinkToClipboard ) );
    }
  }
  else {
    // Right-clicking on the article text (not on a link): offer opening the
    // page of the current article in the external browser.
    const auto [ validScheme, shownWord ] = Utils::Url::getQueryWord( webview->url() );
    const QUrl webUrl                     = validScheme ? articleWebUrl( shownWord ) : QUrl();
    if ( !webUrl.isEmpty() ) {
      openArticleWebExternal = new QAction( tr( "Open Article in External &Browser" ), &menu );
      openArticleWebExternal->setData( webUrl );
      menu.addAction( openArticleWebExternal );
    }
  }

  QUrl imageUrl;

  if ( !popupView && menuData->mediaType() == QWebEngineContextMenuRequest::MediaType::MediaTypeImage ) {
    imageUrl = menuData->mediaUrl();
    if ( !imageUrl.isEmpty() ) {
      menu.addAction( webview->pageAction( QWebEnginePage::CopyImageToClipboard ) );
      saveImageAction = new QAction( tr( "Save &image..." ), &menu );
      menu.addAction( saveImageAction );

      openImageAction = new QAction( tr( "Open image in system viewer..." ), &menu );
      menu.addAction( openImageAction );
    }
  }

  if ( !popupView && isAudioLink( targetUrl ) ) {
    saveSoundAction = new QAction( tr( "Save s&ound..." ), &menu );
    menu.addAction( saveSoundAction );

    copySoundAction = new QAction( tr( "&Copy sound to clipboard" ), &menu );
    menu.addAction( copySoundAction );
  }

  const QString selectedText = webview->selectedText();
  QString text               = Utils::trimNonChar( selectedText );

  if ( text.size() && text.size() < 60 ) {
    // We don't prompt for selections larger or equal to 60 chars, since
    // it ruins the menu and it's hardly a single word anyway.

    lookupSelection = new QAction( tr( "&Look up \"%1\"" ).arg( text ), &menu );
    menu.addAction( lookupSelection );

    if ( !popupView ) {
      lookupSelectionNewTab =
        new QAction( QIcon( ":/icons/addtab.svg" ), tr( "Look up \"%1\" in &New Tab" ).arg( text ), &menu );
      menu.addAction( lookupSelectionNewTab );

      sendWordToInputLineAction = new QAction( tr( "Send \"%1\" to input line" ).arg( text ), &menu );
      menu.addAction( sendWordToInputLineAction );
    }

    addWordToHistoryAction = new QAction( tr( "&Add \"%1\" to history" ).arg( text ), &menu );
    menu.addAction( addWordToHistoryAction );

    const Instances::Group * altGroup =
      ( currentGroupId != getGroup( webview->url() ) ) ? dictionaryGroup->getGroupById( currentGroupId ) : nullptr;

    if ( altGroup ) {
      QIcon icon = altGroup->icon.size() ? QIcon( ":/flags/" + altGroup->icon ) : QIcon();

      lookupSelectionGr = new QAction( icon, tr( "Look up \"%1\" in %2" ).arg( text ).arg( altGroup->name ), &menu );
      menu.addAction( lookupSelectionGr );

      if ( !popupView ) {
        lookupSelectionNewTabGr =
          new QAction( QIcon( ":/icons/addtab.svg" ),
                       tr( "Look up \"%1\" in %2 in &New Tab" ).arg( text ).arg( altGroup->name ),
                       &menu );
        menu.addAction( lookupSelectionNewTabGr );
      }
    }
  }

  if ( text.size() ) {
    // avoid too long in the menu ,use left 30 characters.
    saveBookmark = new QAction( tr( "Save &Bookmark \"%1...\"" ).arg( text.left( 30 ) ), &menu );
    menu.addAction( saveBookmark );
  }

  // Add Anki menu (if enabled)
  // If there is no selected text, it will extract text from the current article.
  if ( cfg.preferences.ankiConnectServer.enabled ) {
    menu.addAction( &sendToAnkiAction );
    sendToAnkiAction.setText( webview->selectedText().isEmpty() ? tr( "&Send Current Article to Anki" ) :
                                                                  tr( "&Send selected text to Anki" ) );
  }

  if ( text.isEmpty() && !cfg.preferences.storeHistory ) {
    QString txt = webview->title();
    if ( txt.size() > 60 ) {
      txt = txt.left( 60 ) + "...";
    }

    addHeaderToHistoryAction = new QAction( tr( R"(&Add "%1" to history)" ).arg( txt ), &menu );
    menu.addAction( addHeaderToHistoryAction );
  }

  if ( selectedText.size() ) {
    menu.addAction( webview->pageAction( QWebEnginePage::Copy ) );
    menu.addAction( &copyAsTextAction );
  }
  else {
    menu.addAction( &selectCurrentArticleAction );
    menu.addAction( webview->pageAction( QWebEnginePage::SelectAll ) );
  }

  map< QAction *, QString > tableOfContents;

  // Add table of contents
  QStringList ids = getArticlesList();

  if ( !menu.isEmpty() && !ids.empty() ) {
    menu.addSeparator();
  }

  unsigned refsAdded            = 0;
  bool maxDictionaryRefsReached = false;

  if ( cfg.preferences.maxDictionaryRefsInContextMenu > 0 ) {
    for ( QStringList::const_iterator i = ids.constBegin(); i != ids.constEnd(); ++i, ++refsAdded ) {
      // Find this dictionary

      auto dictionary = dictionaryGroup->getDictionaryById( i->toUtf8().data() );
      if ( dictionary ) {
        QAction * action = nullptr;
        if ( refsAdded == cfg.preferences.maxDictionaryRefsInContextMenu ) {
          // Enough! Or the menu would become too large.
          maxDictionaryRefsAction  = new QAction( ".........", &menu );
          action                   = maxDictionaryRefsAction;
          maxDictionaryRefsReached = true;
        }
        else {
          action = new QAction( dictionary->getIcon(), QString::fromUtf8( dictionary->getName().c_str() ), &menu );
          // Force icons in menu on all platforms,
          // since without them it will be much harder
          // to find things.
          action->setIconVisibleInMenu( true );
        }
        menu.addAction( action );

        tableOfContents[ action ] = *i;
      }

      if ( maxDictionaryRefsReached ) {
        break;
      }
    }
  }

  menu.addSeparator();
  if ( !popupView || cfg.pinPopupWindow ) {
    menu.addAction( &inspectAction );
  }

  if ( !menu.isEmpty() ) {
    connect( this, &ArticleView::closePopupMenu, &menu, &QWidget::close );
    QAction * result = menu.exec( webview->mapToGlobal( pos ) );

    if ( !result ) {
      return;
    }

    if ( result == followLink ) {
      openLink( targetUrl, webview->url(), getCurrentArticle(), contexts );
    }
    else if ( result == followLinkExternal ) {
      QDesktopServices::openUrl( targetUrl );
    }
    else if ( result == followLinkWebExternal || result == openArticleWebExternal ) {
      QDesktopServices::openUrl( result->data().toUrl() );
    }
    else if ( result == lookupSelection ) {
      showDefinition( text, getGroup( webview->url() ), getCurrentArticle() );
    }
    else if ( result == saveBookmark ) {
      emit saveBookmarkSignal( text.left( 60 ) );
    }
    else if ( result == &sendToAnkiAction ) {
      // This action is handled by a slot.
      return;
    }
    else if ( result == lookupSelectionGr && currentGroupId ) {
      showDefinition( selectedText, currentGroupId, QString() );
    }
    else if ( result == addWordToHistoryAction ) {
      emit forceAddWordToHistory( selectedText );
    }
    else if ( result == addHeaderToHistoryAction ) {
      emit forceAddWordToHistory( webview->title() );
    }
    else if ( result == sendWordToInputLineAction ) {
      emit sendWordToInputLine( selectedText );
    }
    else if ( !popupView && result == followLinkNewTab ) {
      emit openLinkInNewTab( targetUrl, webview->url(), getCurrentArticle(), contexts );
    }
    else if ( !popupView && result == lookupSelectionNewTab ) {
      emit showDefinitionInNewTab( selectedText, getGroup( webview->url() ), getCurrentArticle(), Contexts() );
    }
    else if ( !popupView && result == lookupSelectionNewTabGr && currentGroupId ) {
      emit showDefinitionInNewTab( selectedText, currentGroupId, QString(), Contexts() );
    }
    else if ( result == copySoundAction ) {
      QUrl url = ( result == saveImageAction ) ? imageUrl : targetUrl;

      // Copy sound to clipboard
      copyResourceToClipboard( url );
    }
    else if ( result == saveImageAction || result == saveSoundAction ) {
      QUrl url = ( result == saveImageAction ) ? imageUrl : targetUrl;
      QString savePath;
      QString fileName;

      if ( cfg.resourceSavePath.isEmpty() ) {
        savePath = QDir::homePath();
      }
      else {
        savePath = QDir::fromNativeSeparators( cfg.resourceSavePath );
        if ( !QDir( savePath ).exists() ) {
          savePath = QDir::homePath();
        }
      }

      QString name = Utils::Url::path( url ).section( '/', -1 );

      if ( result == saveSoundAction ) {
        // Audio data
        //        if ( name.indexOf( '.' ) < 0 )
        //          name += ".wav";

        fileName = savePath + "/" + name;
        fileName = QFileDialog::getSaveFileName(
          parentWidget(),
          tr( "Save sound" ),
          fileName,
          tr(
            "Sound files (*.wav *.opus *.ogg *.oga *.mp3 *.mp4 *.aac *.flac *.mid *.wv *.ape *.spx);;All files (*.*)" ) );
      }
      else {
        // Image data

        // Check for babylon image name
        if ( name[ 0 ] == '\x1E' ) {
          name.remove( 0, 1 );
        }
        if ( name.length() && name[ name.length() - 1 ] == '\x1F' ) {
          name.chop( 1 );
        }

        fileName = savePath + "/" + name;
        fileName = QFileDialog::getSaveFileName( parentWidget(),
                                                 tr( "Save image" ),
                                                 fileName,
                                                 tr( "Image files (*.bmp *.jpg *.png *.tif);;All files (*.*)" ) );
      }

      if ( !fileName.isEmpty() ) {
        QFileInfo fileInfo( fileName );
        emit storeResourceSavePath( QDir::toNativeSeparators( fileInfo.absoluteDir().absolutePath() ) );
        saveResource( url, fileName );
      }
    }
    else if ( result == openImageAction ) {
      QUrl url = imageUrl;
      QString fileName;


      QString name = Utils::Url::path( url ).section( '/', -1 );
      // The name is an attacker-controlled dictionary key; strip path
      // separators and drive/ADS markers so the temp file can't traverse.
      name.remove( QRegularExpression( R"([\\:])" ) );
      // Image data

      // Check for babylon image name
      if ( name[ 0 ] == '\x1E' ) {
        name.remove( 0, 1 );
      }
      if ( name.length() && name[ name.length() - 1 ] == '\x1F' ) {
        name.chop( 1 );
      }

      fileName = QDir::temp().filePath( QString::number( QRandomGenerator::global()->generate() ) + name );

      if ( !fileName.isEmpty() ) {
        QFileInfo fileInfo( fileName );
        auto handler = saveResource( url, fileName );

        if ( !handler->isEmpty() ) {
          connect( handler, &ResourceToSaveHandler::done, this, [ fileName ]() {
            if ( QFileInfo::exists( fileName ) ) {
              QDesktopServices::openUrl( QUrl::fromLocalFile( fileName ) );
            }
          } );
        }
        else if ( QFileInfo::exists( fileName ) ) {
          QDesktopServices::openUrl( QUrl::fromLocalFile( fileName ) );
        }
      }
    }
    else {
      if ( !popupView && result == maxDictionaryRefsAction ) {
        emit showDictsPane();
      }

      // Match against table of contents
      QString id = tableOfContents[ result ];

      if ( id.size() ) {
        setCurrentArticle( scrollToFromDictionaryId( id ), true );
      }
    }
  }

  qDebug() << "title = " << r->title();
}

void ArticleView::resourceDownloadFinished( const sptr< Dictionary::DataRequest > & req,
                                            const QUrl & resourceDownloadUrl )
{
  if ( !req->isFinished() ) {
    return;
  }
  if ( req->dataSize() >= 0 ) {
    const vector< char > & data = req->getFullData();

    if ( resourceDownloadUrl.scheme() == "gdau" || Utils::Url::isWebAudioUrl( resourceDownloadUrl ) ) {
      // Audio data
      lastAudioData = QByteArray( data.data(), data.size() );
      lastAudioUrl  = resourceDownloadUrl.toString();

      audioPlayer->stop();
      connect( audioPlayer.data(),
               &AudioPlayerInterface::error,
               this,
               &ArticleView::audioPlayerError,
               Qt::UniqueConnection );
      QString errorMessage = audioPlayer->play( data.data(), data.size() );
      if ( !errorMessage.isEmpty() ) {
        QMessageBox::critical( this, "GoldenDict", tr( "Failed to play sound file: %1" ).arg( errorMessage ) );
      }
    }
    else {
      QString fileName;

      QTemporaryFile tmp( QDir::temp().filePath( "XXXXXX-" + resourceDownloadUrl.path().section( '/', -1 ) ), this );

      if ( !tmp.open() || (size_t)tmp.write( &data.front(), data.size() ) != data.size() ) {
        QMessageBox::critical( this, "GoldenDict", tr( "Failed to create temporary file." ) );
        return;
      }

      tmp.setAutoRemove( false );

      desktopOpenedTempFiles.insert( fileName = tmp.fileName() );

      if ( !QDesktopServices::openUrl( QUrl::fromLocalFile( fileName ) ) ) {
        QMessageBox::critical( this,
                               "GoldenDict",
                               tr( "Failed to auto-open resource file, try opening manually: %1." ).arg( fileName ) );
      }
    }
    return;
  }
}


void ArticleView::audioDownloadFinished( const sptr< Dictionary::DataRequest > & req )
{
  if ( req->dataSize() >= 0 ) {
    // Ok, got one finished, all others are irrelevant now
    qDebug() << "audio download finished. Playing...";
    const vector< char > & data = req->getFullData();
    lastAudioData               = QByteArray( data.data(), data.size() );
    lastAudioUrl                = "internal";

    // Audio data
    audioPlayer->stop();
    connect( audioPlayer.data(),
             &AudioPlayerInterface::error,
             this,
             &ArticleView::audioPlayerError,
             Qt::UniqueConnection );
    QString errorMessage = audioPlayer->play( data.data(), data.size() );
    if ( !errorMessage.isEmpty() ) {
      QMessageBox::critical( this, "GoldenDict", tr( "Failed to play sound file: %1" ).arg( errorMessage ) );
    }
  }
  else {
    qWarning() << "audio download finished with no data:" << req->getErrorString();
    emit statusBarMessage( tr( "ERROR: Audio download failed: %1" ).arg( req->getErrorString() ),
                           10000,
                           QPixmap( ":/icons/error.svg" ) );
  }
}

void ArticleView::audioPlayerError( const QString & message )
{
  emit statusBarMessage( tr( "WARNING: Audio Player: %1" ).arg( message ), 10000, QPixmap( ":/icons/error.svg" ) );
}

void ArticleView::pasteTriggered()
{
  QString word = cfg.preferences.sanitizeInputPhrase( QApplication::clipboard()->text() );

  if ( !word.isEmpty() ) {
    unsigned groupId = getGroup( webview->url() ); // Try to get group from the current article URL

    // If the group couldn't be determined from the URL (e.g., on internal or external pages),
    // fall back to the currently selected group in the UI.
    if ( groupId == GroupId::NoGroupId ) {
      groupId = currentGroupId;
    }
    showDefinition( word, groupId, getCurrentArticle() );
  }
}

unsigned ArticleView::getCurrentGroup()
{
  return currentGroupId;
}

void ArticleView::moveOneArticleUp()
{
  QString current = getCurrentArticle();

  if ( current.size() ) {
    QStringList lst = getArticlesList();

    int idx = lst.indexOf( dictionaryIdFromScrollTo( current ) );

    if ( idx != -1 ) {
      --idx;

      if ( idx < 0 ) {
        idx = lst.size() - 1;
      }

      setCurrentArticle( scrollToFromDictionaryId( lst[ idx ] ), true );
    }
  }
}

void ArticleView::moveOneArticleDown()
{
  QString currentDictId = getActiveArticleId();
  QStringList lst       = getArticlesList();
  // if current article is empty .use the first as default.
  if ( currentDictId.isEmpty() && !lst.isEmpty() ) {
    currentDictId = lst[ 0 ];
  }

  int idx = lst.indexOf( currentDictId );

  if ( idx != -1 ) {
    idx = ( idx + 1 ) % lst.size();

    setCurrentArticle( scrollToFromDictionaryId( lst[ idx ] ), true );
  }
}

void ArticleView::openSearch()
{
  if ( !isVisible() ) {
    return;
  }

  if ( ftsSearchPanel->isVisible() ) {
    closeSearch();
  }

  if ( !searchPanel->isVisible() ) {
    searchPanel->show();
    searchPanel->lineEdit->setText( getTitle() );
  }

  searchPanel->lineEdit->setFocus();
  searchPanel->lineEdit->selectAll();

  // Clear any current selection
  if ( webview->hasSelection() ) {
    webview->findText( "" );
  }

  Utils::Widget::setNoResultColor( searchPanel->lineEdit, false );
}

void ArticleView::on_searchPrevious_clicked()
{
  if ( searchPanel->isVisible() ) {
    performFindOperation( true );
  }
}

void ArticleView::on_searchNext_clicked()
{
  if ( searchPanel->isVisible() ) {
    performFindOperation( false );
  }
}

void ArticleView::on_searchText_textEdited()
{
  performFindOperation( false );
}

void ArticleView::on_searchText_returnPressed()
{
  on_searchNext_clicked();
}

void ArticleView::on_searchCloseButton_clicked()
{
  closeSearch();
}

void ArticleView::on_searchCaseSensitive_clicked( bool checked )
{
  //clear the previous findText results.
  //when the results is empty, the highlight has not been removed.more likely a qt bug.
  webview->findText( "" );
  performFindOperation( false );
}

//the id start with "gdform-"
void ArticleView::onJsActiveArticleChanged( const QString & id )
{
  // Skip dictionary article change handling for website views and any other
  // untrusted documents the bridge is not supposed to be reachable from.
  if ( isWebsiteView || !isBridgeTrusted() ) {
    return;
  }

  if ( !isScrollTo( id ) ) {
    return; // Incorrect id
  }

  QString dictId = dictionaryIdFromScrollTo( id );
  setActiveArticleId( dictId );
  emit activeArticleChanged( this, dictId );
}

void ArticleView::doubleClicked( QPoint pos )
{
  GlobalBroadcaster::instance()->is_popup.store( popupView );
  // We might want to initiate translation of the selected word
  audioPlayer->stop();
  if ( cfg.preferences.doubleClickTranslates ) {
    QString selectedText = webview->selectedText();

    // ignore empty word;
    if ( selectedText.isEmpty() ) {
      return;
    }

    emit sendWordToInputLine( selectedText );

    if ( popupView ) {
      return;
    }

    // Do some checks to make sure there's a sensible selection indeed
    if ( Folding::applyWhitespaceOnly( selectedText.toStdU32String() ).size() && selectedText.size() < 60 ) {
      // Send signal to MainWindow to handle translation
      emit translateSelectedText( selectedText, webview->url(), getCurrentArticle() );
    }
  }
}

void ArticleView::searchSelectedText( bool inNewTab )
{
  const QString text = Utils::trimNonChar( webview->selectedText() );
  // Same sanity check as the context menu and the double-click lookup: a large
  // selection is never meant to be a single headword.
  if ( text.isEmpty() || text.size() >= 60 ) {
    return;
  }

  if ( popupView ) {
    // A scan popup has no tabs. Its sendWordToInputLine() is connected to
    // ScanPopup::translateWord(), so emitting it alone performs the lookup.
    emit sendWordToInputLine( text );
    return;
  }

  // Keep the search line in sync with what is being looked up.
  emit sendWordToInputLine( text );

  unsigned group = getGroup( webview->url() );
  if ( group == GroupId::NoGroupId ) {
    group = currentGroupId;
  }

  if ( inNewTab ) {
    emit showDefinitionInNewTab( text, group, getCurrentArticle(), Contexts() );
  }
  else {
    showDefinition( text, group, getCurrentArticle() );
  }
}


void ArticleView::performFindOperation( bool backwards )
{
  QString text = searchPanel->lineEdit->text();

  QWebEnginePage::FindFlags f( 0 );

  if ( searchPanel->caseSensitive->isChecked() ) {
    f |= QWebEnginePage::FindCaseSensitively;
  }

  if ( backwards ) {
    f |= QWebEnginePage::FindBackward;
  }

  findText( text, f, [ text, this ]( bool match ) {
    bool nomatch = !text.isEmpty() && !match;
    Utils::Widget::setNoResultColor( searchPanel->lineEdit, nomatch );
  } );
}

void ArticleView::findText( QString & text,
                            const QWebEnginePage::FindFlags & f,
                            const std::function< void( bool match ) > & callback )
{
  webview->findText( text, f, [ callback ]( const QWebEngineFindTextResult & result ) {
    auto r = result.numberOfMatches() > 0;
    if ( callback ) {
      callback( r );
    }
  } );
}

bool ArticleView::closeSearch()
{
  webview->findText( "" );
  if ( searchPanel->isVisible() ) {
    searchPanel->hide();
    webview->setFocus();

    return true;
  }
  if ( ftsSearchPanel->isVisible() ) {
    firstAvailableText.clear();
    uniqueMatches.clear();

    ftsSearchPanel->hide();
    webview->setFocus();

    webview->findText( "" );
    return true;
  }
  return false;
}

bool ArticleView::isSearchOpened()
{
  return searchPanel->isVisible();
}

void ArticleView::copyAsText()
{
  QString text = webview->selectedText();
  if ( !text.isEmpty() ) {
    QApplication::clipboard()->setText( text );
  }
}

void ArticleView::copyResourceToClipboard( const QUrl & url )
{
  // Download resource and copy to clipboard
  QString contentType;
  auto req = articleNetMgr.getResource( url, contentType );
  if ( req ) {
    connect( req.get(), &Dictionary::DataRequest::finished, this, [ req, this, url ]() {
      if ( req->dataSize() < 0 ) {
        emit statusBarMessage( tr( "Failed to copy sound" ) );
        return;
      }

      // Get MIME type and extension using utility function
      QString path = url.path();
      QString extension;
      QString mimeType = Utils::getAudioMimeType( path, extension );

      // Get the audio data directly from the request
      const auto & data = req->getFullData();

      // Create temporary file with proper extension to ensure compatibility with applications
      QTemporaryFile tempFile;
      tempFile.setFileTemplate( QDir::tempPath() + "/audio_XXXXXX" + extension );
      tempFile.setAutoRemove( false ); // We'll handle removal manually

      if ( tempFile.open() ) {
        QString tempFileName = tempFile.fileName();
        qint64 bytesWritten  = tempFile.write( data.data(), data.size() );
        tempFile.close();

        if ( bytesWritten != static_cast< qint64 >( data.size() ) ) {
          emit statusBarMessage( tr( "Failed to write complete audio data" ) );
          QFile::remove( tempFileName );
          return;
        }

        // Create MIME data with both file URL and raw data
        auto * mimeData = new QMimeData;
        QByteArray audioData( data.data(), data.size() );

        // Add file URL - essential for many applications
        QList< QUrl > urls;
        urls << QUrl::fromLocalFile( tempFileName );
        mimeData->setUrls( urls );

        // Add raw audio data with correct MIME type
        mimeData->setData( mimeType, audioData );

        // Add generic audio MIME type
        mimeData->setData( "audio/*", audioData );

        // For MP3 files, add additional common MIME types
        if ( extension == ".mp3" ) {
          mimeData->setData( "audio/x-mpeg", audioData );
        }

        // Set clipboard with MIME data
        QApplication::clipboard()->setMimeData( mimeData );

        // Add the temporary file to our collection for cleanup on exit
        audioTempFiles.insert( tempFileName );

        emit statusBarMessage( tr( "Sound copied to clipboard" ), 2000 );
      }
    } );
  }
  else {
    emit statusBarMessage( tr( "Failed to download sound" ) );
  }
}

void ArticleView::highlightFTSResults()
{
  closeSearch();
  // Clear any current selection
  webview->findText( "" );
  QString regString = Utils::Url::queryItemValue( webview->url(), "regexp" );
  if ( regString.isEmpty() ) {
    return;
  }

  QStringList highlightKeywords = RX::Ftx::processSearchStringForHighlight( regString );

  if ( highlightKeywords.isEmpty() ) {
    return;
  }

  QString accuracy = "exactly";
  for ( const QString & keyword : highlightKeywords ) {
    for ( const QChar & ch : keyword ) {
      auto script = ch.script();
      if ( script == QChar::Script_Han || script == QChar::Script_Hiragana || script == QChar::Script_Katakana
           || script == QChar::Script_Hangul || script == QChar::Script_Thai || script == QChar::Script_Lao
           || script == QChar::Script_Khmer || script == QChar::Script_Myanmar ) {
        accuracy = "partially";
        break;
      }
    }
    if ( accuracy == "partially" ) {
      break;
    }
  }

  QString jsonKeywords = RX::Ftx::serializeKeywordsToJson( highlightKeywords );

  QString script = QString::fromUtf8( R"JS(
    var context = document.querySelector("body");
    var instance = new Mark(context);
    instance.unmark();
    instance.mark(%1, {
      "accuracy": "%2",
      "separateWordSearch": false,
      "acrossElements": true,
      "caseSensitive": false
    });
  )JS" )
                     .arg( jsonKeywords, accuracy );

  webview->page()->runJavaScript( script );

  firstAvailableText = highlightKeywords.first();

  ftsSearchPanel->show();
  performFtsFindOperation( true );
}

void ArticleView::setActiveDictIds( const ActiveDictIds & ad )
{
  auto groupId = ad.groupId;
  if ( groupId == 0 ) {
    groupId = GroupId::AllGroupId;
  }
  if ( ( ad.word == currentWord && groupId == getCurrentGroup() ) || historyMode ) {
    // ignore all other signals.
    qDebug() << "receive dicts, current word:" << currentWord << ad.word << ":" << ad.dictIds;
    currentActiveDictIds << ad.dictIds;
    currentActiveDictIds.removeDuplicates();
    emit updateFoundInDictsList();
  }
}

void ArticleView::dictionaryClear( const ActiveDictIds & ad )
{
  auto groupId = ad.groupId;
  if ( groupId == 0 ) {
    groupId = GroupId::AllGroupId;
  }
  // ignore all other signals.
  if ( ad.word == currentWord && groupId == getCurrentGroup() ) {
    qDebug() << "clear current dictionaries:" << currentWord;
    currentActiveDictIds.clear();
  }
}

void ArticleView::performFtsFindOperation( bool backwards )
{
  if ( !ftsSearchPanel->isVisible() ) {
    return;
  }

  if ( firstAvailableText.isEmpty() ) {
    ftsSearchPanel->statusLabel->setText( searchStatusMessageNoMatches() );
    ftsSearchPanel->next->setEnabled( false );
    ftsSearchPanel->previous->setEnabled( false );
    return;
  }

  QWebEnginePage::FindFlags flags( 0 );

  if ( backwards ) {
    webview->findText( firstAvailableText,
                       flags | QWebEnginePage::FindBackward,
                       [ this ]( const QWebEngineFindTextResult & result ) {
                         if ( result.numberOfMatches() == 0 ) {
                           return;
                         }
                         ftsSearchPanel->previous->setEnabled( true );
                         if ( !ftsSearchPanel->next->isEnabled() ) {
                           ftsSearchPanel->next->setEnabled( true );
                         }

                         ftsSearchPanel->statusLabel->setText(
                           searchStatusMessage( result.activeMatch(), result.numberOfMatches() ) );
                       } );
  }
  else {
    webview->findText( firstAvailableText, flags, [ this ]( const QWebEngineFindTextResult & result ) {
      if ( result.numberOfMatches() == 0 ) {
        return;
      }
      ftsSearchPanel->next->setEnabled( true );
      if ( !ftsSearchPanel->previous->isEnabled() ) {
        ftsSearchPanel->previous->setEnabled( true );
      }

      ftsSearchPanel->statusLabel->setText( searchStatusMessage( result.activeMatch(), result.numberOfMatches() ) );
    } );
  }
}

void ArticleView::on_ftsSearchPrevious_clicked()
{
  performFtsFindOperation( true );
}

void ArticleView::on_ftsSearchNext_clicked()
{
  performFtsFindOperation( false );
}
void ArticleView::clearContent()
{
  auto html = articleNetMgr.getHtml( ResourceType::BLANK );

  webview->setHtml( QString::fromStdString( html ) );
}

void ArticleView::setWebsiteHost( const QString & host )
{
  websiteHost = host;
}

void ArticleView::setCustomTitle( const QString & customTitle )
{
  this->customTitle = customTitle;
  // Trigger title update if page has already been loaded
  if ( webview->url().isValid() ) {
    emit titleChanged( this, getTitle() );
  }
}

void ArticleView::load( QString url, const QString & customTitle )
{
  // Save custom title if provided
  this->customTitle = customTitle;

  QUrl qurl( url );
  // Auto-detect if this is a website URL
  if ( qurl.scheme() == "http" || qurl.scheme() == "https" ) {
    isWebsiteView = true;
    setWebsiteHost( qurl.host() );
  }
  webview->load( qurl );
}


// Destination paths are derived from attacker-controlled dictionary resource
// names. Never write through a path that still contains traversal segments,
// and when a save root is known, require the destination to stay inside it.
static bool isAllowedDestination( const QString & fileName, const QString & rootDir )
{
  const QString absolutePath = QFileInfo( fileName ).absoluteFilePath();

  // Split on both separators: backslash traversal matters on Windows even
  // though the path formally uses '/'.
  const QStringList segments = absolutePath.split( QRegularExpression( R"([\\/])" ), Qt::SkipEmptyParts );
  for ( const QString & segment : segments ) {
    if ( segment == QLatin1String( ".." ) ) {
      return false;
    }
  }

  if ( !rootDir.isEmpty() ) {
    const QString root = QDir::cleanPath( rootDir );
    if ( !QDir::cleanPath( absolutePath ).startsWith( root + '/' ) ) {
      return false;
    }
  }
  return true;
}

ResourceToSaveHandler::ResourceToSaveHandler( ArticleView * view, QString fileName, QString rootDir_ ):
  QObject( view ),
  fileName( std::move( fileName ) ),
  rootDir( std::move( rootDir_ ) ),
  alreadyDone( false )
{
  connect( this, &ResourceToSaveHandler::statusBarMessage, view, &ArticleView::statusBarMessage );
}

void ResourceToSaveHandler::addRequest( const sptr< Dictionary::DataRequest > & req )
{
  if ( !alreadyDone ) {
    downloadRequests.push_back( req );

    connect( req.get(), &Dictionary::Request::finished, this, &ResourceToSaveHandler::downloadFinished );
  }
}

void ResourceToSaveHandler::downloadFinished()
{
  if ( downloadRequests.empty() ) {
    return; // Stray signal
  }

  // Find any finished resources
  for ( auto i = downloadRequests.begin(); i != downloadRequests.end(); ) {
    if ( ( *i )->isFinished() ) {
      if ( ( *i )->dataSize() >= 0 && !alreadyDone ) {
        QByteArray resourceData;
        const vector< char > & data = ( *i )->getFullData();
        resourceData                = QByteArray( data.data(), data.size() );

        // Write data to file

        if ( !fileName.isEmpty() && !isAllowedDestination( fileName, rootDir ) ) {
          emit statusBarMessage( tr( "ERROR: %1" ).arg( tr( "Resource saving error: " ) + tr( "the resource would be saved outside of the destination folder." ) ),
                                 10000,
                                 QPixmap( ":/icons/error.svg" ) );
        }
        else if ( !fileName.isEmpty() ) {
          const QFileInfo fileInfo( fileName );
          QDir().mkpath( fileInfo.absoluteDir().absolutePath() );

          QFile file( fileName );
          if ( file.open( QFile::WriteOnly ) ) {
            file.write( resourceData.data(), resourceData.size() );
            file.close();
          }

          if ( file.error() ) {
            emit statusBarMessage( tr( "ERROR: %1" ).arg( tr( "Resource saving error: " ) + file.errorString() ),
                                   10000,
                                   QPixmap( ":/icons/error.svg" ) );
          }
        }
        alreadyDone = true;

        // Clear other requests

        downloadRequests.clear();
        break;
      }
      else {
        // This one had no data. Erase it.
        downloadRequests.erase( i++ );
      }
    }
    else { // Unfinished, wait.
      break;
    }
  }

  if ( downloadRequests.empty() ) {
    if ( !alreadyDone ) {
      emit statusBarMessage( tr( "WARNING: %1" ).arg( tr( "The referenced resource failed to download." ) ),
                             10000,
                             QPixmap( ":/icons/error.svg" ) );
    }
    emit done();
    deleteLater();
  }
}

ArticleViewAgent::ArticleViewAgent( ArticleView * articleView ):
  QObject( articleView ),
  articleView( articleView )
{
}

void ArticleViewAgent::onJsActiveArticleChanged( const QString & id )
{
  articleView->onJsActiveArticleChanged( id );
}

void ArticleViewAgent::collapseInHtml( const QString & dictId, bool on ) const
{
  if ( !articleView->isBridgeTrusted() ) {
    return;
  }
  if ( GlobalBroadcaster::instance()->getPreference()->sessionCollapse ) {
    if ( on ) {
      GlobalBroadcaster::instance()->collapsedDicts.insert( dictId );
    }
    else {
      GlobalBroadcaster::instance()->collapsedDicts.remove( dictId );
    }
  }
}
