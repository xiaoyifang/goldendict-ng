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

private:
  void tabInserted( int index ) override;
  void tabRemoved( int index ) override;
  void updateTabBarVisibility();
  bool eventFilter( QObject * obj, QEvent * ev ) override;

  bool hideSingleTab;
};
