/* This file is (c) 2012 Tvangeste <i.4m.l33t@yandex.ru>
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#include "maintabwidget.hh"
#include <QEvent>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QTimer>

MainTabWidget::MainTabWidget( QWidget * parent ):
  QTabWidget( parent )
{
  hideSingleTab = false;
  installEventFilter( this );
  tabBar()->installEventFilter( this );

  // The display outputs are rebuilt after a standby resume or a monitor
  // hotplug, which may leave QGuiApplication::primaryScreen() null briefly
  // (see sizeHint()). screenAdded is not always emitted when the outputs are
  // merely re-enumerated (Qt keeps the same QScreen), so hook every screen
  // signal to force a relayout once a screen is available again.
  connect( qGuiApp, &QGuiApplication::screenAdded, this, &MainTabWidget::recoverAfterScreenChange );
  connect( qGuiApp, &QGuiApplication::screenRemoved, this, &MainTabWidget::recoverAfterScreenChange );
  connect( qGuiApp, &QGuiApplication::primaryScreenChanged, this, &MainTabWidget::recoverAfterScreenChange );
}

QSize MainTabWidget::sizeHint() const
{
  // QTabWidget::sizeHint() dereferences QGuiApplication::primaryScreen() when
  // usesScrollButtons() is false, and that pointer may be null while the
  // display outputs are being rebuilt after standby or a monitor wake-up.
  // Reuse the last real hint (initialized to a safe fallback) so the layout
  // does not collapse to a degenerate size before the screen is re-enumerated.
  if ( !usesScrollButtons() && !QGuiApplication::primaryScreen() ) {
    return cachedSizeHint;
  }
  cachedSizeHint = QTabWidget::sizeHint();
  return cachedSizeHint;
}

QSize MainTabWidget::minimumSizeHint() const
{
  if ( !usesScrollButtons() && !QGuiApplication::primaryScreen() ) {
    return cachedMinimumSizeHint;
  }
  cachedMinimumSizeHint = QTabWidget::minimumSizeHint();
  return cachedMinimumSizeHint;
}

void MainTabWidget::recoverAfterScreenChange()
{
  updateGeometry();
  // Defer to the next event loop iteration: Qt may still be rebuilding the
  // screen list when the signal arrives, so a second pass recomputes the
  // layout with a (now valid) screen and triggers a repaint.
  QTimer::singleShot( 0, this, [ this ]() {
    updateGeometry();
    if ( QGuiApplication::primaryScreen() ) {
      update();
    }
  } );
}

bool MainTabWidget::event( QEvent * event )
{
  // Low-level counterpart to the screen signals above: delivered to widgets
  // whenever the screen situation changes, including output re-enumeration
  // after a standby resume that does not emit screenAdded.
  if ( event->type() == QEvent::ScreenChangeInternal ) {
    recoverAfterScreenChange();
  }
  return QTabWidget::event( event );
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
