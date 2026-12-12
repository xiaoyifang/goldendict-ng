/* This file is (c) 2012 Tvangeste <i.4m.l33t@yandex.ru>
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#pragma once

#include <QTabWidget>
#include <QTabBar>

/// An extension of QTabWidget that allows to better control
/// the tabbar visibility.
class MainTabWidget: public QTabWidget
{
  Q_OBJECT
  Q_PROPERTY( bool hideSingleTab READ isHideSingleTab WRITE setHideSingleTab )

public:
  using QTabWidget::tabBar;
  MainTabWidget( QWidget * parent = 0 );

  bool isHideSingleTab() const
  {
    return hideSingleTab;
  }
  void setHideSingleTab( bool hide );

  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

protected:
  bool event( QEvent * event ) override;

private:
  void tabInserted( int index ) override;
  void tabRemoved( int index ) override;
  void updateTabBarVisibility();
  bool eventFilter( QObject * obj, QEvent * ev ) override;

  /// Recompute the layout/geometry after the screen list changes (standby
  /// resume, monitor hotplug). Deferred so Qt has finished re-enumerating
  /// the outputs before the hints are queried again.
  void recoverAfterScreenChange();

  bool hideSingleTab;

  /// Last hint returned while a primary screen existed. Initialized to the
  /// safe fallbacks so the cold path (screen null before any valid query)
  /// behaves as before; afterwards the last real hint is reused while the
  /// outputs are rebuilt, so the layout does not collapse before recovery.
  mutable QSize cachedSizeHint        = QSize( 200, 200 );
  mutable QSize cachedMinimumSizeHint = QSize( 0, 0 );
};
