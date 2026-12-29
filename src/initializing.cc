/* This file is (c) 2008-2012 Konstantin Isakov <ikm@goldendict.org>
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#include "initializing.hh"
#include <QCloseEvent>
#include <QFileInfo>

namespace {
// The dialog label is narrow; show only the file name to fit, and keep the
// full name (which may be a path) available via tooltip.
QString displayName( const QString & dictionaryName )
{
  const QString fileName = QFileInfo( dictionaryName ).fileName();
  return fileName.isEmpty() ? dictionaryName : fileName;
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
