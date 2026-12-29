/* This file is (c) 2008-2012 Konstantin Isakov <ikm@goldendict.org>
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#include "initializing.hh"
#include <QCloseEvent>
#include <QFileInfo>

namespace {
// The dialog label is narrow. Names passed in may be full file paths (e.g.
// ZIM dictionaries), which do not fit; reduce those to the file name and
// keep the full string in the tooltip. Titles that merely contain a slash
// (e.g. "Oxford 5/6") lack a file extension and are preserved as-is.
QString displayName( const QString & dictionaryName )
{
  const QFileInfo info( dictionaryName );
  const QString fileName = info.fileName();
  // Treat the input as a path only when the last segment has an extension.
  if ( fileName.isEmpty() || info.suffix().isEmpty() ) {
    return dictionaryName;
  }
  return fileName;
}
} // namespace

Initializing::Initializing( QWidget * parent, bool showSplashWindow ):
  QDialog( parent )
{
  ui.setupUi( this );

  setWindowFlags( Qt::Dialog | Qt::FramelessWindowHint );
  setWindowIcon( QIcon( ":/icons/programicon.png" ) );

  if ( showSplashWindow ) {
    ui.operation->setText( tr( "Please wait..." ) );
    ui.dictionary->setText( "" );
    show();
  }
}

void Initializing::indexing( const QString & dictionaryName )
{
  ui.operation->setText( tr( "Indexing..." ) );
  ui.dictionary->setText( displayName( dictionaryName ) );
  ui.dictionary->setToolTip( dictionaryName );
}

void Initializing::loading( const QString & dictionaryName )
{
  ui.operation->setText( tr( "Loading..." ) );
  ui.dictionary->setText( displayName( dictionaryName ) );
  ui.dictionary->setToolTip( dictionaryName );
}

void Initializing::closeEvent( QCloseEvent * ev )
{
  ev->ignore();
}

void Initializing::reject() {}
