/* This file is (c) 2008-2012 Konstantin Isakov <ikm@goldendict.org>
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#pragma once

#include <QSystemTrayIcon>
#include <QSignalBlocker>
#include <QSet>
#include <QShortcut>
#include <QWebEngineProfile>
#include <QWebEngineDownloadRequest>
#include <QWebEngineSettings>
#include <QFileDialog>
#include <functional>
#include "ui_mainwindow.h"
#include "config.hh"
#include "dict/dictionary.hh"
#include "article_netmgr.hh"
#include "audio/audioplayerfactory.hh"
#include "instances.hh"
#include "article_maker.hh"
#include "ui/articleview.hh"
#include "wordfinder.hh"
#include "dictionarybar.hh"
#include "history.hh"
#include "mainstatusbar.hh"
#include "mruqmenu.hh"
#include "translatebox.hh"
#include "dictheadwords.hh"
#include "fulltextsearch.hh"
#include "headwordscache.hh"
#include "base_type.hh"
#include "hotkey/hotkeywrapper.hh"
#include "resourceschemehandler.hh"
#ifdef WITH_X11
  #include <fixx11h.h>
#endif
#include "scanpopup.hh"
#include "clipboard/clipboardlistener.hh"
// must place the qactiongroup after fixx11h.h, None in QActionGroup conflict with X.h's macro None.

using std::string;
using std::vector;

class MainWindow: public QMainWindow
{
  Q_OBJECT

public:

  MainWindow( Config::Class & cfg );
  ~MainWindow();


  /// Set group for main/popup window
  void setGroupByName( const QString & name, bool main_window );

  enum class WildcardPolicy {
    EscapeWildcards,
    WildcardsAreAlreadyEscaped
  };
public slots:

  void messageFromAnotherInstanceReceived( const QString & );
  void showStatusBarMessage( const QString & message, int timeout = 5000, const QPixmap & pixmap = QPixmap() );
  void wordReceived( const QString &, bool newTab = false );
  void headwordFromFavorites( const QString & word, const QString & favFolderFullPath );
  /// Save config and states...
  void commitData();
  void performCleanup();
  void quitApp();

private:
  void addGlobalAction( QAction * action, const std::function< void() > & slotFunc );
  void addGlobalActionsToDialog( QDialog * dialog );
  void addGroupComboBoxActionsToDialog( QDialog * dialog, GroupComboBox * pGroupComboBox );
  void removeGroupComboBoxActionsFromDialog( QDialog * dialog, GroupComboBox * pGroupComboBox );

  template< typename Func >
  void withScanPopupSignalBlocked( Func func )
  {
    QSignalBlocker blocker( scanPopup );
    Q_UNUSED( blocker ); // Avoid unused variable warning
    func();
  }

  bool handleStructuredMessage( const QString & message );

public:
  void showTranslation( const QString & word, const QString & windowType, bool newTab = false );

private:


  QSystemTrayIcon * trayIcon;

  QScopedPointer< ArticleInspector > inspector;

  Ui::MainWindow ui;

  /// This widget is used as a title bar for the searchPane dock, and
  /// incorporates the next three objects inside
  QWidget searchPaneTitleBar;
  QHBoxLayout searchPaneTitleBarLayout;
  QLabel groupLabel;
  GroupComboBox *groupList, *groupListInToolbar, *groupListInDock;

  // Needed to be able to show/hide the translate box in the toolbar, since hiding
  // the list expilictily doesn't work, see docs for QToolBar::addWidget().
  QAction * translateBoxToolBarAction;

  QWidget dictsPaneTitleBar;
  QHBoxLayout dictsPaneTitleBarLayout;
  QLabel foundInDictsLabel;

  TranslateBox * translateBox;

  /// Fonts saved before words zooming is in effect, so it could be reset back.
  QFont wordListDefaultFont, translateLineDefaultFont, groupListDefaultFont;

  QAction escAction, focusTranslateLineAction, addTabAction, closeCurrentTabAction, closeAllTabAction,
    closeRestTabAction, switchToNextTabAction, switchToPrevTabAction, showDictBarNamesAction, toggleMenuBarAction,
    lockPanelsAction, focusHeadwordsDlgAction, focusArticleViewAction, addAllTabToFavoritesAction;

  QAction useSmallIconsInToolbarsAction, useLargeIconsInToolbarsAction, useNormalIconsInToolbarsAction;

  /// "Custom icon size" submenu containing the live size slider. Its
  /// menuAction() participates in smallLargeIconGroup's exclusive selection.
  QMenu * customIconSizeMenu = nullptr;

  /// Debounces applyCustomIconSize() while the size slider is being dragged.
  QTimer customIconSizeApplyTimer;

  QActionGroup * smallLargeIconGroup = new QActionGroup( this );

  QAction stopAudioAction;
  QToolBar * navToolbar;
  MainStatusBar * mainStatusBar;
  QAction *navBack, *navForward, *navPronounce, *enableScanningAction;
  QShortcut * pronounceShortcut = nullptr;
  QAction * beforeOptionsSeparator;
  QAction *zoomIn, *zoomOut, *zoomBase;
  QAction *addToFavorites, *beforeAddToFavoritesSeparator;
  QMenu trayIconMenu;

  /// Dynamically added Help menu action advertising a new release; null when there is none.
  QAction * newReleaseAction = nullptr;

  /// Download page URL of the release advertised via tray notification, empty when there is none.
  QString releaseNotificationUrl;

  /// True while the currently displayed tray balloon is the new-release notice.
  bool releaseNoticeShown = false;
#ifdef Q_OS_MACOS
  QMenu dockMenu; // Separate menu for macOS Dock
#endif
  QMenu * tabMenu;
  QAction * openInExternalBrowserAction;
  QAction * menuButtonAction;
  QToolButton * menuButton;
  QAction * searchModeAction = nullptr;
  QMenu * searchModeMenu     = nullptr;
  MRUQMenu * tabListMenu;
  //List that contains indexes of tabs arranged in a most-recently-used order
  QList< QWidget * > mruList;
  QToolButton addTab, *tabListButton;
  Config::Class & cfg;
  History history;
  DictionaryBar dictionaryBar;
  vector< sptr< Dictionary::Class > > dictionaries;
  QMap< std::string, sptr< Dictionary::Class > > dictMap;
  /// Here we store unmuted dictionaries when the dictionary bar is active
  vector< sptr< Dictionary::Class > > dictionariesUnmuted;
  Instances::Groups groupInstances;
  ArticleMaker articleMaker;
  ArticleNetworkAccessManager articleNetMgr;
  QNetworkAccessManager dictNetMgr; // We give dictionaries a separate manager,
                                    // since their requests can be destroyed
                                    // in a separate thread
  AudioPlayerFactory audioPlayerFactory;

  //current active translateLine;
  QLineEdit * translateLine;

  WordFinder wordFinder;

  ScanPopup * scanPopup = nullptr;

  //only used once, when used ,reset to empty.
  QString consoleWindowOnce;

  sptr< HotkeyWrapper > hotkeyWrapper;

  sptr< QPrinter > printer; // The printer we use for all printing operations

  bool wordListSelChanged;

  bool wasMaximized; // Window state before minimization

  bool isQuitting = false;

  // Whether the saved dock widget sizes have already been applied.
  bool dockSizesApplied = false;

  // Guards updateAppearances() against synchronous re-entry via ThemeChange.
  bool updatingAppearances = false;

  // Names of the dock widgets whose saved sizes were restored in this session.
  // The configured values of the others must be kept as is on exit.
  QSet< QString > restoredDockNames;

  QPrinter & getPrinter(); // Creates a printer if it's not there and returns it

  DictHeadwords * headwordsDlg;

  FTS::FtsIndexing ftsIndexing;

  /// Background headword cache builder -- mirrors FtsIndexing for .hwcache files
  HeadwordCache::HeadwordIndexing headwordIndexing;

  QTimer ftsRestartTimer;       // Timer to delay FTS indexing restart after state change
  bool ftsStateChanged = false; // Track if FTS state was changed in DictInfo

  FTS::FullTextSearchDialog * ftsDlg;

  QIcon starIcon, blueStarIcon;

  LocalSchemeHandler * localSchemeHandler;
  ResourceSchemeHandler * resourceSchemeHandler;

  BaseClipboardListener * clipboardListener;

  // On Linux, this will be the style before getting overriden by custom styles
  // On macOS, this will be just Fusion.
  // On Windows, this will be the original style (e.g., "WindowsVista") saved at startup
  QString defaultInterfaceStyle;
  /// Ensures the scan popup is created and connected
  void ensureScanPopup();

#if defined( Q_OS_WIN )
  /// Sets window title bar to dark/light mode (Windows only)
  void setWindowTitleBarDark( bool dark );
#endif

  /// Applies Qt stylesheets, use Windows dark palette etc....
  void updateAppearances( const QString & addonStyle,
                          const QString & displayStyle,
                          Config::Dark darkMode,
                          const QString & interfaceStyle = QString() );

  /// Creates, destroys or otherwise updates tray icon, according to the
  /// current configuration and situation.
  void trayIconUpdateOrInit();

  void wheelEvent( QWheelEvent * ) override;
  void closeEvent( QCloseEvent * ) override;
  void hideEvent( QHideEvent * event ) override;
  void showEvent( QShowEvent * event ) override;

  void applyProxySettings();
  void makeDictionaries();
  void updateStatusLine();
  void updateGroupList( bool reload = true );

  void updatePronounceAvailability();

  /// Applies the configured pronounce shortcut (main window and popup).
  void applyPronounceShortcut();

  void updateBackForwardButtons();

  void updateWindowTitle();

  /// Updates word search request and active article view in response to
  /// muting or unmuting dictionaries, or showing/hiding dictionary bar.
  void applyMutedDictionariesState();

  /// Re-applies the dock widget sizes saved in the configuration, because
  /// QMainWindow::restoreState() does not restore them reliably.
  void applyDockWidgetSizes();

  /// Returns the size of the docking area occupied by the dock widget. For a tab
  /// group this includes the tab bar, which QMainWindow::resizeDocks() expects.
  QSize dockGroupSize( QDockWidget * dock ) const;

  bool eventFilter( QObject *, QEvent * ) override;

  /// Redraws palette-dependent decorations (the search-mode icon) on theme changes.
  void changeEvent( QEvent * ) override;

#if defined( Q_OS_WIN )
  /// Handle theme change events as fallback when colorSchemeChanged signal is not available
  bool event( QEvent * event ) override;
#endif

  /// Returns the reference to dictionaries stored in the currently active
  /// group, or to all dictionaries if there are no groups.
  const vector< sptr< Dictionary::Class > > & getActiveDicts();

  /// @param ensureShow only ensure the window will be shown and no "toggling"
  void toggleMainWindow( bool ensureShow );

  /// Creates hotkeyWrapper and hooks the currently set keys for it
  void installHotKeys();

  void applyZoomFactor();
  void adjustCurrentZoomFactor();

  void mousePressEvent( QMouseEvent * event ) override;


  /// Handles backward and forward mouse buttons and
  /// returns true if the event is handled.
  bool handleBackForwardMouseButtons( QMouseEvent * ev );

  ArticleView * getCurrentArticleView();
  ArticleView * getFirstNonWebSiteArticleView();
  void ctrlTabPressed();

  void respondToTranslationRequest( const QString & word,
                                    bool checkModifiers,
                                    const QString & scrollTo = QString(),
                                    bool focus               = true,
                                    bool newTab              = false );

  void updateSuggestionList();
  void updateSuggestionList( const QString & text );

  /// Builds the search-mode menu and attaches its action to both search boxes.
  void setupSearchModeMenu();
  /// Syncs the mode action's tooltip and the checked menu item with the config.
  void updateSearchModeAction();

  enum TranslateBoxPopup {
    NoPopupChange,
    EnablePopup,
    DisablePopup
  };


  /// Change the text of translateLine (Input line in the dock) or TranslateBox (Input line in toolbar)
  void setInputLineText( QString text, WildcardPolicy wildcardPolicy, TranslateBoxPopup popupAction );

  void changeWebEngineViewFont() const;

  void errorMessageOnStatusBar( const QString & errStr );
  int getIconSize();
  DictionaryBar::IconSize getIconSizeLogical();

  /// Switches to the custom toolbar icon size mode and applies
  /// cfg.customToolbarsIconSize to all toolbars.
  void applyCustomIconSize();


  bool updateFavIcon( const QString & word );

private slots:
  void updateFavIconSlot();

#ifdef Q_OS_MACOS
  /// Handle macOS Dock icon click when application becomes active
  void handleApplicationStateChanged( Qt::ApplicationState state );
#endif

  /// Try check new release, notify the user non-intrusively, and update the check time
  void checkNewRelease();

  /// Handle click on a tray balloon message (e.g. open the new release download page)
  void trayMessageClicked();

  /// Open the download page of the advertised new release
  void openNewReleasePage();

  /// Show the new-release notice in the Help menu, optionally badge the menu
  /// title, and optionally pop a tray balloon. Used by the check flow and startup restore.
  void advertiseNewRelease( const QString & version, const QString & url, bool notifyViaTray, bool showBadge );

  /// Show/hide the red-dot badge on the Help menu title (ignored on macOS native menus)
  void updateHelpMenuBadge( bool show );

  void hotKeyActivated( int );

  void updateFoundInDictsList();

  /// Receive click on "Found in:" pane
  void foundDictsPaneClicked( QListWidgetItem * item );

  /// Receive right click on "Found in:" pane
  void foundDictsContextMenuRequested( const QPoint & pos );

  void showDictionaryInfo( const QString & id );

  void showDictionaryHeadwords( Dictionary::Class * dict );

  void openDictionaryFolder( const QString & id );

  void showFTSIndexingName( const QString & name );
  void showHeadwordsCacheIndexingName( const QString & name );
  void showHeadwordsXapianIndexingName( const QString & name );
  void openWebsiteInNewTab( QString name, QString url, QString dictId, bool isPopup, QString word = QString() );

  void handleAddToFavoritesButton();

  void addCurrentTabToFavorites();

  void addAllTabsToFavorites();

  // Executed in response to a user click on an 'add tab' tool button
  void addNewTab();
  // Executed in response to a user click on an 'close' button on a tab
  void tabCloseRequested( int );
  // Closes current tab.
  void closeCurrentTab();
  void closeAllTabs();
  void closeRestTabs();
  void switchToNextTab();
  void switchToPrevTab();

  // Handling of active tab list
  void createTabList();
  void fillWindowsMenu();
  void switchToWindow( QAction * act );

  /// Triggered by the actions in the nav toolbar
  void backClicked();
  void forwardClicked();

  /// ArticleView's title has changed
  void titleChanged( ArticleView *, const QString & );
  /// ArticleView's icon has changed
  void iconChanged( ArticleView *, const QIcon & );

  void pageLoaded( ArticleView * );
  void tabSwitched( int );
  void tabMenuRequested( QPoint pos );
  void openCurrentTabInExternalBrowser();

  void dictionaryBarToggled( bool checked );

  void zoomin();
  void zoomout();
  void unzoom();

  void scaleArticlesByCurrentZoomFactor();

  /// If editDictionaryGroup is specified, the dialog positions on that group
  /// initially.
  void editDictionaries( unsigned editDictionaryGroup = GroupId::NoGroupId );
  /// Edits current group when triggered from the dictionary bar.
  void editCurrentGroup();
  void editPreferences();

  /// Handles native actions requested from internal pages (welcome page).
  void handleNativeAction( const QString & action );

  void currentGroupChanged( int );
  void translateInputChanged( const QString & );
  void translateInputFinished( bool checkModifiers );

  /// Closes any opened search in the article view, and focuses the translateLine/close main window to tray.
  void handleEsc();

  /// Gives the keyboard focus to the translateLine and selects all the text
  /// it has.
  void focusTranslateLine();

  void wordListItemActivated( QListWidgetItem * );
  void wordListSelectionChanged();

  void dictsListItemActivated( QListWidgetItem * ); // Not used but keep method declaration
  void dictsListSelectionChanged();                 // Not used but keep method declaration

  void jumpToDictionary( QListWidgetItem *, bool force = false );

  void showDictsPane();
  void dictsPaneVisibilityChanged( bool );

  /// Creates a new tab, which is to be populated then with some content.
  ArticleView * createNewTab( bool switchToIt, const QString & name );

  ArticleView * findArticleViewByDictId( const QString & dictId );

  void openLinkInNewTab( const QUrl &, const QUrl &, const QString &, const Contexts & contexts );
  void showDefinitionInNewTab( const QString & word,
                               unsigned group,
                               const QString & fromArticle,
                               const Contexts & contexts );
  void typingEvent( const QString & );

  void activeArticleChanged( const ArticleView *, const QString & id );

  void mutedDictionariesChanged();

  void showTranslationFor( const QString &, unsigned inGroup = 0, const QString & scrollTo = QString() );

  void showTranslationForDicts( const QString &,
                                const QStringList & dictIDs,
                                const QString & searchRegExp,
                                bool ignoreDiacritics );

  void showHistoryItem( const QString & );

  void trayIconActivated( QSystemTrayIcon::ActivationReason );

  void setAutostart( bool );

  void visitHomepage();
  void visitForum();
  void openConfigFolder();
  void openLogFile();
  void showAbout();

  void showDictBarNamesTriggered();
  void iconSizeActionTriggered( QAction * action );
  void toggleMenuBarTriggered( bool announce = true );

  void on_clearHistory_triggered();
  void on_clearFavorites_triggered();

  void on_newTab_triggered();

  void on_actionCloseToTray_triggered();

  void on_pageSetup_triggered();
  void on_printPreview_triggered();
  void on_print_triggered();
  void printPreviewPaintRequested( QPrinter * );

  void on_saveArticle_triggered();

  void on_rescanFiles_triggered();

  void toggle_favoritesPane();
  void toggle_historyPane(); // Toggling visibility
  void on_exportHistory_triggered();
  void on_importHistory_triggered();
  void on_alwaysOnTop_triggered( bool checked );
  void focusWordList();

  void on_exportFavorites_triggered();
  void on_importFavorites_triggered();

  void onLockPanelsToggled( bool locked );

  void updateSearchPaneAndBar( bool searchInDock );

  void updateFavoritesMenu();
  void updateHistoryMenu();

  /// Add word to history
  void addWordToHistory( const QString & word );
  /// Add word to history even if history is disabled in options
  void forceAddWordToHistory( const QString & word );


  void addBookmarkToFavorite( const QString & text );

  void sendWordToInputLine( const QString & word );

  void storeResourceSavePath( const QString & );

  void closeHeadwordsDialog();

  /// Handle translate selected text from ArticleView
  void handleTranslateSelectedText( const QString & word, const QUrl & url, const QString & currentArticle );

  void focusHeadwordsDialog();

  void focusArticleView();
  void stopAudio();

  void proxyAuthentication( const QNetworkProxy & proxy, QAuthenticator * authenticator );

  void showFullTextSearchDialog();
  void closeFullTextSearchDialog();

  void clipboardChange( QClipboard::Mode m );

  void inspectElement( QWebEnginePage * );
  void prefixMatchUpdated();
  void prefixMatchFinished();
  void updateMatchResults( bool finished );
  void refreshTranslateLine();
  void refreshAppearances();
  void handleDownloadRequested( QWebEngineDownloadRequest * download );
signals:
  /// Retranslate Ctrl(Shift) + Click on dictionary pane to dictionary toolbar
  void clickOnDictPane( const QString & id );

  /// Set group for popup window
  void setPopupGroupByName( const QString & name );
};
