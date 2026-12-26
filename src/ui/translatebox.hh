/* This file is (c) 2012 Tvangeste <i.4m.l33t@yandex.ru>
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#pragma once

#include <QLineEdit>
#include <QWidget>
#include <QListWidget>
#include <QFocusEvent>
#include <QCompleter>

class TranslateBox: public QWidget
{
  Q_OBJECT

public:
  explicit TranslateBox( QWidget * parent = nullptr );
  QLineEdit * translateLine();
  QWidget * completerWidget();
  void setText( const QString & text, bool showPopup = true );
  void setSizePolicy( QSizePolicy policy );
  void setSizePolicy( QSizePolicy::Policy hor, QSizePolicy::Policy ver );

  void setModel( QStringList & _words );
  void setNoResults( bool noResults );

protected:
  bool eventFilter( QObject * watched, QEvent * event ) override;

public slots:
  void setPopupEnabled( bool enable );

signals:
  void returnPressed();

private slots:
  void rightButtonClicked();

private:
  void updatePopupVisibility();

  QLineEdit * translate_line;
  QAction * dropdown;
  // Whether the user explicitly dismissed the popup; cleared by the next keystroke.
  bool m_popupDismissed;
  // Whether an input method preedit/composition is in progress on the line edit.
  bool m_imeComposing;
  QCompleter * completer;
  QStringList words;
};
