/* This file is (c) 2008-2012 Konstantin Isakov <ikm@goldendict.org>
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#include "edit_sources_models.hh"
#include "httpserviceedit.hh"
#include "globalbroadcaster.hh"
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QMenu>
#include <QMessageBox>
#include <QSaveFile>
#include <QSet>
#include <QStandardItemModel>
#include <QStyleHints>
#include <QUrl>

namespace {

// Inline scripts longer than this are externalized to websites/script/<id>_<hash>.js
constexpr qsizetype websiteScriptExternalizeThreshold = 2048;

QString webSiteScriptDirPath()
{
  return QDir( Config::getConfigDir() ).filePath( "websites/script" );
}

// Resolve a script config value as a file path (relative to the config dir or
// absolute). Returns the absolute path when the file exists, otherwise empty.
QString resolveWebSiteScriptFile( const QString & scriptValue )
{
  if ( scriptValue.isEmpty() ) {
    return {};
  }
  QFileInfo info( scriptValue );
  if ( info.isRelative() ) {
    info.setFile( QDir( Config::getConfigDir() ), scriptValue );
  }
  return info.isFile() ? info.absoluteFilePath() : QString();
}

// True when targetPath is already owned by another website row pointing at
// the same script file.
bool webSiteScriptTargetTaken( const Config::WebSites & sites, int row, const QString & targetPath )
{
  const QFileInfo target( targetPath );
  for ( int i = 0; i < sites.size(); ++i ) {
    if ( i == row ) {
      continue;
    }
    const QString other = resolveWebSiteScriptFile( sites[ i ].script );
    if ( !other.isEmpty() && QFileInfo( other ).absoluteFilePath() == target.absoluteFilePath() ) {
      return true;
    }
  }
  return false;
}

// Script file name for a website row: websites/script/<id>_<hash8>.js, where
// <hash8> is derived from the script content so the name is stable regardless
// of row order.
QString webSiteScriptFileName( const QString & rowId, const QString & content )
{
  const QByteArray hash = QCryptographicHash::hash( content.toUtf8(), QCryptographicHash::Sha1 ).toHex().left( 8 );
  return rowId + "_" + QString::fromLatin1( hash ) + ".js";
}

// Ownership list of files created by automatic externalization. Only these
// are candidates for orphan cleanup; manually created files and explicit
// exports are never touched.
QString generatedScriptListPath()
{
  return QDir( webSiteScriptDirPath() ).filePath( "generated.txt" );
}

QSet< QString > readOwnedScriptFiles()
{
  QFile listFile( generatedScriptListPath() );
  QSet< QString > owned;
  if ( listFile.open( QIODevice::ReadOnly | QIODevice::Text ) ) {
    const QStringList lines = QString::fromUtf8( listFile.readAll() ).split( '\n', Qt::SkipEmptyParts );
    for ( const QString & line : lines ) {
      const QString name = line.trimmed();
      if ( !name.isEmpty() ) {
        owned.insert( name );
      }
    }
  }
  return owned;
}

void writeOwnedScriptFiles( const QSet< QString > & owned )
{
  QFile listFile( generatedScriptListPath() );
  if ( listFile.open( QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text ) ) {
    const QStringList names = QStringList( owned.begin(), owned.end() );
    listFile.write( names.join( QStringLiteral( "\n" ) ).toUtf8() );
  }
}

void addOwnedScriptFile( const QString & fileName )
{
  QSet< QString > owned = readOwnedScriptFiles();
  if ( !owned.contains( fileName ) ) {
    owned.insert( fileName );
    writeOwnedScriptFiles( owned );
  }
}

// Canonical path of a file, falling back to the absolute path when the file
// does not exist (canonicalFilePath() returns an empty string then).
QString canonicalOrAbsolute( const QFileInfo & info )
{
  const QString canonical = info.canonicalFilePath();
  return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

void cleanupWebSiteScriptFiles( const Config::WebSites & sites )
{
  QDir scriptDir( webSiteScriptDirPath() );
  if ( !scriptDir.exists() ) {
    return;
  }

  // Collect the script files referenced by the accepted config. Canonical
  // paths resolve symbolic links, so a link and its target compare equal.
  QSet< QString > referenced;
  for ( const auto & site : sites ) {
    const QString resolved = resolveWebSiteScriptFile( site.script );
    if ( !resolved.isEmpty() ) {
      referenced.insert( canonicalOrAbsolute( QFileInfo( resolved ) ) );
    }
  }

  // Remove owned files that are no longer referenced by the accepted config.
  // Iterate over a snapshot: the set is modified during the loop.
  QSet< QString > owned               = readOwnedScriptFiles();
  const QSet< QString > ownedSnapshot = owned;
  bool listChanged                    = false;
  for ( const QString & name : ownedSnapshot ) {
    const QFileInfo f( scriptDir.filePath( name ) );
    if ( !f.exists() ) {
      owned.remove( name );
      listChanged = true;
      continue;
    }
    if ( referenced.contains( canonicalOrAbsolute( f ) ) ) {
      continue;
    }
    if ( QFile::remove( f.absoluteFilePath() ) ) {
      owned.remove( name );
      listChanged = true;
    }
  }

  if ( listChanged ) {
    writeOwnedScriptFiles( owned );
  }
}

} // namespace

#ifdef MAKE_CHINESE_CONVERSION_SUPPORT
  #include "chineseconversion.hh"
#endif


Sources::Sources( QWidget * parent, const Config::Class & cfg ):
  QWidget( parent ),
#ifdef MAKE_CHINESE_CONVERSION_SUPPORT
  chineseConversion( new ChineseConversion( this, cfg.transliteration.chinese ) ),
#endif
#ifdef TTS_SUPPORT
  textToSpeechSource( nullptr ),
#endif
  itemDelegate( new QItemDelegate( this ) ),
  itemEditorFactory( new QItemEditorFactory() ),
  httpServiceDelegate( new QItemDelegate( this ) ),
  httpServiceEditorFactory( new QItemEditorFactory() ),
  mediawikisModel( this, cfg.mediawikis ),
  webSitesModel( this, cfg.webSites ),
  dictServersModel( this, cfg.dictServers ),
  programsModel( this, cfg.programs ),
  httpServicesModel( this, cfg.httpServices ),
  pathsModel( this, cfg.paths ),
  soundDirsModel( this, cfg.soundDirs ),
  hunspellDictsModel( this, cfg.hunspell )
{
  ui.setupUi( this );

  const Config::Hunspell & hunspell   = cfg.hunspell;
  const Config::Transliteration & trs = cfg.transliteration;

  const Config::Lingua & lingua = cfg.lingua;
  const Config::Forvo & forvo   = cfg.forvo;

  // itemEditorFactory owns the ProgramTypeEditor
  itemEditorFactory->registerEditor( QMetaType::Int, new QStandardItemEditorCreator< ProgramTypeEditor >() );

  itemDelegate->setItemEditorFactory( itemEditorFactory.get() );

  // httpServiceEditorFactory owns the HttpServiceTypeEditor
  httpServiceEditorFactory->registerEditor( QMetaType::Int, new QStandardItemEditorCreator< HttpServiceTypeEditor >() );

  httpServiceDelegate->setItemEditorFactory( httpServiceEditorFactory.get() );

  ui.mediaWikis->setTabKeyNavigation( true );
  ui.mediaWikis->setModel( &mediawikisModel );
  ui.mediaWikis->resizeColumnToContents( 0 );
  ui.mediaWikis->resizeColumnToContents( 1 );
  ui.mediaWikis->resizeColumnToContents( 2 );
  ui.mediaWikis->resizeColumnToContents( 3 );
  ui.mediaWikis->resizeColumnToContents( 4 );
  ui.mediaWikis->setSelectionMode( QAbstractItemView::ExtendedSelection );
  ui.mediaWikis->setSelectionBehavior( QAbstractItemView::SelectRows );

  ui.webSites->setTabKeyNavigation( true );
  ui.webSites->setModel( &webSitesModel );
  ui.webSites->resizeColumnToContents( 0 );
  ui.webSites->resizeColumnToContents( 1 );
  ui.webSites->resizeColumnToContents( 2 );
  ui.webSites->resizeColumnToContents( 3 );
  ui.webSites->resizeColumnToContents( 4 );
  ui.webSites->setContextMenuPolicy( Qt::CustomContextMenu );
  connect( ui.webSites, &QWidget::customContextMenuRequested, this, &Sources::webSitesContextMenu );

  ui.dictServers->setTabKeyNavigation( true );
  ui.dictServers->setModel( &dictServersModel );
  ui.dictServers->resizeColumnToContents( 0 );
  ui.dictServers->resizeColumnToContents( 1 );
  ui.dictServers->resizeColumnToContents( 2 );
  ui.dictServers->resizeColumnToContents( 3 );
  ui.dictServers->resizeColumnToContents( 4 );
  ui.dictServers->resizeColumnToContents( 5 );
  ui.dictServers->setSelectionMode( QAbstractItemView::ExtendedSelection );
  ui.dictServers->setSelectionBehavior( QAbstractItemView::SelectRows );

  ui.programs->setTabKeyNavigation( true );
  ui.programs->setModel( &programsModel );
  ui.programs->resizeColumnToContents( 0 );
  // Make sure this thing will be large enough
  ui.programs->setColumnWidth(
    1,
    QFontMetrics( QFont() ).horizontalAdvance( ProgramTypeEditor::getNameForType( Config::Program::PrefixMatch ) )
      + 16 );
  ui.programs->resizeColumnToContents( 2 );
  ui.programs->resizeColumnToContents( 3 );
  ui.programs->resizeColumnToContents( 4 );
  ui.programs->setItemDelegate( itemDelegate );
  ui.programs->setSelectionMode( QAbstractItemView::ExtendedSelection );
  ui.programs->setSelectionBehavior( QAbstractItemView::SelectRows );

  ui.httpServices->setTabKeyNavigation( true );
  ui.httpServices->setModel( &httpServicesModel );
  ui.httpServices->resizeColumnToContents( 0 );
  ui.httpServices->setColumnWidth(
    1,
    QFontMetrics( QFont() ).horizontalAdvance( HttpServiceTypeEditor::getNameForType( Config::HttpService::Audio ) )
      + 16 );
  ui.httpServices->resizeColumnToContents( 2 );
  ui.httpServices->resizeColumnToContents( 3 );
  ui.httpServices->resizeColumnToContents( 4 );
  ui.httpServices->setItemDelegate( httpServiceDelegate );
  ui.httpServices->setSelectionMode( QAbstractItemView::ExtendedSelection );
  ui.httpServices->setSelectionBehavior( QAbstractItemView::SelectRows );

  ui.paths->setTabKeyNavigation( true );
  ui.paths->setModel( &pathsModel );
  ui.paths->setSelectionMode( QAbstractItemView::ExtendedSelection );
  ui.paths->setSelectionBehavior( QAbstractItemView::SelectRows );

  fitPathsColumns();

  ui.soundDirs->setTabKeyNavigation( true );
  ui.soundDirs->setModel( &soundDirsModel );
  ui.soundDirs->setSelectionMode( QAbstractItemView::ExtendedSelection );
  ui.soundDirs->setSelectionBehavior( QAbstractItemView::SelectRows );

  fitSoundDirsColumns();

  ui.hunspellPath->setText( hunspell.dictionariesPath );
  ui.hunspellDictionaries->setTabKeyNavigation( true );
  ui.hunspellDictionaries->setModel( &hunspellDictsModel );

  fitHunspellDictsColumns();

  ui.enableRussianTransliteration->setChecked( trs.enableRussianTransliteration );
  ui.enableGermanTransliteration->setChecked( trs.enableGermanTransliteration );
  ui.enableGreekTransliteration->setChecked( trs.enableGreekTransliteration );
  ui.enableBelarusianTransliteration->setChecked( trs.enableBelarusianTransliteration );

#ifdef MAKE_CHINESE_CONVERSION_SUPPORT
  ui.transliterationLayout->addWidget( chineseConversion );
  ui.transliterationLayout->addItem( new QSpacerItem( 20, 40, QSizePolicy::Minimum, QSizePolicy::Expanding ) );
#endif

  ui.enableRomaji->setChecked( trs.romaji.enable );
  ui.enableHiragana->setChecked( trs.romaji.enableHiragana );
  ui.enableKatakana->setChecked( trs.romaji.enableKatakana );

  ui.enableCustomTransliteration->setChecked( trs.customTrans.enable );
  ui.customTransliteration->setPlainText( trs.customTrans.context );

  ui.linguaEnabled->setChecked( lingua.enable );
  ui.linguaLangCode->setText( lingua.languageCodes );

  ui.forvoEnabled->setChecked( forvo.enable );
  ui.forvoApiKey->setText( forvo.apiKey );
  ui.forvoLanguageCodes->setText( forvo.languageCodes );

  // Text to speech
#ifdef TTS_SUPPORT
  if ( !cfg.notts ) {
    textToSpeechSource = new TextToSpeechSource( this, cfg.voiceEngines );
    ui.tabWidget->addTab( textToSpeechSource, QIcon( ":/icons/text2speech.svg" ), tr( "Text to Speech" ) );
  }
#endif
}

void Sources::fitPathsColumns()
{
  ui.paths->resizeColumnToContents( 0 );
  ui.paths->resizeColumnToContents( 1 );
}

void Sources::fitSoundDirsColumns()
{
  ui.soundDirs->resizeColumnToContents( 0 );
  ui.soundDirs->resizeColumnToContents( 1 );
  ui.soundDirs->resizeColumnToContents( 2 );
}

void Sources::fitHunspellDictsColumns()
{
  ui.hunspellDictionaries->resizeColumnToContents( 0 );
  ui.hunspellDictionaries->resizeColumnToContents( 1 );
}

void Sources::on_addPath_clicked()
{
  QString dir = QFileDialog::getExistingDirectory( this, tr( "Choose a directory" ) );

  if ( !dir.isEmpty() ) {
    pathsModel.addNewPath( dir );
    fitPathsColumns();
  }
}

void Sources::on_removePath_clicked()
{
  QModelIndexList selected = ui.paths->selectionModel()->selectedRows();

  if ( selected.isEmpty() ) {
    return;
  }

  if ( QMessageBox::question( this,
                              tr( "Confirm removal" ),
                              tr( "Remove selected directories from the list?" ),
                              QMessageBox::StandardButtons( QMessageBox::Ok | QMessageBox::Cancel ) )
       != QMessageBox::Ok ) {
    return;
  }

  pathsModel.remove( selected );

  fitPathsColumns();
}

void Sources::on_addSoundDir_clicked()
{
  QString dir = QFileDialog::getExistingDirectory( this, tr( "Choose a directory" ) );

  if ( !dir.isEmpty() ) {
    soundDirsModel.addNewSoundDir( dir, QDir( dir ).dirName() );
    fitSoundDirsColumns();
  }
}

void Sources::on_removeSoundDir_clicked()
{
  QModelIndexList selected = ui.soundDirs->selectionModel()->selectedRows();
  if ( selected.isEmpty() ) {
    return;
  }

  if ( QMessageBox::question( this,
                              tr( "Confirm removal" ),
                              tr( "Remove %1 directories from the list?" ).arg( selected.size() ),
                              QMessageBox::Ok | QMessageBox::Cancel )
       != QMessageBox::Ok ) {
    return;
  }
  soundDirsModel.removeSoundDirs( selected );
  fitSoundDirsColumns();
}

void Sources::on_changeHunspellPath_clicked()
{
  QString dir = QFileDialog::getExistingDirectory( this, tr( "Choose a directory" ) );

  if ( !dir.isEmpty() ) {
    ui.hunspellPath->setText( dir );
    hunspellDictsModel.changePath( dir );
    fitHunspellDictsColumns();
  }
}

void Sources::on_addMediaWiki_clicked()
{
  mediawikisModel.addNewWiki();
  QModelIndex result = mediawikisModel.index( mediawikisModel.rowCount( QModelIndex() ) - 1, 1, QModelIndex() );

  ui.mediaWikis->scrollTo( result );
  //ui.mediaWikis->setCurrentIndex( result );
  ui.mediaWikis->edit( result );
}

void Sources::on_removeMediaWiki_clicked()
{
  QModelIndexList selected = ui.mediaWikis->selectionModel()->selectedRows();
  if ( selected.isEmpty() ) {
    return;
  }

  if ( QMessageBox::question( this,
                              tr( "Confirm removal" ),
                              tr( "Remove %1 sites from the list?" ).arg( selected.size() ),
                              QMessageBox::Ok | QMessageBox::Cancel )
       != QMessageBox::Ok ) {
    return;
  }

  mediawikisModel.remove( selected );
}

void Sources::on_addWebSite_clicked()
{
  webSitesModel.addNewSite();

  // Scroll to the newly added row and enter edit mode
  QModelIndex result = webSitesModel.index( webSitesModel.rowCount( QModelIndex() ) - 1, 1, QModelIndex() );
  ui.webSites->scrollTo( result );
  ui.webSites->edit( result );
}

void Sources::on_removeWebSite_clicked()
{
  QModelIndexList selected = ui.webSites->selectionModel()->selectedRows();
  if ( selected.isEmpty() ) {
    return;
  }

  if ( QMessageBox::question( this,
                              tr( "Confirm removal" ),
                              tr( "Remove %1 sites from the list?" ).arg( selected.size() ),
                              QMessageBox::Ok | QMessageBox::Cancel )
       != QMessageBox::Ok ) {
    return;
  }

  webSitesModel.remove( selected );
}

void Sources::webSitesContextMenu( const QPoint & pos )
{
  QModelIndex index = ui.webSites->indexAt( pos );
  if ( !index.isValid() ) {
    return;
  }
  index = index.siblingAtColumn( 4 );

  const QString script     = webSitesModel.data( index, Qt::DisplayRole ).toString();
  const QString scriptFile = resolveWebSiteScriptFile( script );

  QMenu menu( ui.webSites );
  QAction * exportAction = menu.addAction( tr( "Export script to file..." ) );
  // Disabled when the value is a reference to an existing file.
  exportAction->setEnabled( !script.isEmpty() && scriptFile.isEmpty() );
  QAction * openAction = menu.addAction( tr( "Open script folder" ) );
  openAction->setEnabled( !scriptFile.isEmpty() );

  QAction * action = menu.exec( ui.webSites->viewport()->mapToGlobal( pos ) );

  if ( action == exportAction ) {
    // Make sure the directory exists so the file dialog starts in it.
    QDir scriptDir( webSiteScriptDirPath() );
    if ( !scriptDir.exists() ) {
      QDir().mkpath( scriptDir.absolutePath() );
    }

    const auto & sites = webSitesModel.getCurrentWebSites();
    QString fileName =
      QFileDialog::getSaveFileName( this,
                                    tr( "Export script to file" ),
                                    scriptDir.filePath( webSiteScriptFileName( sites[ index.row() ].id, script ) ),
                                    tr( "JavaScript (*.js)" ) );
    if ( fileName.isEmpty() ) {
      return;
    }

    // Write right away with an atomic save so the file can be opened
    // afterwards; on failure keep the inline content.
    const QString targetPath = QFileInfo( fileName ).absoluteFilePath();

    // Let the user decide when the file is referenced by another website row.
    QString ownerName;
    for ( int i = 0; i < sites.size(); ++i ) {
      if ( i == index.row() ) {
        continue;
      }
      const QString other = resolveWebSiteScriptFile( sites[ i ].script );
      if ( !other.isEmpty() && QFileInfo( other ).absoluteFilePath() == targetPath ) {
        ownerName = sites[ i ].name;
        break;
      }
    }
    if ( !ownerName.isEmpty()
         && QMessageBox::question( this,
                                   tr( "Export script to file" ),
                                   tr( "The file is already used by website \"%1\". Overwrite it?" ).arg( ownerName ),
                                   QMessageBox::Ok | QMessageBox::Cancel )
           != QMessageBox::Ok ) {
      return;
    }

    QSaveFile file( targetPath );
    if ( !file.open( QIODevice::WriteOnly ) || file.write( script.toUtf8() ) != script.toUtf8().size()
         || !file.commit() ) {
      QMessageBox::warning( this, tr( "Export script to file" ), tr( "Failed to write file: %1" ).arg( fileName ) );
      return;
    }

    // Store relative to the config dir when possible, otherwise the absolute path.
    QString stored = QDir( Config::getConfigDir() ).relativeFilePath( fileName );
    if ( stored.startsWith( ".." ) ) {
      stored = fileName;
    }
    webSitesModel.setData( index, stored, Qt::EditRole );
  }
  else if ( action == openAction ) {
    // Open the containing folder instead of the file itself: on Windows, .js
    // files are executed by Windows Script Host via the default handler.
    QDesktopServices::openUrl( QUrl::fromLocalFile( QFileInfo( scriptFile ).absolutePath() ) );
  }
}

void Sources::cleanupWebSiteScripts( const Config::WebSites & sites )
{
  cleanupWebSiteScriptFiles( sites );
}

void Sources::on_addDictServer_clicked()
{
  dictServersModel.addNewServer();

  QModelIndex result = dictServersModel.index( dictServersModel.rowCount( QModelIndex() ) - 1, 1, QModelIndex() );

  ui.dictServers->scrollTo( result );
  ui.dictServers->edit( result );
}

void Sources::on_removeDictServer_clicked()
{
  QModelIndexList selected = ui.dictServers->selectionModel()->selectedRows();
  if ( selected.isEmpty() ) {
    return;
  }

  if ( QMessageBox::question( this,
                              tr( "Confirm removal" ),
                              tr( "Remove %1 servers from the list?" ).arg( selected.size() ),
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No )
       != QMessageBox::Yes ) {
    return;
  }

  dictServersModel.remove( selected );
}

void Sources::on_addProgram_clicked()
{
  programsModel.addNewProgram();

  QModelIndex result = programsModel.index( programsModel.rowCount( QModelIndex() ) - 1, 1, QModelIndex() );

  ui.programs->scrollTo( result );
  ui.programs->edit( result );
}

void Sources::on_removeProgram_clicked()
{
  QModelIndexList selected = ui.programs->selectionModel()->selectedRows();
  if ( selected.isEmpty() ) {
    return;
  }

  QString message = tr( "Remove %1 programs from the list?" ).arg( selected.size() );

  if ( QMessageBox::question( this,
                              tr( "Confirm removal" ),
                              message,
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No )
       != QMessageBox::Yes ) {
    return;
  }

  programsModel.remove( selected );
}

void Sources::on_addHttpService_clicked()
{
  Config::HttpService s;
  s.enabled     = true;
  s.id          = Dictionary::generateRandomDictionaryId();
  s.type        = Config::HttpService::Audio;
  s.method      = "GET";
  s.urlTemplate = "https://";

  HttpServiceEditor editor( this, s );

  if ( editor.exec() != QDialog::Accepted ) {
    // Nothing is inserted so a cancelled edit leaves no placeholder row.
    return;
  }

  s = editor.getService();
  httpServicesModel.addService( s );

  QModelIndex result = httpServicesModel.index( httpServicesModel.rowCount( QModelIndex() ) - 1, 2, QModelIndex() );

  ui.httpServices->scrollTo( result );
  ui.httpServices->setCurrentIndex( result );
}

void Sources::on_editHttpService_clicked()
{
  QModelIndexList selected = ui.httpServices->selectionModel()->selectedRows();

  if ( selected.isEmpty() ) {
    return;
  }

  editHttpServiceAt( selected.first() );
}

void Sources::on_removeHttpService_clicked()
{
  QModelIndexList selected = ui.httpServices->selectionModel()->selectedRows();

  if ( selected.isEmpty() ) {
    return;
  }

  QString message = tr( "Remove %1 services from the list?" ).arg( selected.size() );

  if ( QMessageBox::question( this,
                              tr( "Confirm removal" ),
                              message,
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No )
       != QMessageBox::Yes ) {
    return;
  }

  httpServicesModel.remove( selected );
}

void Sources::editHttpServiceAt( const QModelIndex & index )
{
  if ( !index.isValid() ) {
    return;
  }

  Config::HttpService & service = httpServicesModel.serviceAt( index.row() );

  HttpServiceEditor editor( this, service );

  if ( editor.exec() == QDialog::Accepted ) {
    service = editor.getService();
    httpServicesModel.dataChanged( httpServicesModel.index( index.row(), 0 ),
                                   httpServicesModel.index( index.row(), 4 ) );
  }
}

#ifdef TTS_SUPPORT
Config::VoiceEngines Sources::getVoiceEngines() const
{
  if ( !textToSpeechSource )
    return Config::VoiceEngines();
  return textToSpeechSource->getVoiceEnginesModel().getCurrentVoiceEngines();
}
#endif

Config::Hunspell Sources::getHunspell() const
{
  Config::Hunspell h;

  h.dictionariesPath    = ui.hunspellPath->text();
  h.enabledDictionaries = hunspellDictsModel.getEnabledDictionaries();

  return h;
}

Config::Transliteration Sources::getTransliteration() const
{
  Config::Transliteration tr;

  tr.enableRussianTransliteration    = ui.enableRussianTransliteration->isChecked();
  tr.enableGermanTransliteration     = ui.enableGermanTransliteration->isChecked();
  tr.enableGreekTransliteration      = ui.enableGreekTransliteration->isChecked();
  tr.enableBelarusianTransliteration = ui.enableBelarusianTransliteration->isChecked();
#ifdef MAKE_CHINESE_CONVERSION_SUPPORT
  chineseConversion->getConfig( tr.chinese );
#endif
  tr.romaji.enable         = ui.enableRomaji->isChecked();
  tr.romaji.enableHiragana = ui.enableHiragana->isChecked();
  tr.romaji.enableKatakana = ui.enableKatakana->isChecked();

  tr.customTrans.enable  = ui.enableCustomTransliteration->isChecked();
  tr.customTrans.context = ui.customTransliteration->toPlainText();

  return tr;
}

Config::Lingua Sources::getLingua() const
{
  Config::Lingua lingua;

  lingua.enable        = ui.linguaEnabled->isChecked();
  lingua.languageCodes = ui.linguaLangCode->text();

  return lingua;
}


Config::Forvo Sources::getForvo() const
{
  Config::Forvo forvo;

  forvo.enable        = ui.forvoEnabled->isChecked();
  forvo.apiKey        = ui.forvoApiKey->text();
  forvo.languageCodes = ui.forvoLanguageCodes->text();

  return forvo;
}

////////// MediaWikisModel

MediaWikisModel::MediaWikisModel( QWidget * parent, const Config::MediaWikis & mediawikis_ ):
  QAbstractTableModel( parent ),
  mediawikis( mediawikis_ )
{
}
void MediaWikisModel::removeWiki( int index )
{
  beginRemoveRows( QModelIndex(), index, index );
  mediawikis.erase( mediawikis.begin() + index );
  endRemoveRows();
}

void MediaWikisModel::addNewWiki()
{
  Config::MediaWiki w;

  w.enabled = false;

  w.id = Dictionary::generateRandomDictionaryId();

  w.url = "http://";

  w.lang = "";

  beginInsertRows( QModelIndex(), mediawikis.size(), mediawikis.size() );
  mediawikis.push_back( w );
  endInsertRows();
}

void MediaWikisModel::remove( const QModelIndexList & indexes )
{
  beginResetModel();
  QList< qsizetype > rows;
  rows.reserve( indexes.size() );

  for ( auto & i : std::as_const( indexes ) ) {
    rows.push_back( i.row() );
  }

  decltype( mediawikis ) newSoundDirs;
  for ( auto i = 0; i < mediawikis.size(); ++i ) {
    if ( !rows.contains( i ) ) {
      newSoundDirs.push_back( mediawikis[ i ] );
    }
  }
  mediawikis.swap( newSoundDirs );
  endResetModel();
}


Qt::ItemFlags MediaWikisModel::flags( const QModelIndex & index ) const
{
  Qt::ItemFlags result = QAbstractTableModel::flags( index );

  if ( index.isValid() ) {
    if ( !index.column() ) {
      result |= Qt::ItemIsUserCheckable;
    }
    else {
      result |= Qt::ItemIsEditable;
    }
  }

  return result;
}

int MediaWikisModel::rowCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return mediawikis.size();
  }
}

int MediaWikisModel::columnCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return 5;
  }
}

QVariant MediaWikisModel::headerData( int section, Qt::Orientation /*orientation*/, int role ) const
{
  if ( role == Qt::DisplayRole ) {
    switch ( section ) {
      case 0:
        return tr( "Enabled" );
      case 1:
        return tr( "Name" );
      case 2:
        return tr( "Address" );
      case 3:
        return tr( "Icon" );
      case 4:
        return tr( "Language Variant" );
      default:
        return QVariant();
    }
  }

  return QVariant();
}

QVariant MediaWikisModel::data( const QModelIndex & index, int role ) const
{
  if ( index.row() >= mediawikis.size() ) {
    return QVariant();
  }

  if ( role == Qt::DisplayRole || role == Qt::EditRole ) {
    switch ( index.column() ) {
      case 1:
        return mediawikis[ index.row() ].name;
      case 2:
        return mediawikis[ index.row() ].url;
      case 3:
        return mediawikis[ index.row() ].icon;
      case 4:
        return mediawikis[ index.row() ].lang;
      default:
        return QVariant();
    }
  }

  if ( role == Qt::CheckStateRole && !index.column() ) {
    return mediawikis[ index.row() ].enabled ? Qt::Checked : Qt::Unchecked;
  }

  return QVariant();
}

bool MediaWikisModel::setData( const QModelIndex & index, const QVariant & value, int role )
{
  if ( index.row() >= mediawikis.size() ) {
    return false;
  }

  if ( role == Qt::CheckStateRole && !index.column() ) {
    //qDebug( "type = %d", (int)value.type() );
    //qDebug( "value = %d", (int)value.toInt() );

    // XXX it seems to be always passing Int( 2 ) as a value, so we just toggle
    mediawikis[ index.row() ].enabled = !mediawikis[ index.row() ].enabled;

    dataChanged( index, index );
    return true;
  }

  if ( role == Qt::DisplayRole || role == Qt::EditRole ) {
    switch ( index.column() ) {
      case 1:
        mediawikis[ index.row() ].name = value.toString();
        dataChanged( index, index );
        return true;
      case 2:
        mediawikis[ index.row() ].url = value.toString();
        dataChanged( index, index );
        return true;
      case 3:
        mediawikis[ index.row() ].icon = value.toString();
        dataChanged( index, index );
        return true;
      case 4:
        mediawikis[ index.row() ].lang = value.toString();
        dataChanged( index, index );
        return true;
      default:
        return false;
    }
  }

  return false;
}


////////// WebSitesModel

WebSitesModel::WebSitesModel( QWidget * parent, const Config::WebSites & webSites_ ):
  QAbstractTableModel( parent ),
  webSites( webSites_ )
{
}
void WebSitesModel::removeSite( int index )
{
  beginRemoveRows( QModelIndex(), index, index );
  webSites.erase( webSites.begin() + index );
  endRemoveRows();
}

void WebSitesModel::addNewSite()
{
  Config::WebSite w;

  w.enabled = true;
  w.id      = Dictionary::generateRandomDictionaryId();
  w.url = "http://";

  beginInsertRows( QModelIndex(), webSites.size(), webSites.size() );
  webSites.push_back( w );
  endInsertRows();
}

void WebSitesModel::remove( const QModelIndexList & indexes )
{
  beginResetModel();
  QList< qsizetype > rows;
  rows.reserve( indexes.size() );

  for ( auto & i : std::as_const( indexes ) ) {
    rows.push_back( i.row() );
  }

  decltype( webSites ) newSoundDirs;
  for ( auto i = 0; i < webSites.size(); ++i ) {
    if ( !rows.contains( i ) ) {
      newSoundDirs.push_back( webSites[ i ] );
    }
  }
  webSites.swap( newSoundDirs );
  endResetModel();
}


Qt::ItemFlags WebSitesModel::flags( const QModelIndex & index ) const
{
  Qt::ItemFlags result = QAbstractTableModel::flags( index );

  if ( index.isValid() ) {
    if ( index.column() == 0 ) {
      result |= Qt::ItemIsUserCheckable;
    }
    else if ( index.column() == 4 ) { // Script column
      if ( GlobalBroadcaster::instance()->getPreference()->openWebsiteInNewTab ) {
        result |= Qt::ItemIsEditable;
      }
    }
    else {
      result |= Qt::ItemIsEditable;
    }
  }

  return result;
}

int WebSitesModel::rowCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return webSites.size();
  }
}

int WebSitesModel::columnCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return 5;
  }
}

QVariant WebSitesModel::headerData( int section, Qt::Orientation orientation, int role ) const
{
  // For vertical header, show row numbers
  if ( orientation == Qt::Vertical && role == Qt::DisplayRole ) {
    return section + 1; // Show 1-based row numbers
  }

  // For other vertical header roles or if it's horizontal header, continue processing
  if ( orientation == Qt::Vertical ) {
    return QVariant();
  }

  if ( role == Qt::ToolTipRole ) {
    switch ( section ) {
      case 3:
        return tr( "Icon file name. Relative to the config directory." );
      case 4:
        return tr(
          "Only available when opening websites in separate tabs. Can be a file path (relative to config directory or absolute) or direct script content. Long scripts are automatically saved to websites/script/<id>_<hash>.js and the config stores the file path instead." );
      default:
        return QVariant();
    }
  }

  if ( role == Qt::DisplayRole ) {
    switch ( section ) {
      case 0:
        return tr( "Enabled" );
      case 1:
        return tr( "Name" );
      case 2:
        return tr( "Address" );
      case 3:
        return tr( "Icon" );
      case 4:
        return tr( "Script" );
      default:
        return QVariant();
    }
  }

  return QVariant();
}

QVariant WebSitesModel::data( const QModelIndex & index, int role ) const
{
  if ( index.row() >= webSites.size() ) {
    return QVariant();
  }

  if ( role == Qt::ToolTipRole ) {
    if ( index.column() == 4 && !GlobalBroadcaster::instance()->getPreference()->openWebsiteInNewTab ) {
      return tr(
        "This column is disabled because \"Open website dictionary in separate tab\" option is not enabled in Preferences." );
    }
    return QVariant();
  }

  if ( role == Qt::DisplayRole || role == Qt::EditRole ) {
    switch ( index.column() ) {
      case 1:
        return webSites[ index.row() ].name;
      case 2:
        return webSites[ index.row() ].url;
      case 3:
        return webSites[ index.row() ].iconFilename;
      case 4:
        return webSites[ index.row() ].script;
      default:
        return QVariant();
    }
  }

  if ( role == Qt::CheckStateRole && !index.column() ) {
    return webSites[ index.row() ].enabled ? Qt::Checked : Qt::Unchecked;
  }

  return QVariant();
}

bool WebSitesModel::setData( const QModelIndex & index, const QVariant & value, int role )
{
  if ( index.row() >= webSites.size() ) {
    return false;
  }

  if ( role == Qt::CheckStateRole && !index.column() ) {
    //qDebug( "type = %d", (int)value.type() );
    //qDebug( "value = %d", (int)value.toInt() );

    // XXX it seems to be always passing Int( 2 ) as a value, so we just toggle
    webSites[ index.row() ].enabled = !webSites[ index.row() ].enabled;

    dataChanged( index, index );
    return true;
  }

  if ( role == Qt::DisplayRole || role == Qt::EditRole ) {
    switch ( index.column() ) {
      case 1:
        webSites[ index.row() ].name = value.toString();
        dataChanged( index, index );
        return true;
      case 2:
        webSites[ index.row() ].url = value.toString();
        dataChanged( index, index );
        return true;
      case 3:
        webSites[ index.row() ].iconFilename = value.toString();
        dataChanged( index, index );
        return true;
      case 4: {
        QString script      = value.toString();
        const QString rowId = webSites[ index.row() ].id;

        // A value that already resolves to an existing script file is a path
        // reference — keep it unchanged instead of re-externalizing it.
        // The id must be a plain file name (no separators) and the target
        // must not be owned by another row; otherwise keep the content inline.
        if ( resolveWebSiteScriptFile( script ).isEmpty() && script.size() > websiteScriptExternalizeThreshold
             && !rowId.isEmpty() && QFileInfo( rowId ).fileName() == rowId ) {
          // Externalize long scripts to a file next to the config right away,
          // so the file on disk always matches the path stored in the config.
          QDir scriptDir( webSiteScriptDirPath() );
          if ( !scriptDir.exists() ) {
            QDir().mkpath( scriptDir.absolutePath() );
          }

          const QString targetPath = scriptDir.filePath( webSiteScriptFileName( rowId, script ) );
          if ( !webSiteScriptTargetTaken( webSites, index.row(), targetPath ) ) {
            QSaveFile scriptFile( targetPath );
            if ( scriptFile.open( QIODevice::WriteOnly )
                 && scriptFile.write( script.toUtf8() ) == script.toUtf8().size() && scriptFile.commit() ) {
              addOwnedScriptFile( QFileInfo( targetPath ).fileName() );
              // Store the path relative to the config dir, same convention as iconFilename.
              script = QDir( Config::getConfigDir() ).relativeFilePath( targetPath );
            }
            // On write failure, fall back to storing the content inline.
          }
        }

        webSites[ index.row() ].script = script;
        dataChanged( index, index );
        return true;
      }
      default:
        return false;
    }
  }

  return false;
}

QVariant WebSitesModel::getScriptColumnBackground() const
{
  // Check if dark mode is enabled using GlobalBroadcaster configuration
  // This ensures compatibility across all platforms and Qt versions
  bool isDarkMode = GlobalBroadcaster::instance()->isDarkReaderModeEnabled();

  // Return appropriate background color based on dark mode
  if ( isDarkMode ) {
    // Dark mode: use a darker gray that's still distinguishable from the background
    return QBrush( QColor( 60, 60, 60 ) );
  }
  else {
    // Light mode: use light gray
    return QBrush( QColor( 230, 230, 230 ) );
  }
}

////////// DictServersModel

DictServersModel::DictServersModel( QWidget * parent, const Config::DictServers & dictServers_ ):
  QAbstractTableModel( parent ),
  dictServers( dictServers_ )
{
}
void DictServersModel::removeServer( int index )
{
  beginRemoveRows( QModelIndex(), index, index );
  dictServers.erase( dictServers.begin() + index );
  endRemoveRows();
}

void DictServersModel::addNewServer()
{
  Config::DictServer d;

  d.enabled = false;
  d.id      = Dictionary::generateRandomDictionaryId();
  d.url = "dict://";

  beginInsertRows( QModelIndex(), dictServers.size(), dictServers.size() );
  dictServers.push_back( d );
  endInsertRows();
}

void DictServersModel::remove( const QModelIndexList & indexes )
{
  beginResetModel();
  QList< qsizetype > rows;
  rows.reserve( indexes.size() );

  for ( auto & i : std::as_const( indexes ) ) {
    rows.push_back( i.row() );
  }

  decltype( dictServers ) newSoundDirs;
  for ( auto i = 0; i < dictServers.size(); ++i ) {
    if ( !rows.contains( i ) ) {
      newSoundDirs.push_back( dictServers[ i ] );
    }
  }
  dictServers.swap( newSoundDirs );
  endResetModel();
}

Qt::ItemFlags DictServersModel::flags( const QModelIndex & index ) const
{
  Qt::ItemFlags result = QAbstractTableModel::flags( index );

  if ( index.isValid() ) {
    if ( !index.column() ) {
      result |= Qt::ItemIsUserCheckable;
    }
    else {
      result |= Qt::ItemIsEditable;
    }
  }

  return result;
}

int DictServersModel::rowCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return dictServers.size();
  }
}

int DictServersModel::columnCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return 6;
  }
}

QVariant DictServersModel::headerData( int section, Qt::Orientation /*orientation*/, int role ) const
{
  if ( role == Qt::DisplayRole ) {
    switch ( section ) {
      case 0:
        return tr( "Enabled" );
      case 1:
        return tr( "Name" );
      case 2:
        return tr( "Address" );
      case 3:
        return tr( "Databases" );
      case 4:
        return tr( "Strategies" );
      case 5:
        return tr( "Icon" );
      default:
        return QVariant();
    }
  }

  return QVariant();
}

QVariant DictServersModel::data( const QModelIndex & index, int role ) const
{
  if ( index.row() >= dictServers.size() ) {
    return QVariant();
  }

  if ( role == Qt::DisplayRole || role == Qt::EditRole ) {
    switch ( index.column() ) {
      case 1:
        return dictServers[ index.row() ].name;
      case 2:
        return dictServers[ index.row() ].url;
      case 3:
        return dictServers[ index.row() ].databases;
      case 4:
        return dictServers[ index.row() ].strategies;
      case 5:
        return dictServers[ index.row() ].iconFilename;
      default:
        return QVariant();
    }
  }

  if ( role == Qt::ToolTipRole && index.column() == 3 ) {
    return tr( "Comma-delimited list of databases\n(empty string or \"*\" matches all databases)" );
  }

  if ( role == Qt::ToolTipRole && index.column() == 4 ) {
    return tr( "Comma-delimited list of search strategies\n(empty string mean \"prefix\" strategy)" );
  }

  if ( role == Qt::CheckStateRole && !index.column() ) {
    return dictServers[ index.row() ].enabled ? Qt::Checked : Qt::Unchecked;
  }

  return QVariant();
}

bool DictServersModel::setData( const QModelIndex & index, const QVariant & value, int role )
{
  if ( index.row() >= dictServers.size() ) {
    return false;
  }

  if ( role == Qt::CheckStateRole && !index.column() ) {
    // XXX it seems to be always passing Int( 2 ) as a value, so we just toggle
    dictServers[ index.row() ].enabled = !dictServers[ index.row() ].enabled;

    dataChanged( index, index );
    return true;
  }

  if ( role == Qt::DisplayRole || role == Qt::EditRole ) {
    switch ( index.column() ) {
      case 1:
        dictServers[ index.row() ].name = value.toString();
        dataChanged( index, index );
        return true;
      case 2:
        dictServers[ index.row() ].url = value.toString();
        dataChanged( index, index );
        return true;
      case 3:
        dictServers[ index.row() ].databases = value.toString();
        dataChanged( index, index );
        return true;
      case 4:
        dictServers[ index.row() ].strategies = value.toString();
        dataChanged( index, index );
        return true;
      case 5:
        dictServers[ index.row() ].iconFilename = value.toString();
        dataChanged( index, index );
        return true;
      default:
        return false;
    }
  }

  return false;
}


////////// ProgramsModel

ProgramsModel::ProgramsModel( QWidget * parent, const Config::Programs & programs_ ):
  QAbstractTableModel( parent ),
  programs( programs_ )
{
}

void ProgramsModel::removeProgram( int index )
{
  beginRemoveRows( QModelIndex(), index, index );
  programs.erase( programs.begin() + index );
  endRemoveRows();
}

void ProgramsModel::addNewProgram()
{
  Config::Program p;

  p.enabled = false;
  p.type    = Config::Program::Audio;

  p.id = Dictionary::generateRandomDictionaryId();

  beginInsertRows( QModelIndex(), programs.size(), programs.size() );
  programs.push_back( p );
  endInsertRows();
}

void ProgramsModel::remove( const QModelIndexList & indexes )
{
  beginResetModel();
  QList< qsizetype > rows;
  rows.reserve( indexes.size() );

  for ( auto & i : std::as_const( indexes ) ) {
    rows.push_back( i.row() );
  }

  decltype( programs ) newSoundDirs;
  for ( auto i = 0; i < programs.size(); ++i ) {
    if ( !rows.contains( i ) ) {
      newSoundDirs.push_back( programs[ i ] );
    }
  }
  programs.swap( newSoundDirs );
  endResetModel();
}

Qt::ItemFlags ProgramsModel::flags( const QModelIndex & index ) const
{
  Qt::ItemFlags result = QAbstractTableModel::flags( index );

  if ( index.isValid() ) {
    if ( !index.column() ) {
      result |= Qt::ItemIsUserCheckable;
    }
    else {
      result |= Qt::ItemIsEditable;
    }
  }

  return result;
}

int ProgramsModel::rowCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return programs.size();
  }
}

int ProgramsModel::columnCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return 5;
  }
}

QVariant ProgramsModel::headerData( int section, Qt::Orientation /*orientation*/, int role ) const
{
  if ( role == Qt::DisplayRole ) {
    switch ( section ) {
      case 0:
        return tr( "Enabled" );
      case 1:
        return tr( "Type" );
      case 2:
        return tr( "Name" );
      case 3:
        return tr( "Command Line" );
      case 4:
        return tr( "Icon" );
      default:
        return QVariant();
    }
  }

  return QVariant();
}

QVariant ProgramsModel::data( const QModelIndex & index, int role ) const
{
  if ( index.row() >= programs.size() ) {
    return QVariant();
  }

  if ( role == Qt::DisplayRole || role == Qt::EditRole ) {
    switch ( index.column() ) {
      case 1:
        if ( role == Qt::DisplayRole ) {
          return ProgramTypeEditor::getNameForType( programs[ index.row() ].type );
        }
        else {
          return QVariant( (int)programs[ index.row() ].type );
        }
      case 2:
        return programs[ index.row() ].name;
      case 3:
        return programs[ index.row() ].commandLine;
      case 4:
        return programs[ index.row() ].iconFilename;
      default:
        return QVariant();
    }
  }

  if ( role == Qt::CheckStateRole && !index.column() ) {
    return programs[ index.row() ].enabled ? Qt::Checked : Qt::Unchecked;
  }

  return QVariant();
}

bool ProgramsModel::setData( const QModelIndex & index, const QVariant & value, int role )
{
  if ( index.row() >= programs.size() ) {
    return false;
  }

  if ( role == Qt::CheckStateRole && !index.column() ) {
    programs[ index.row() ].enabled = !programs[ index.row() ].enabled;

    dataChanged( index, index );
    return true;
  }

  if ( role == Qt::DisplayRole || role == Qt::EditRole ) {
    switch ( index.column() ) {
      case 1:
        programs[ index.row() ].type = Config::Program::Type( value.toInt() );
        dataChanged( index, index );
        return true;
      case 2:
        programs[ index.row() ].name = value.toString();
        dataChanged( index, index );
        return true;
      case 3:
        programs[ index.row() ].commandLine = value.toString();
        dataChanged( index, index );
        return true;
      case 4:
        programs[ index.row() ].iconFilename = value.toString();
        dataChanged( index, index );
        return true;
      default:
        return false;
    }
  }

  return false;
}

QString ProgramTypeEditor::getNameForType( int v )
{
  switch ( v ) {
    case Config::Program::Audio:
      return tr( "Audio" );
    case Config::Program::PlainText:
      return tr( "Plain Text" );
    case Config::Program::Html:
      return tr( "Html" );
    case Config::Program::PrefixMatch:
      return tr( "Prefix Match" );
    default:
      return tr( "Unknown" );
  }
}

ProgramTypeEditor::ProgramTypeEditor( QWidget * widget ):
  QComboBox( widget )
{
  for ( int x = 0; x < Config::Program::MaxTypeValue; ++x ) {
    addItem( getNameForType( x ) );
  }
}

int ProgramTypeEditor::getType() const
{
  return currentIndex();
}

void ProgramTypeEditor::setType( int t )
{
  setCurrentIndex( t );
}

////////// HttpServicesModel

HttpServicesModel::HttpServicesModel( QWidget * parent, const Config::HttpServices & httpServices_ ):
  QAbstractTableModel( parent ),
  httpServices( httpServices_ )
{
}

void HttpServicesModel::addService( const Config::HttpService & service )
{
  beginInsertRows( QModelIndex(), httpServices.size(), httpServices.size() );
  httpServices.push_back( service );
  endInsertRows();
}

void HttpServicesModel::remove( const QModelIndexList & indexes )
{
  beginResetModel();
  QList< qsizetype > rows;
  rows.reserve( indexes.size() );

  for ( auto & i : std::as_const( indexes ) ) {
    rows.push_back( i.row() );
  }

  decltype( httpServices ) newServices;
  for ( auto i = 0; i < httpServices.size(); ++i ) {
    if ( !rows.contains( i ) ) {
      newServices.push_back( httpServices[ i ] );
    }
  }
  httpServices.swap( newServices );
  endResetModel();
}

Qt::ItemFlags HttpServicesModel::flags( const QModelIndex & index ) const
{
  Qt::ItemFlags result = QAbstractTableModel::flags( index );

  if ( index.isValid() ) {
    if ( !index.column() ) {
      result |= Qt::ItemIsUserCheckable;
    }
    else {
      result |= Qt::ItemIsEditable;
    }
  }

  return result;
}

int HttpServicesModel::rowCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return httpServices.size();
  }
}

int HttpServicesModel::columnCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return 5;
  }
}

QVariant HttpServicesModel::headerData( int section, Qt::Orientation /*orientation*/, int role ) const
{
  if ( role == Qt::DisplayRole ) {
    switch ( section ) {
      case 0:
        return tr( "Enabled" );
      case 1:
        return tr( "Type" );
      case 2:
        return tr( "Name" );
      case 3:
        return tr( "URL Template" );
      case 4:
        return tr( "Icon" );
      default:
        return QVariant();
    }
  }

  return QVariant();
}

QVariant HttpServicesModel::data( const QModelIndex & index, int role ) const
{
  if ( index.row() >= httpServices.size() ) {
    return QVariant();
  }

  if ( role == Qt::DisplayRole || role == Qt::EditRole ) {
    switch ( index.column() ) {
      case 1:
        if ( role == Qt::DisplayRole ) {
          return HttpServiceTypeEditor::getNameForType( httpServices[ index.row() ].type );
        }
        else {
          return QVariant( (int)httpServices[ index.row() ].type );
        }
      case 2:
        return httpServices[ index.row() ].name;
      case 3:
        return httpServices[ index.row() ].urlTemplate;
      case 4:
        return httpServices[ index.row() ].iconFilename;
      default:
        return QVariant();
    }
  }

  if ( role == Qt::CheckStateRole && !index.column() ) {
    return httpServices[ index.row() ].enabled ? Qt::Checked : Qt::Unchecked;
  }

  return QVariant();
}

bool HttpServicesModel::setData( const QModelIndex & index, const QVariant & value, int role )
{
  if ( index.row() >= httpServices.size() ) {
    return false;
  }

  if ( role == Qt::CheckStateRole && !index.column() ) {
    httpServices[ index.row() ].enabled = !httpServices[ index.row() ].enabled;

    dataChanged( index, index );
    return true;
  }

  if ( role == Qt::DisplayRole || role == Qt::EditRole ) {
    switch ( index.column() ) {
      case 1:
        httpServices[ index.row() ].type = Config::HttpService::Type( value.toInt() );
        dataChanged( index, index );
        return true;
      case 2:
        httpServices[ index.row() ].name = value.toString();
        dataChanged( index, index );
        return true;
      case 3: {
        const QString url = value.toString();
        // Same confirmation the editor dialog applies: credentials in
        // headers or the body would be sent unencrypted over plain HTTP.
        if ( QUrl( url ).scheme() == QLatin1String( "http" ) ) {
          const auto ret = QMessageBox::warning( nullptr,
                                                 tr( "Insecure URL" ),
                                                 tr( "The URL template uses plain HTTP. Credentials and lookup text "
                                                     "will be sent unencrypted. Continue anyway?" ),
                                                 QMessageBox::Yes | QMessageBox::No,
                                                 QMessageBox::No );
          if ( ret != QMessageBox::Yes ) {
            return false;
          }
        }
        httpServices[ index.row() ].urlTemplate = url;
        dataChanged( index, index );
        return true;
      }
      case 4:
        httpServices[ index.row() ].iconFilename = value.toString();
        dataChanged( index, index );
        return true;
      default:
        return false;
    }
  }

  return false;
}

QString HttpServiceTypeEditor::getNameForType( int v )
{
  switch ( v ) {
    case Config::HttpService::Audio:
      return tr( "Audio" );
    case Config::HttpService::PlainText:
      return tr( "Plain Text" );
    case Config::HttpService::Html:
      return tr( "Html" );
    default:
      return tr( "Unknown" );
  }
}

HttpServiceTypeEditor::HttpServiceTypeEditor( QWidget * widget ):
  QComboBox( widget )
{
  addItem( getNameForType( Config::HttpService::Html ) );
  addItem( getNameForType( Config::HttpService::PlainText ) );
  addItem( getNameForType( Config::HttpService::Audio ) );
}

int HttpServiceTypeEditor::getType() const
{
  return currentIndex();
}

void HttpServiceTypeEditor::setType( int t )
{
  setCurrentIndex( t );
}

////////// PathsModel

PathsModel::PathsModel( QWidget * parent, const Config::Paths & paths_ ):
  QAbstractTableModel( parent ),
  paths( paths_ )
{
}

void PathsModel::removePath( int index )
{
  beginRemoveRows( QModelIndex(), index, index );
  paths.erase( paths.begin() + index );
  endRemoveRows();
}

void PathsModel::addNewPath( const QString & path )
{
  beginInsertRows( QModelIndex(), paths.size(), paths.size() );
  paths.push_back( Config::Path( path, false ) );
  endInsertRows();
}

void PathsModel::remove( const QModelIndexList & indexes )
{
  beginResetModel();
  QList< qsizetype > rows;
  rows.reserve( indexes.size() );

  for ( auto & i : std::as_const( indexes ) ) {
    rows.push_back( i.row() );
  }

  decltype( paths ) newSoundDirs;
  for ( auto i = 0; i < paths.size(); ++i ) {
    if ( !rows.contains( i ) ) {
      newSoundDirs.push_back( paths[ i ] );
    }
  }
  paths.swap( newSoundDirs );
  endResetModel();
}

Qt::ItemFlags PathsModel::flags( const QModelIndex & index ) const
{
  Qt::ItemFlags result = QAbstractTableModel::flags( index );

  if ( Config::isPortableVersion() ) {
    if ( index.isValid() && index.row() == 0 ) {
      result &= ~Qt::ItemIsSelectable;
      result &= ~Qt::ItemIsEnabled;
    }
  }

  if ( index.isValid() && index.column() == 1 ) {
    result |= Qt::ItemIsUserCheckable;
  }

  return result;
}

int PathsModel::rowCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return paths.size();
  }
}

int PathsModel::columnCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return 2;
  }
}

QVariant PathsModel::headerData( int section, Qt::Orientation /*orientation*/, int role ) const
{
  if ( role == Qt::DisplayRole ) {
    switch ( section ) {
      case 0:
        return tr( "Path" );
      case 1:
        return tr( "Recursive" );
      default:
        return QVariant();
    }
  }

  return QVariant();
}

QVariant PathsModel::data( const QModelIndex & index, int role ) const
{
  if ( index.row() >= paths.size() ) {
    return QVariant();
  }

  if ( ( role == Qt::DisplayRole || role == Qt::EditRole ) && !index.column() ) {
    return paths[ index.row() ].path;
  }

  if ( role == Qt::CheckStateRole && index.column() == 1 ) {
    return paths[ index.row() ].recursive ? Qt::Checked : Qt::Unchecked;
  }

  return QVariant();
}

bool PathsModel::setData( const QModelIndex & index, const QVariant & /*value*/, int role )
{
  if ( index.row() >= paths.size() ) {
    return false;
  }

  if ( role == Qt::CheckStateRole && index.column() == 1 ) {
    paths[ index.row() ].recursive = !paths[ index.row() ].recursive;

    dataChanged( index, index );
    return true;
  }

  return false;
}


////////// SoundDirsModel

SoundDirsModel::SoundDirsModel( QWidget * parent, const Config::SoundDirs & soundDirs_ ):
  QAbstractTableModel( parent ),
  soundDirs( soundDirs_ )
{
}

void SoundDirsModel::removeSoundDir( int index )
{
  beginRemoveRows( QModelIndex(), index, index );
  soundDirs.erase( soundDirs.begin() + index );
  endRemoveRows();
}

void SoundDirsModel::addNewSoundDir( const QString & path, const QString & name )
{
  beginInsertRows( QModelIndex(), soundDirs.size(), soundDirs.size() );
  soundDirs.push_back( Config::SoundDir( path, name ) );
  endInsertRows();
}

void SoundDirsModel::removeSoundDirs( const QList< QModelIndex > & indexes )
{
  beginResetModel();
  QList< qsizetype > rows;
  rows.reserve( indexes.size() );

  for ( auto & i : std::as_const( indexes ) ) {
    rows.push_back( i.row() );
  }

  decltype( soundDirs ) newSoundDirs;
  for ( auto i = 0; i < soundDirs.size(); ++i ) {
    if ( !rows.contains( i ) ) {
      newSoundDirs.push_back( soundDirs[ i ] );
    }
  }
  soundDirs.swap( newSoundDirs );
  endResetModel();
}

Qt::ItemFlags SoundDirsModel::flags( const QModelIndex & index ) const
{
  Qt::ItemFlags result = QAbstractTableModel::flags( index );

  if ( index.isValid() && index.column() < 3 ) {
    result |= Qt::ItemIsEditable;
  }

  return result;
}

int SoundDirsModel::rowCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return soundDirs.size();
  }
}

int SoundDirsModel::columnCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return 3;
  }
}

QVariant SoundDirsModel::headerData( int section, Qt::Orientation /*orientation*/, int role ) const
{
  if ( role == Qt::DisplayRole ) {
    switch ( section ) {
      case 0:
        return tr( "Path" );
      case 1:
        return tr( "Name" );
      case 2:
        return tr( "Icon" );
      default:
        return QVariant();
    }
  }

  return QVariant();
}

QVariant SoundDirsModel::data( const QModelIndex & index, int role ) const
{
  if ( index.row() >= soundDirs.size() ) {
    return QVariant();
  }

  if ( ( role == Qt::DisplayRole || role == Qt::EditRole ) && !index.column() ) {
    return soundDirs[ index.row() ].path;
  }

  if ( ( role == Qt::DisplayRole || role == Qt::EditRole ) && index.column() == 1 ) {
    return soundDirs[ index.row() ].name;
  }

  if ( ( role == Qt::DisplayRole || role == Qt::EditRole ) && index.column() == 2 ) {
    return soundDirs[ index.row() ].iconFilename;
  }

  return QVariant();
}

bool SoundDirsModel::setData( const QModelIndex & index, const QVariant & value, int role )
{
  if ( index.row() >= soundDirs.size() ) {
    return false;
  }

  if ( ( role == Qt::DisplayRole || role == Qt::EditRole ) && index.column() < 3 ) {
    if ( !index.column() ) {
      soundDirs[ index.row() ].path = value.toString();
    }
    else if ( index.column() == 1 ) {
      soundDirs[ index.row() ].name = value.toString();
    }
    else {
      soundDirs[ index.row() ].iconFilename = value.toString();
    }

    dataChanged( index, index );
    return true;
  }

  return false;
}


////////// HunspellDictsModel

HunspellDictsModel::HunspellDictsModel( QWidget * parent, const Config::Hunspell & hunspell ):
  QAbstractTableModel( parent ),
  enabledDictionaries( hunspell.enabledDictionaries )
{
  changePath( hunspell.dictionariesPath );
}

void HunspellDictsModel::changePath( const QString & newPath )
{
  dataFiles = HunspellMorpho::findDataFiles( newPath );
  beginResetModel();
  endResetModel();
}

Qt::ItemFlags HunspellDictsModel::flags( const QModelIndex & index ) const
{
  Qt::ItemFlags result = QAbstractTableModel::flags( index );

  if ( index.isValid() ) {
    if ( !index.column() ) {
      result |= Qt::ItemIsUserCheckable;
    }
  }

  return result;
}

int HunspellDictsModel::rowCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return dataFiles.size();
  }
}

int HunspellDictsModel::columnCount( const QModelIndex & parent ) const
{
  if ( parent.isValid() ) {
    return 0;
  }
  else {
    return 2;
  }
}

QVariant HunspellDictsModel::headerData( int section, Qt::Orientation /*orientation*/, int role ) const
{
  if ( role == Qt::DisplayRole ) {
    switch ( section ) {
      case 0:
        return tr( "Enabled" );
      case 1:
        return tr( "Name" );
      default:
        return QVariant();
    }
  }

  return QVariant();
}

QVariant HunspellDictsModel::data( const QModelIndex & index, int role ) const
{
  if ( (unsigned)index.row() >= dataFiles.size() ) {
    return QVariant();
  }

  if ( role == Qt::DisplayRole && index.column() == 1 ) {
    return dataFiles[ index.row() ].dictName;
  }

  if ( role == Qt::CheckStateRole && !index.column() ) {
    for ( unsigned x = enabledDictionaries.size(); x--; ) {
      if ( enabledDictionaries[ x ] == dataFiles[ index.row() ].dictId ) {
        return Qt::Checked;
      }
    }

    return Qt::Unchecked;
  }

  return QVariant();
}

bool HunspellDictsModel::setData( const QModelIndex & index, const QVariant & /*value*/, int role )
{
  if ( (unsigned)index.row() >= dataFiles.size() ) {
    return false;
  }

  if ( role == Qt::CheckStateRole && !index.column() ) {
    for ( unsigned x = enabledDictionaries.size(); x--; ) {
      if ( enabledDictionaries[ x ] == dataFiles[ index.row() ].dictId ) {
        // Remove it now
        enabledDictionaries.erase( enabledDictionaries.begin() + x );
        dataChanged( index, index );
        return true;
      }
    }

    // Add it

    enabledDictionaries.push_back( dataFiles[ index.row() ].dictId );

    dataChanged( index, index );
    return true;
  }

  return false;
}

void Sources::on_rescan_clicked()
{
  emit rescan();
}
