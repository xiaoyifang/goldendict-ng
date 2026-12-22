#include "keyboardstate.hh"
#include "language.hh"
#include "preferences.hh"
#include "help.hh"
#include "globalbroadcaster.hh"
#include <QDir>
#include <QFontDatabase>
#include <QMessageBox>
#include <QThread>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebEngineScript>
#include <QWebEngineScriptCollection>
#include <QWebEngineSettings>
#include <QWebEngineView>
#include <QStyleFactory>

Preferences::Preferences( QWidget * parent, Config::Class & cfg_ ):
  QDialog( parent ),
  cfg( cfg_ ),
  helpAction( this )
{
  const Config::Preferences & p = cfg_.preferences;
  ui.setupUi( this );

  connect( ui.enableScanPopupModifiers,
           &QAbstractButton::toggled,
           this,
           &Preferences::enableScanPopupModifiersToggled );

  connect( ui.showScanFlag, &QAbstractButton::toggled, this, &Preferences::showScanFlagToggled );

  helpAction.setShortcut( QKeySequence( "F1" ) );
  helpAction.setShortcutContext( Qt::WidgetWithChildrenShortcut );

  connect( &helpAction, &QAction::triggered, this, [ this ]() {
    const auto * currentTab = ui.tabWidget->currentWidget();
    if ( ui.tab_popup == currentTab ) {
      Help::openHelpWebpage( Help::section::ui_popup );
    }
    else if ( ui.tab_FTS == currentTab ) {
      Help::openHelpWebpage( Help::section::ui_fulltextserch );
    }
    else {
      Help::openHelpWebpage();
    }
  } );
  connect( ui.buttonBox, &QDialogButtonBox::helpRequested, &helpAction, &QAction::trigger );

  connect( ui.systemFont, &QFontComboBox::currentTextChanged, this, [ this ]( const QString & font ) {
    previewInterfaceFont( font, ui.interfaceFontSize->value() );
  } );

  connect( ui.interfaceFontSize, &QSpinBox::valueChanged, this, [ this ]( int size ) {
    previewInterfaceFont( ui.systemFont->currentText(), size );
  } );

  auto refreshFontPreview = [ this ]() {
    ui.systemFont->setEnabled( ui.enableInterfaceFontFamily->isChecked() );
    ui.interfaceFontSize->setEnabled( ui.enableInterfaceFontSize->isChecked() );
    previewInterfaceFont( ui.systemFont->currentText(), ui.interfaceFontSize->value() );
  };
  connect( ui.enableInterfaceFontFamily, &QCheckBox::stateChanged, this, refreshFontPreview );
  connect( ui.enableInterfaceFontSize, &QCheckBox::stateChanged, this, refreshFontPreview );

  previewInterfaceFont( ui.systemFont->currentText(), ui.interfaceFontSize->value() );

  addAction( &helpAction );

  // Load values into form
  ui.interfaceLanguage->addItem( tr( "System default" ), QString() );

  {
    QMap< QString, QString > sortedTranslations;

    // translate and sort languages
    for ( const auto & [ k, v ] : Language::translationLangMap().asKeyValueRange() ) {
      sortedTranslations.insert( Language::translationNameFromLangCode( k ), v );
    }

    for ( const auto & [ k, v ] : sortedTranslations.asKeyValueRange() ) {
      ui.interfaceLanguage->addItem( k, v );
    }
  }

  for ( int x = 0; x < ui.interfaceLanguage->count(); ++x ) {
    if ( ui.interfaceLanguage->itemData( x ).toString() == p.interfaceLanguage ) {
      ui.interfaceLanguage->setCurrentIndex( x );
      prevInterfaceLanguage = x;
      break;
    }
  }

  //System Font
  if ( !p.interfaceFont.isEmpty() ) {
    ui.systemFont->setCurrentText( p.interfaceFont );
  }
  ui.enableInterfaceFontFamily->setChecked( p.enableInterfaceFontFamily );
  ui.enableInterfaceFontSize->setChecked( p.enableInterfaceFontSize );
  ui.systemFont->setEnabled( p.enableInterfaceFontFamily );
  ui.interfaceFontSize->setEnabled( p.enableInterfaceFontSize );

  // Resolve the OS default font size. QFontDatabase::systemFont() is the
  // authoritative source — QApplication::font() may already have been
  // polluted by a previous setFont() call. pointSize() can return -1 on
  // platforms where the system font is specified in pixels, so fall back
  // to converting pixelSize() using Qt's logical 96-DPI assumption.
  const QFont systemFont = QFontDatabase::systemFont( QFontDatabase::GeneralFont );
  int systemPointSize    = systemFont.pointSize();
  if ( systemPointSize <= 0 ) {
    const int px    = systemFont.pixelSize();
    systemPointSize = px > 0 ? qRound( px * 72.0 / 96.0 ) : 9; // 9pt ≈ Windows Qt default
  }

  if ( p.enableInterfaceFontSize && p.interfaceFontSize > 0 ) {
    ui.interfaceFontSize->setValue( p.interfaceFontSize );
  }
  else {
    ui.interfaceFontSize->setValue( systemPointSize );
  }


  prevWebFontFamily = p.customFonts;
  prevSysFont       = p.interfaceFont;
  prevEnableJavaScriptClipboardAccess = p.enableJavaScriptClipboardAccess;
  prevFontSize      = ui.interfaceFontSize->value();

  if ( !p.customFonts.standard.isEmpty() ) {
    ui.font_standard->setCurrentText( p.customFonts.standard );
  }
  else {
    ui.font_standard->setCurrentFont(
      QWebEngineProfile::defaultProfile()->settings()->fontFamily( QWebEngineSettings::StandardFont ) );
  }

  if ( !p.customFonts.serif.isEmpty() ) {
    ui.font_serif->setCurrentText( p.customFonts.serif );
  }
  else {
    ui.font_serif->setCurrentFont(
      QWebEngineProfile::defaultProfile()->settings()->fontFamily( QWebEngineSettings::SerifFont ) );
  }

  if ( !p.customFonts.sansSerif.isEmpty() ) {
    ui.font_sans->setCurrentText( p.customFonts.sansSerif );
  }
  else {
    ui.font_sans->setCurrentFont(
      QWebEngineProfile::defaultProfile()->settings()->fontFamily( QWebEngineSettings::SansSerifFont ) );
  }

  if ( !p.customFonts.monospace.isEmpty() ) {
    ui.font_monospace->setCurrentText( p.customFonts.monospace );
  }
  else {
    ui.font_monospace->setCurrentFont(
      QWebEngineProfile::defaultProfile()->settings()->fontFamily( QWebEngineSettings::FixedFont ) );
  }

  ui.fallbackFontsGroupBox->setChecked( p.useFallbackFonts );

  ui.displayStyle->addItem( QIcon( ":/icons/programicon.png" ), tr( "Default" ), QString() );
  ui.displayStyle->addItem( QIcon( ":/icons/programicon_old.png" ), tr( "Classic" ), QString( "classic" ) );
  ui.displayStyle->addItem( QIcon( ":/icons/programicon.png" ), tr( "Modern" ), QString( "modern" ) );
  ui.displayStyle->addItem( QIcon( ":/icons/icon32_dsl.svg" ), tr( "Lingvo" ), QString( "lingvo" ) );
  ui.displayStyle->addItem( QIcon( ":/icons/icon32_bgl.png" ), tr( "Babylon" ), QString( "babylon" ) );
  ui.displayStyle->addItem( QIcon( ":/icons/icon32_lingoes.png" ), tr( "Lingoes" ), QString( "lingoes" ) );
  ui.displayStyle->addItem( QIcon( ":/icons/icon32_lingoes.png" ), tr( "Lingoes-Blue" ), QString( "lingoes-blue" ) );

  for ( int x = 0; x < ui.displayStyle->count(); ++x ) {
    if ( ui.displayStyle->itemData( x ).toString() == p.displayStyle ) {
      ui.displayStyle->setCurrentIndex( x );
      break;
    }
  }

#if !defined( Q_OS_WIN )
  ui.InterfaceStyle->addItem( "Default", "Default" );

  for ( const auto & style : QStyleFactory::keys() ) {
    ui.InterfaceStyle->addItem( style, style );
  }

  for ( int i = 0; i < ui.InterfaceStyle->count(); ++i ) {
    if ( ui.InterfaceStyle->itemData( i ).toString() == p.interfaceStyle ) {
      ui.InterfaceStyle->setCurrentIndex( i );
      prevInterfaceStyle = i;
      break;
    }
  }
#endif

#if defined( Q_OS_WIN )
  ui.interfaceStyleLabel->hide();
  ui.InterfaceStyle->hide();
#endif


  ui.newTabsOpenAfterCurrentOne->setChecked( p.newTabsOpenAfterCurrentOne );
  ui.newTabsOpenInBackground->setChecked( p.newTabsOpenInBackground );
  ui.hideSingleTab->setChecked( p.hideSingleTab );
  ui.mruTabOrder->setChecked( p.mruTabOrder );
  ui.enableTrayIcon->setChecked( p.enableTrayIcon );

  ui.startToTray->setChecked( p.startToTray );
  ui.closeToTray->setChecked( p.closeToTray );
  ui.showDockIcon->setChecked( p.showDockIcon );
#ifdef Q_OS_MACOS
  // Menu-bar-only mode has no Dock icon, so its status icon is mandatory.
  // Keep "Start to system tray" configurable, but prevent configurations that
  // would leave no way to restore a hidden main window.
  ui.enableTrayIcon->setCheckable( false );
  ui.closeToTray->setChecked( true );
  ui.closeToTray->setEnabled( false );
#else
  ui.showDockIcon->hide();
#endif
  ui.cbAutostart->setChecked( p.autoStart );
  ui.doubleClickTranslates->setChecked( p.doubleClickTranslates );
  ui.selectBySingleClick->setChecked( p.selectWordBySingleClick );
  ui.autoScrollToTargetArticle->setChecked( p.autoScrollToTargetArticle );
  ui.escKeyHidesMainWindow->setChecked( p.escKeyHidesMainWindow );

  ui.darkMode->addItem( tr( "Automatic" ), QVariant::fromValue( Config::Dark::Auto ) );
  ui.darkMode->setItemData( 0, tr( "Automatically switches based on system theme." ), Qt::ToolTipRole );
  ui.darkMode->addItem( tr( "Enable" ), QVariant::fromValue( Config::Dark::On ) );
  ui.darkMode->addItem( tr( "Disable" ), QVariant::fromValue( Config::Dark::Off ) );

  if ( auto i = ui.darkMode->findData( QVariant::fromValue( p.darkMode ) ); i != -1 ) {
    ui.darkMode->setCurrentIndex( i );
  }

  ui.darkReaderMode->addItem( tr( "Automatic" ), QVariant::fromValue( Config::Dark::Auto ) );
  ui.darkReaderMode->setItemData( 0, tr( "Automatically switches based on system theme." ), Qt::ToolTipRole );
  ui.darkReaderMode->addItem( tr( "Enable" ), QVariant::fromValue( Config::Dark::On ) );
  ui.darkReaderMode->addItem( tr( "Disable" ), QVariant::fromValue( Config::Dark::Off ) );

  if ( auto i = ui.darkReaderMode->findData( QVariant::fromValue( p.darkReaderMode ) ); i != -1 ) {
    ui.darkReaderMode->setCurrentIndex( i );
  }

  // --- Dark Reader slider init ---

  // Initial enabled state: disable slider container when mode is Off
  ui.drSettingsContainer->setEnabled( p.darkReaderMode != Config::Dark::Off );

  // Mode combo drives the whole slider container (parent setEnabled cascades)
  connect( ui.darkReaderMode, QOverload< int >::of( &QComboBox::currentIndexChanged ), this, [ this ]( int ) {
    ui.drSettingsContainer->setEnabled( ui.darkReaderMode->currentData().value< Config::Dark >() != Config::Dark::Off );
  } );

  // Sliders → numeric label sync (connect BEFORE setValue so labels update on load)
  connect( ui.drBrightness, &QSlider::valueChanged, ui.drBrightnessVal, [ this ]( int v ) {
    ui.drBrightnessVal->setText( QString::number( v ) );
  } );
  connect( ui.drContrast, &QSlider::valueChanged, ui.drContrastVal, [ this ]( int v ) {
    ui.drContrastVal->setText( QString::number( v ) );
  } );
  connect( ui.drSepia, &QSlider::valueChanged, ui.drSepiaVal, [ this ]( int v ) {
    ui.drSepiaVal->setText( QString::number( v ) );
  } );
  connect( ui.drGrayscale, &QSlider::valueChanged, ui.drGrayscaleVal, [ this ]( int v ) {
    ui.drGrayscaleVal->setText( QString::number( v ) );
  } );

  // Now load values — labels will update via the connected signal
  const auto & dr = p.darkReader;
  ui.drBrightness->setValue( dr.brightness );
  ui.drContrast->setValue( dr.contrast );
  ui.drSepia->setValue( dr.sepia );
  ui.drGrayscale->setValue( dr.grayscale );

  // Reset to defaults
  connect( ui.drResetBtn, &QPushButton::clicked, this, [ this ] {
    ui.drBrightness->setValue( 100 );
    ui.drContrast->setValue( 90 );
    ui.drSepia->setValue( 10 );
    ui.drGrayscale->setValue( 0 );
  } );

  // Live preview (extracted to setupDarkReaderPreview() below)
  setupDarkReaderPreview();


#ifndef Q_OS_WIN
  // For Linux & macOS, the interface darkMode is controlled by the platforms
  ui.darkModeLabel->hide();
  ui.darkMode->hide();
#endif

  /// Hotkey Tab
  ui.enableMainWindowHotkey->setChecked( p.enableMainWindowHotkey );
  ui.mainWindowHotkey->setKeySequence( p.mainWindowHotkey );
  ui.enableClipboardHotkey->setChecked( p.enableClipboardHotkey );
  ui.clipboardHotkey->setKeySequence( p.clipboardHotkey );

#if QT_VERSION >= QT_VERSION_CHECK( 6, 5, 0 )
  // Bound by current global hotkey implementations
  ui.mainWindowHotkey->setMaximumSequenceLength( 2 );
  ui.clipboardHotkey->setMaximumSequenceLength( 2 );
#endif

  ui.startWithScanPopupOn->setChecked( p.startWithScanPopupOn );
  ui.enableScanPopupModifiers->setChecked( p.enableScanPopupModifiers );

  ui.altKey->setChecked( p.scanPopupModifiers & KeyboardState::Alt );
  ui.ctrlKey->setChecked( p.scanPopupModifiers & KeyboardState::Ctrl );
  ui.shiftKey->setChecked( p.scanPopupModifiers & KeyboardState::Shift );
  ui.winKey->setChecked( p.scanPopupModifiers & KeyboardState::Win );

  ui.ignoreOwnClipboardChanges->setChecked( p.ignoreOwnClipboardChanges );
  ui.scanToMainWindow->setChecked( p.scanToMainWindow );

  ui.storeHistory->setChecked( p.storeHistory );
  ui.historyMaxSizeField->setValue( p.maxStringsInHistory );
  ui.alwaysExpandOptionalParts->setChecked( p.alwaysExpandOptionalParts );

  ui.favoritesSaveIntervalField->setValue( p.favoritesStoreInterval );
  ui.confirmFavoritesDeletion->setChecked( p.confirmFavoritesDeletion );

  ui.collapseBigArticles->setChecked( p.collapseBigArticles );
  on_collapseBigArticles_toggled( ui.collapseBigArticles->isChecked() );
  ui.articleSizeLimit->setValue( p.articleSizeLimit );

  ui.limitInputPhraseLength->setChecked( p.limitInputPhraseLength );
  on_limitInputPhraseLength_toggled( ui.limitInputPhraseLength->isChecked() );
  ui.inputPhraseLengthLimit->setValue( p.inputPhraseLengthLimit );

  ui.ignoreDiacritics->setChecked( p.ignoreDiacritics );

  ui.ignorePunctuation->setChecked( p.ignorePunctuation );
  ui.sessionCollapse->setChecked( p.sessionCollapse );

  ui.synonymSearchEnabled->setChecked( p.synonymSearchEnabled );

  ui.stripClipboard->setChecked( p.stripClipboard );

  ui.raiseWindowOnSearch->setChecked( p.raiseWindowOnSearch );

  ui.maxDictsInContextMenu->setValue( p.maxDictionaryRefsInContextMenu );

  // Different platforms have different keys available

#if defined( Q_OS_WIN )
  ui.winKey->hide();
#else
  #ifdef Q_OS_MACOS
  ui.altKey->setText( "Opt" );
  ui.winKey->setText( "Ctrl" );
  ui.ctrlKey->setText( "Cmd" );
  #endif
#endif

  //Platform-specific options

#ifdef WITH_X11
  ui.enableX11SelectionTrack->setChecked( p.trackSelectionScan );
  ui.enableClipboardTrack->setChecked( p.trackClipboardScan );
  ui.showScanFlag->setChecked( p.showScanFlag );
  ui.delayTimer->setValue( p.selectionChangeDelayTimer );
#else
  ui.enableX11SelectionTrack->hide();
  ui.enableClipboardTrack->hide();
  ui.showScanFlag->hide();
  ui.ignoreOwnClipboardChanges->hide();
  ui.delayTimer->hide();
#endif

  // Sound

  ui.pronounceOnLoadMain->setChecked( p.pronounceOnLoadMain );
  ui.pronounceOnLoadPopup->setChecked( p.pronounceOnLoadPopup );
  ui.pronounceShortcut->setKeySequence( QKeySequence( p.pronounceShortcut, QKeySequence::PortableText ) );

  ui.internalPlayerBackend->addItems( InternalPlayerBackend::availableBackends() );

  // Make sure that exactly one radio button in the group is checked and that
  // on_useExternalPlayer_toggled() is called.
  ui.useExternalPlayer->setChecked( true );

  if ( ui.internalPlayerBackend->count() > 0 ) {
    // Checking ui.useInternalPlayer automatically unchecks ui.useExternalPlayer.
    ui.useInternalPlayer->setChecked( p.useInternalPlayer );

    int index = ui.internalPlayerBackend->findText( p.internalPlayerBackend.getName() );
    if ( index >= 0 ) {
      ui.internalPlayerBackend->setCurrentIndex( index );
    }
    else {
      // Find no backend, just do nothing and let just let Qt select the first one.
    }
  }
  else {
    ui.useInternalPlayer->hide();
    ui.internalPlayerBackend->hide();
  }

  ui.audioPlaybackProgram->setText( p.audioPlaybackProgram );

  ui.externalPlayerHint->setText(
    tr( "The audio path will be passed as a command-line argument to the external player. " )
    + R"(<a href="https://xiaoyifang.github.io/goldendict-ng/ui_audioengine/">)"
    + tr( "View detailed configuration guide" ) + "</a>" );
  ui.externalPlayerHint->setOpenExternalLinks( true );
  QFont hintFont = ui.externalPlayerHint->font();
  hintFont.setPointSize( hintFont.pointSize() - 1 );
  ui.externalPlayerHint->setFont( hintFont );
  QColor hintColor = palette().color( QPalette::Disabled, QPalette::Text );
  ui.externalPlayerHint->setStyleSheet( QString( "color: %1;" ).arg( hintColor.name() ) );

  // Proxy server

  ui.useProxyServer->setChecked( p.proxyServer.enabled );

  ui.proxyType->addItem( "SOCKS5" );
  ui.proxyType->addItem( "HTTP Connect" );
  ui.proxyType->addItem( "HTTP Caching" );

  ui.proxyType->setCurrentIndex( p.proxyServer.type );

  ui.proxyHost->setText( p.proxyServer.host );
  ui.proxyPort->setValue( p.proxyServer.port );

  ui.proxyUser->setText( p.proxyServer.user );
  ui.proxyPassword->setText( p.proxyServer.password );

  if ( p.proxyServer.useSystemProxy ) {
    ui.systemProxy->setChecked( true );
    ui.customSettingsGroup->setEnabled( false );
  }
  else {
    ui.customProxy->setChecked( true );
    ui.customSettingsGroup->setEnabled( p.proxyServer.enabled );
  }

  //Anki connect
  ui.useAnkiConnect->setChecked( p.ankiConnectServer.enabled );
  ui.ankiHost->setText( p.ankiConnectServer.host );
  ui.ankiPort->setValue( p.ankiConnectServer.port );
  ui.ankiModel->setText( p.ankiConnectServer.model );
  ui.ankiDeck->setText( p.ankiConnectServer.deck );
  //Anki connect fields
  ui.ankiText->setText( p.ankiConnectServer.text );
  ui.ankiWord->setText( p.ankiConnectServer.word );
  ui.ankiSentence->setText( p.ankiConnectServer.sentence );
  ui.ankiAddAudio->setChecked( p.ankiConnectServer.addAudio );

  connect( ui.customProxy, &QAbstractButton::toggled, this, &Preferences::customProxyToggled );

  connect( ui.useProxyServer, &QGroupBox::toggled, this, &Preferences::customProxyToggled );

  ui.checkForNewReleases->setChecked( p.checkForNewReleases );
  ui.disallowContentFromOtherSites->setChecked( p.disallowContentFromOtherSites );

  //Misc
  ui.removeInvalidIndexOnExit->setChecked( p.removeInvalidIndexOnExit );
  ui.enableApplicationLog->setChecked( p.enableApplicationLog );
  ui.openWebsiteInNewTab->setChecked( p.openWebsiteInNewTab );
  ui.suppressWebDialogs->setChecked( p.suppressWebDialogs );
  ui.enableJavaScriptClipboard->setChecked( p.enableJavaScriptClipboardAccess );

  //initialize add-on styles
  QString stylesDir = Config::getStylesDir();
  if ( !stylesDir.isEmpty() ) {
    ui.addonStyles->clear();

    ui.addonStyles->addItem( tr( "None" ) );

    QDir dir( stylesDir );
    QStringList styles = dir.entryList( QDir::Dirs | QDir::NoDotAndDotDot, QDir::LocaleAware );
    if ( !styles.isEmpty() ) {
      ui.addonStyles->addItems( styles );
    }
  }
  ui.addonStyles->setVisible( ui.addonStyles->count() > 1 );
  // Add-on styles
  ui.addonStylesLabel->setVisible( ui.addonStyles->count() > 1 );
  ui.addonStyles->setCurrentText( p.addonStyle );

  // Full-text search parameters
  ui.ftsGroupBox->setChecked( p.fts.enabled );

  ui.allowAard->setChecked( !p.fts.disabledTypes.contains( "AARD", Qt::CaseInsensitive ) );
  ui.allowBGL->setChecked( !p.fts.disabledTypes.contains( "BGL", Qt::CaseInsensitive ) );
  ui.allowDictD->setChecked( !p.fts.disabledTypes.contains( "DICTD", Qt::CaseInsensitive ) );
  ui.allowDSL->setChecked( !p.fts.disabledTypes.contains( "DSL", Qt::CaseInsensitive ) );
  ui.allowMDict->setChecked( !p.fts.disabledTypes.contains( "MDICT", Qt::CaseInsensitive ) );
  ui.allowSDict->setChecked( !p.fts.disabledTypes.contains( "SDICT", Qt::CaseInsensitive ) );
  ui.allowSlob->setChecked( !p.fts.disabledTypes.contains( "SLOB", Qt::CaseInsensitive ) );
  ui.allowStardict->setChecked( !p.fts.disabledTypes.contains( "STARDICT", Qt::CaseInsensitive ) );
  ui.allowXDXF->setChecked( !p.fts.disabledTypes.contains( "XDXF", Qt::CaseInsensitive ) );
  ui.allowZim->setChecked( !p.fts.disabledTypes.contains( "ZIM", Qt::CaseInsensitive ) );
  ui.allowEpwing->setChecked( !p.fts.disabledTypes.contains( "EPWING", Qt::CaseInsensitive ) );
  ui.allowGls->setChecked( !p.fts.disabledTypes.contains( "GLS", Qt::CaseInsensitive ) );

#ifndef MAKE_ZIM_SUPPORT
  ui.allowZim->hide();
#endif
#ifndef EPWING_SUPPORT
  ui.allowEpwing->hide();
#endif
  ui.maxDictionarySize->setValue( p.fts.maxDictionarySize );

  ui.parallelThreads->setMaximum( QThread::idealThreadCount() );
  ui.parallelThreads->setValue( p.fts.parallelThreads );
}
void Preferences::previewInterfaceFont( QString family, int size )
{
  // Start from the OS general font (systemFont, not QApplication::font(),
  // because the latter is polluted after main.cc applied a custom font).
  // Then override each attribute only when its own toggle is enabled.
  const QFont systemFont = QFontDatabase::systemFont( QFontDatabase::GeneralFont );
  bool sizeResolved      = systemFont.pointSize() > 0;
  int systemSize         = systemFont.pointSize();
  if ( !sizeResolved && systemFont.pixelSize() > 0 ) {
    systemSize   = qRound( systemFont.pixelSize() * 72.0 / 96.0 );
    sizeResolved = true;
  }
  if ( !sizeResolved ) {
    systemSize = 9; // final fallback, see loading path above
  }

  QFont f( systemFont );
  if ( ui.enableInterfaceFontFamily->isChecked() && !family.isEmpty() ) {
    f.setFamily( family );
  }
  if ( ui.enableInterfaceFontSize->isChecked() && size > 0 ) {
    f.setPointSize( size );
  }
  else {
    f.setPointSize( systemSize );
  }
  this->ui.previewFont->setFont( f );
}

void Preferences::buildDisabledTypes( QString & disabledTypes, bool is_checked, QString name )
{
  if ( !is_checked ) {
    if ( !disabledTypes.isEmpty() ) {
      disabledTypes += ',';
    }
    disabledTypes += name;
  }
}

Config::Preferences Preferences::getPreferences()
{
  Config::Preferences p;

  p.interfaceLanguage = ui.interfaceLanguage->itemData( ui.interfaceLanguage->currentIndex() ).toString();

  p.interfaceFont       = ui.systemFont->currentText();
  p.interfaceFontSize         = ui.enableInterfaceFontSize->isChecked() ? ui.interfaceFontSize->value() : 0;
  p.enableInterfaceFontFamily = ui.enableInterfaceFontFamily->isChecked();
  p.enableInterfaceFontSize   = ui.enableInterfaceFontSize->isChecked();

  Config::CustomFonts c;
  c.standard    = ui.font_standard->currentText();
  c.serif       = ui.font_serif->currentText();
  c.sansSerif   = ui.font_sans->currentText();
  c.monospace   = ui.font_monospace->currentText();
  p.customFonts = c;
  p.useFallbackFonts = ui.fallbackFontsGroupBox->isChecked();

  p.displayStyle = ui.displayStyle->itemData( ui.displayStyle->currentIndex() ).toString();
#if !defined( Q_OS_WIN )
  p.interfaceStyle = ui.InterfaceStyle->itemData( ui.InterfaceStyle->currentIndex() ).toString();
#endif

  p.newTabsOpenAfterCurrentOne = ui.newTabsOpenAfterCurrentOne->isChecked();
  p.newTabsOpenInBackground    = ui.newTabsOpenInBackground->isChecked();
  p.hideSingleTab              = ui.hideSingleTab->isChecked();
  p.mruTabOrder                = ui.mruTabOrder->isChecked();
  p.enableTrayIcon             = ui.enableTrayIcon->isChecked();
  p.startToTray                = ui.startToTray->isChecked();
  p.closeToTray                = ui.closeToTray->isChecked();
  p.showDockIcon               = ui.showDockIcon->isChecked();
#ifdef Q_OS_MACOS
  // These keep the application reachable after its main window and optional
  // Dock icon have been hidden.
  p.enableTrayIcon = true;
  p.closeToTray    = true;
#endif
  p.autoStart                  = ui.cbAutostart->isChecked();
  p.doubleClickTranslates      = ui.doubleClickTranslates->isChecked();
  p.selectWordBySingleClick    = ui.selectBySingleClick->isChecked();
  p.autoScrollToTargetArticle  = ui.autoScrollToTargetArticle->isChecked();
  p.escKeyHidesMainWindow      = ui.escKeyHidesMainWindow->isChecked();

  p.darkMode       = ui.darkMode->currentData().value< Config::Dark >();
  p.darkReaderMode = ui.darkReaderMode->currentData().value< Config::Dark >();

  p.darkReader.brightness = ui.drBrightness->value();
  p.darkReader.contrast   = ui.drContrast->value();
  p.darkReader.sepia      = ui.drSepia->value();
  p.darkReader.grayscale  = ui.drGrayscale->value();

  p.enableMainWindowHotkey = ui.enableMainWindowHotkey->isChecked();
  p.mainWindowHotkey       = ui.mainWindowHotkey->keySequence();
  p.enableClipboardHotkey  = ui.enableClipboardHotkey->isChecked();
  p.clipboardHotkey        = ui.clipboardHotkey->keySequence();

  p.startWithScanPopupOn     = ui.startWithScanPopupOn->isChecked();
  p.enableScanPopupModifiers = ui.enableScanPopupModifiers->isChecked();

  p.scanPopupModifiers += ui.altKey->isChecked() ? KeyboardState::Alt : 0;
  p.scanPopupModifiers += ui.ctrlKey->isChecked() ? KeyboardState::Ctrl : 0;
  p.scanPopupModifiers += ui.shiftKey->isChecked() ? KeyboardState::Shift : 0;
  p.scanPopupModifiers += ui.winKey->isChecked() ? KeyboardState::Win : 0;

  p.ignoreOwnClipboardChanges = ui.ignoreOwnClipboardChanges->isChecked();
  p.scanToMainWindow          = ui.scanToMainWindow->isChecked();
#ifdef WITH_X11
  p.trackSelectionScan        = ui.enableX11SelectionTrack->isChecked();
  p.trackClipboardScan        = ui.enableClipboardTrack->isChecked();
  p.showScanFlag              = ui.showScanFlag->isChecked();
  p.selectionChangeDelayTimer = ui.delayTimer->value();
#endif

  p.storeHistory              = ui.storeHistory->isChecked();
  p.maxStringsInHistory       = ui.historyMaxSizeField->text().toUInt();
  p.alwaysExpandOptionalParts = ui.alwaysExpandOptionalParts->isChecked();

  p.favoritesStoreInterval   = ui.favoritesSaveIntervalField->text().toUInt();
  p.confirmFavoritesDeletion = ui.confirmFavoritesDeletion->isChecked();

  p.collapseBigArticles    = ui.collapseBigArticles->isChecked();
  p.articleSizeLimit       = ui.articleSizeLimit->value();
  p.limitInputPhraseLength = ui.limitInputPhraseLength->isChecked();
  p.inputPhraseLengthLimit = ui.inputPhraseLengthLimit->value();
  p.ignoreDiacritics       = ui.ignoreDiacritics->isChecked();
  p.ignorePunctuation      = ui.ignorePunctuation->isChecked();
  p.sessionCollapse        = ui.sessionCollapse->isChecked();
  p.stripClipboard         = ui.stripClipboard->isChecked();
  p.raiseWindowOnSearch    = ui.raiseWindowOnSearch->isChecked();

  p.synonymSearchEnabled = ui.synonymSearchEnabled->isChecked();

  p.maxDictionaryRefsInContextMenu = ui.maxDictsInContextMenu->text().toInt();

  p.pronounceOnLoadMain  = ui.pronounceOnLoadMain->isChecked();
  p.pronounceOnLoadPopup = ui.pronounceOnLoadPopup->isChecked();
  p.pronounceShortcut    = ui.pronounceShortcut->keySequence().toString( QKeySequence::PortableText );
  p.useInternalPlayer    = ui.useInternalPlayer->isChecked();
  p.internalPlayerBackend.setName( ui.internalPlayerBackend->currentText() );
  p.audioPlaybackProgram = ui.audioPlaybackProgram->text();

  p.proxyServer.enabled        = ui.useProxyServer->isChecked();
  p.proxyServer.useSystemProxy = ui.systemProxy->isChecked();

  p.proxyServer.type = (Config::ProxyServer::Type)ui.proxyType->currentIndex();

  p.proxyServer.host = ui.proxyHost->text();
  p.proxyServer.port = (unsigned)ui.proxyPort->value();

  p.proxyServer.user     = ui.proxyUser->text();
  p.proxyServer.password = ui.proxyPassword->text();

  //Anki connect
  p.ankiConnectServer.enabled = ui.useAnkiConnect->isChecked();
  p.ankiConnectServer.host    = ui.ankiHost->text();
  p.ankiConnectServer.port    = (unsigned)ui.ankiPort->value();
  p.ankiConnectServer.deck    = ui.ankiDeck->text();
  p.ankiConnectServer.model   = ui.ankiModel->text();
  //Anki connect fields
  p.ankiConnectServer.text     = ui.ankiText->text();
  p.ankiConnectServer.word     = ui.ankiWord->text();
  p.ankiConnectServer.sentence = ui.ankiSentence->text();
  p.ankiConnectServer.addAudio = ui.ankiAddAudio->isChecked();

  p.checkForNewReleases           = ui.checkForNewReleases->isChecked();
  p.disallowContentFromOtherSites = ui.disallowContentFromOtherSites->isChecked();

  p.removeInvalidIndexOnExit = ui.removeInvalidIndexOnExit->isChecked();
  p.enableApplicationLog     = ui.enableApplicationLog->isChecked();
  p.openWebsiteInNewTab             = ui.openWebsiteInNewTab->isChecked();
  p.suppressWebDialogs       = ui.suppressWebDialogs->isChecked();
  p.enableJavaScriptClipboardAccess = ui.enableJavaScriptClipboard->isChecked();

  p.addonStyle = ui.addonStyles->currentText();

  p.fts.enabled           = ui.ftsGroupBox->isChecked();
  p.fts.maxDictionarySize = ui.maxDictionarySize->value();
  p.fts.parallelThreads   = ui.parallelThreads->value();

  buildDisabledTypes( p.fts.disabledTypes, ui.allowAard->isChecked(), "AARD" );
  buildDisabledTypes( p.fts.disabledTypes, ui.allowBGL->isChecked(), "BGL" );
  buildDisabledTypes( p.fts.disabledTypes, ui.allowDictD->isChecked(), "DICTD" );
  buildDisabledTypes( p.fts.disabledTypes, ui.allowDSL->isChecked(), "DSL" );
  buildDisabledTypes( p.fts.disabledTypes, ui.allowMDict->isChecked(), "MDICT" );
  buildDisabledTypes( p.fts.disabledTypes, ui.allowSDict->isChecked(), "SDICT" );
  buildDisabledTypes( p.fts.disabledTypes, ui.allowSlob->isChecked(), "SLOB" );
  buildDisabledTypes( p.fts.disabledTypes, ui.allowStardict->isChecked(), "STARDICT" );
  buildDisabledTypes( p.fts.disabledTypes, ui.allowXDXF->isChecked(), "XDXF" );
  buildDisabledTypes( p.fts.disabledTypes, ui.allowZim->isChecked(), "ZIM" );
  buildDisabledTypes( p.fts.disabledTypes, ui.allowEpwing->isChecked(), "EPWING" );
  buildDisabledTypes( p.fts.disabledTypes, ui.allowGls->isChecked(), "GLS" );

  return p;
}

void Preferences::enableScanPopupModifiersToggled( bool b )
{
  ui.scanPopupModifiers->setEnabled( b );
  if ( b ) {
    ui.showScanFlag->setChecked( false );
  }
}

void Preferences::showScanFlagToggled( bool b )
{
  if ( b ) {
    ui.enableScanPopupModifiers->setChecked( false );
  }
}

void Preferences::on_enableMainWindowHotkey_toggled( bool checked )
{
  ui.mainWindowHotkey->setEnabled( checked );
}

void Preferences::on_enableClipboardHotkey_toggled( bool checked )
{
  ui.clipboardHotkey->setEnabled( checked );
}

void Preferences::on_buttonBox_accepted()
{
  QString promptText;

  if ( prevInterfaceLanguage != ui.interfaceLanguage->currentIndex() ) {
    promptText = tr( "Restart the program to apply the language change." );
    promptText += "\n";
  }

#if !defined( Q_OS_WIN )
  if ( prevInterfaceStyle != ui.InterfaceStyle->currentIndex() ) {
    promptText += tr( "Restart to apply the interface style change." );
    promptText += "\n";
  }
#endif

  if ( ui.systemFont->currentText() != prevSysFont || ui.interfaceFontSize->value() != prevFontSize ) {
    promptText += tr( "Restart to apply the interface font change." );
  }

  auto c = getPreferences();
  if ( c.enableJavaScriptClipboardAccess != prevEnableJavaScriptClipboardAccess ) {
    if ( !promptText.isEmpty() ) {
      promptText += "\n";
    }
    promptText += tr( "Restart to apply the JavaScript clipboard access change." );
  }

  if ( !promptText.isEmpty() ) {
    QMessageBox::information( this, tr( "Restart needed" ), promptText );
  }

  if ( !c.useFallbackFonts ) {
    QWebEngineProfile::defaultProfile()->settings()->resetFontFamily( QWebEngineSettings::StandardFont );
    QWebEngineProfile::defaultProfile()->settings()->resetFontFamily( QWebEngineSettings::SerifFont );
    QWebEngineProfile::defaultProfile()->settings()->resetFontFamily( QWebEngineSettings::SansSerifFont );
    QWebEngineProfile::defaultProfile()->settings()->resetFontFamily( QWebEngineSettings::FixedFont );
  }
  else if ( c.customFonts != prevWebFontFamily ) {
    QWebEngineProfile::defaultProfile()->settings()->setFontFamily( QWebEngineSettings::StandardFont,
                                                                    c.customFonts.standard );
    QWebEngineProfile::defaultProfile()->settings()->setFontFamily( QWebEngineSettings::SerifFont,
                                                                    c.customFonts.serif );
    QWebEngineProfile::defaultProfile()->settings()->setFontFamily( QWebEngineSettings::SansSerifFont,
                                                                    c.customFonts.sansSerif );
    QWebEngineProfile::defaultProfile()->settings()->setFontFamily( QWebEngineSettings::FixedFont,
                                                                    c.customFonts.monospace );
  }

  if ( ui.interfaceFontSize->value() != prevFontSize ) {
    auto font = QApplication::font();
    font.setPixelSize( ui.interfaceFontSize->value() );
    QApplication::setFont( font );
  }
  //change interface font.
  if ( ui.systemFont->currentText() != prevSysFont ) {
    auto font = QApplication::font();
    font.setFamily( ui.systemFont->currentText() );
    QApplication::setFont( font );
  }
}

void Preferences::on_useExternalPlayer_toggled( bool enabled )
{
  ui.internalPlayerBackend->setEnabled( !enabled );
  ui.audioPlaybackProgram->setEnabled( enabled );
}

void Preferences::customProxyToggled( bool )
{
  ui.customSettingsGroup->setEnabled( ui.customProxy->isChecked() && ui.useProxyServer->isChecked() );
}


void Preferences::on_collapseBigArticles_toggled( bool checked )
{
  ui.articleSizeLimit->setEnabled( checked );
}

void Preferences::on_limitInputPhraseLength_toggled( bool checked )
{
  ui.inputPhraseLengthLimit->setEnabled( checked );
}

void Preferences::setupDarkReaderPreview()
{
  auto * preview = new QWebEngineView( this );
  preview->setFixedHeight( 160 );
  preview->setSizePolicy( QSizePolicy::Expanding, QSizePolicy::Fixed );

  // setHtml() without a baseUrl gives the page an opaque (about:blank)
  // origin, and QWebEngine blocks qrc:// sub-resources from it — static
  // script tags and dynamic injections alike. That is why earlier preview
  // attempts never went dark. Passing QUrl("qrc:///") as the baseUrl makes
  // the page qrc-origin, so the synchronous script tag below loads fine
  // and DarkReader is guaranteed to exist before the bootstrap runs.
  const QString previewHtml = QStringLiteral( R"(
<!doctype html>
<html><head><meta charset="utf-8"/>
<style>
  body { font-family: sans-serif; padding: 10px; background: #fff; color: #222; font-size: 13px; margin: 0; }
  h3   { margin: 0 0 6px 0; font-size: 14px; }
  p    { margin: 4px 0; line-height: 1.45; }
  a    { color: #0366d6; }
  .img { display: inline-block; width: 28px; height: 28px; background: #eee;
         border: 1px solid #ccc; vertical-align: middle; margin-right: 4px; }
</style>
<script src="qrc:///scripts/darkreader.js"></script>
<script>
  // Runs synchronously right after DarkReader — no polling, no pending cfg.
  if ( typeof DarkReader.setFetchMethod !== 'undefined' ) {
    DarkReader.setFetchMethod( function( url, options ) {
      return fetch( url, Object.assign( {}, options || {}, { mode: 'no-cors' } ) );
    } );
  }
  window.gdPreview = {
    sync: function( c ) {
      if ( c.mode === 'off' ) { DarkReader.disable(); return; }
      // 'on' — 'auto' is already resolved to on/off in C++.
      // DarkReader.enable() is a no-op while already enabled (upstream
      // guard), so a fresh disable/enable cycle is required for the new
      // values to take effect.
      DarkReader.disable();
      DarkReader.enable( {
        brightness: c.brightness,
        contrast: c.contrast,
        sepia: c.sepia,
        grayscale: c.grayscale
      } );
    }
  };
</script>
</head><body>
  <h3>Example Word</h3>
  <p>This is a <b>bold</b> word with an <a href="#">inline link</a>.</p>
  <p><span class="img"></span> Some surrounding context to show how
     <b>Brightness</b>, <b>Contrast</b>, <b>Sepia</b>, and <b>Grayscale</b>
     change the rendered page in real time.</p>
</body></html>
)" );

  auto * page = preview->page();
  page->setHtml( previewHtml, QUrl( QStringLiteral( "qrc:///" ) ) );

  // Helper: resolve the user's selected Mode against the system theme and
  // push the decision + current slider values into the preview page.
  auto syncPreview = [ this, preview ]() {
    const auto drMode = ui.darkReaderMode->currentData().value< Config::Dark >();
    QString modeStr;
    if ( drMode == Config::Dark::Off ) {
      modeStr = QStringLiteral( "off" );
    }
    else if ( drMode == Config::Dark::On ) {
      modeStr = QStringLiteral( "on" );
    }
    else { // Auto — follow system
      modeStr = GlobalBroadcaster::isSystemDarkTheme() ? QStringLiteral( "on" ) : QStringLiteral( "off" );
    }

    // Push the resolved mode + slider values into the page module, and
    // update a fixed diagnostic strip at the bottom of the preview page.
    // If the strip shows the pushed cfg values changing while sliders move,
    // the C++ -> runJavaScript -> sync() chain works and any remaining
    // issue is inside DarkReader; if the strip never appears or stays
    // stale, the chain itself is broken.
    const QString js = QStringLiteral(
                         "(function(){"
                         "var cfg={mode:'%1',brightness:%2,contrast:%3,sepia:%4,grayscale:%5};"
                         "if(window.gdPreview){window.gdPreview.sync(cfg);}"
                         "var d=document.getElementById('gd-diag');"
                         "if(!d){d=document.createElement('div');d.id='gd-diag';"
                         "d.style.cssText='position:fixed;left:0;bottom:0;background:#ff0;color:#000;"
                         "font:9px monospace;padding:1px 3px;z-index:99999';document.body.appendChild(d);}"
                         "d.textContent='gd:'+typeof window.gdPreview+' dr:'+typeof window.DarkReader"
                         "+' enabled:'+(window.DarkReader?DarkReader.isEnabled():'-')"
                         "+' cfg:'+cfg.brightness+'/'+cfg.contrast+'/'+cfg.sepia+'/'+cfg.grayscale;"
                         "})();" )
                         .arg( modeStr )
                         .arg( ui.drBrightness->value() )
                         .arg( ui.drContrast->value() )
                         .arg( ui.drSepia->value() )
                         .arg( ui.drGrayscale->value() );

    preview->page()->runJavaScript( js );
  };

  // Wire everything up:
  connect( ui.drBrightness, &QSlider::valueChanged, this, syncPreview );
  connect( ui.drContrast, &QSlider::valueChanged, this, syncPreview );
  connect( ui.drSepia, &QSlider::valueChanged, this, syncPreview );
  connect( ui.drGrayscale, &QSlider::valueChanged, this, syncPreview );
  connect( ui.darkReaderMode, QOverload< int >::of( &QComboBox::currentIndexChanged ), this, syncPreview );

  // Once the page is up, apply the current dialog state once. DarkReader
  // is already loaded (synchronous script tag), later slider tweaks run
  // through the valueChanged connections above.
  connect( page, &QWebEnginePage::loadFinished, this, [ syncPreview ]( bool ok ) {
    if ( ok ) {
      syncPreview();
    }
  } );

  ui.darkReaderGroupLayout->addWidget( preview );
}
