/* This file is (c) 2012 Tvangeste <i.4m.l33t@yandex.ru>
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#include "maintabwidget.hh"
#include <QGuiApplication>
#include <QMouseEvent>

MainTabWidget::MainTabWidget( QWidget * parent ):
  QTabWidget( parent )
{
  hideSingleTab = false;
  installEventFilter( this );
  tabBar()->installEventFilter( this );

  // Recompute the layout with the real size after the screen list is re-enumerated
  connect( qGuiApp, &QGuiApplication::screenAdded, this, &MainTabWidget::updateGeometry );
}

QSize MainTabWidget::sizeHint() const
{
  // QTabWidget::sizeHint() dereferences QGuiApplication::primaryScreen() when
  // usesScrollButtons() is false, and that pointer may be null while the display
  // outputs are being rebuilt after standby or a monitor wake-up
  if ( !usesScrollButtons() && !QGuiApplication::primaryScreen() ) {
    return QSize( 200, 200 );
  }
  return QTabWidget::sizeHint();
}

QSize MainTabWidget::minimumSizeHint() const
{
  if ( !usesScrollButtons() && !QGuiApplication::primaryScreen() ) {
    return QSize( 0, 0 );
  }
  return QTabWidget::minimumSizeHint();
}

void MainTabWidget::setHideSingleTab( bool hide )
{
  hideSingleTab = hide;
  updateTabBarVisibility();
}

void MainTabWidget::tabInserted( int index )
{
  (void)index;
  updateTabBarVisibility();

  // Avoid bug in Qt 4.8.0
  setUsesScrollButtons( count() > 10 );
}

void MainTabWidget::tabRemoved( int index )
{
  (void)index;
  updateTabBarVisibility();

  // Avoid bug in Qt 4.8.0
  setUsesScrollButtons( count() > 10 );
}

void MainTabWidget::updateTabBarVisibility()
{
  tabBar()->setVisible( !hideSingleTab || tabBar()->count() > 1 );
}

bool MainTabWidget::eventFilter( QObject * obj, QEvent * ev )
{
  if ( obj == tabBar() && ev->type() == QEvent::MouseButtonPress ) {
    QMouseEvent * mev = static_cast< QMouseEvent * >( ev );
    if ( mev->button() == Qt::MiddleButton ) {
      emit tabCloseRequested( tabBar()->tabAt( mev->pos() ) );
      return true;
    }
  }

  return QTabWidget::eventFilter( obj, ev );
}
