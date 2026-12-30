/* This file is (c) 2012 Tvangeste <i.4m.l33t@yandex.ru>
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#include "translatebox.hh"
#include "common/utils.hh"

#include <QAction>
#include <QHBoxLayout>
#include <QEvent>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QApplication>
#include <QStringListModel>
#include <QTimer>
#include <QPainter>

TranslateBox::TranslateBox( QWidget * parent ):
  QWidget( parent ),
  translate_line( new QLineEdit( this ) ),
  m_popupDismissed( false ),
  m_imeComposing( false )
{
  completer = new QCompleter( words, this );
  resize( 200, 90 );
  QSizePolicy sizePolicy( QSizePolicy::Maximum, QSizePolicy::Preferred );
  setSizePolicy( sizePolicy );

  setFocusProxy( translate_line );
  translate_line->setObjectName( "translateLine" );
  translate_line->setTextMargins( 0, 0, 0, 0 );
  translate_line->setFrame( false );
  translate_line->setPlaceholderText( tr( "Type a word or phrase to search dictionaries" ) );

  auto layout = new QHBoxLayout( this );
  setLayout( layout );
  layout->setContentsMargins( 0, 0, 0, 0 );
  layout->addWidget( translate_line );

  dropdown = new QAction( QIcon( ":/icons/1downarrow.svg" ), tr( "Drop-down" ), this );
  connect( dropdown, &QAction::triggered, this, &TranslateBox::rightButtonClicked );

  translate_line->addAction( dropdown, QLineEdit::TrailingPosition );
  translate_line->addAction( new QAction( QIcon( ":/icons/system-search.svg" ), "", this ),
                             QLineEdit::LeadingPosition );

  translate_line->setFocusPolicy( Qt::ClickFocus );

  translate_line->installEventFilter( this );

  translate_line->setCompleter( completer );
  completer->setCompletionMode( QCompleter::UnfilteredPopupCompletion );
  completer->setMaxVisibleItems( 16 );
  completer->popup()->setMinimumHeight( 256 );

  // QCompleter's popup comes with the Qt::Popup window flag, which grabs all key
  // events on Wayland and breaks input methods while the popup is open (#3123).
  // Use tooltip-like flags on Wayland instead, as Falkon's
  // LocationCompleterView and KDE's KCompletionBox do: on Wayland it maps to an
  // xdg_popup without a grab, so the keyboard focus stays on the line edit and
  // IME processing keeps working. Other platforms keep the default popup flags:
  // on macOS Qt::ToolTip lifts the popup above the system IME candidate window (#3291).
  if ( Utils::isWayland() ) {
    completer->popup()->setWindowFlags( Qt::ToolTip | Qt::FramelessWindowHint | Qt::BypassWindowManagerHint );
  }

  // On Windows the default Qt::Popup flags activate the popup window, and
  // moving the focus away from the line edit makes the on-screen (touch)
  // keyboard on Surface-like devices dismiss itself on every keystroke.
  // Use the same non-activating tooltip-like flags there, too (#3299).
  // macOS keeps the default flags to lift the popup above the system IME
  // candidate window (#3291).
#ifdef Q_OS_WIN
  completer->popup()->setWindowFlags( Qt::ToolTip | Qt::FramelessWindowHint | Qt::BypassWindowManagerHint );
#endif

  // Qt::Popup used to close the popup automatically on outside clicks; without
  // it, hide the popup when the focus moves away from the line edit.
  connect( qApp, &QApplication::focusChanged, this, [ this ]( QWidget * old, QWidget * now ) {
    if ( old == translate_line && now != translate_line ) {
      m_imeComposing = false;
      completer->popup()->hide();
    }
  } );

  // Programmatic setText() may discard an active input method preedit without
  // delivering a composition-end event, so keep the flag in sync with text changes.
  connect( translate_line, &QLineEdit::textChanged, this, [ this ]( const QString & ) {
    m_imeComposing = false;
  } );

  connect( translate_line, &QLineEdit::returnPressed, this, [ this ]() {
    emit returnPressed();
  } );
}

void TranslateBox::setText( const QString & text, bool showPopup )
{
  setPopupEnabled( showPopup );
  translate_line->setText( text );
}

void TranslateBox::setPopupEnabled( bool enable )
{
  if ( enable ) {
    completer->popup()->show();
    completer->complete();
  }
  else {
    completer->popup()->hide();
  }
}

void TranslateBox::setSizePolicy( QSizePolicy policy )
{
  QWidget::setSizePolicy( policy );
  if ( translate_line ) {
    translate_line->setSizePolicy( policy );
  }
}

void TranslateBox::setModel( QStringList & _words )
{
  disconnect( completer, QOverload< const QString & >::of( &QCompleter::activated ), translate_line, nullptr );
  const auto model = static_cast< QStringListModel * >( completer->model() );

  model->setStringList( _words );

  updatePopupVisibility();

  completer->popup()->scrollToTop();

  connect( completer,
           QOverload< const QString & >::of( &QCompleter::activated ),
           translate_line,
           [ & ]( const QString & text ) {
             translate_line->setText( text );
             emit returnPressed();
           } );
}

void TranslateBox::updatePopupVisibility()
{
  // Search results arrive asynchronously and a partial query can temporarily
  // produce no matches (e.g. "议程 发展" only matches once both tokens are
  // known). That empty update hides the popup, and a later non-empty update
  // only refreshed the model, leaving the list invisible until the next
  // keystroke. Restore the popup as soon as results are available again.
  // This must not depend on the last programmatic popup toggle: results are
  // shown while the user types, so only an explicit dismissal blocks them.
  // Keep the popup hidden while an input method preedit is active so it does
  // not cover the IME candidate window (#3291). An empty input must also hide
  // any popup left over from previous suggestions.
  if ( translate_line->text().trimmed().isEmpty() ) {
    completer->popup()->hide();
    return;
  }

  if ( m_popupDismissed || m_imeComposing || !translate_line->hasFocus() ) {
    return;
  }

  if ( completer->model()->rowCount() == 0 ) {
    completer->popup()->hide();
  }
  else if ( !completer->popup()->isVisible() ) {
    completer->popup()->show();
    completer->complete();
  }
}

void TranslateBox::setNoResults( bool noResults )
{
  if ( noResults ) {
    QIcon icon( ":/icons/1downarrow.svg" );
    QPixmap pixmap = icon.pixmap( 32, 32 );
    QPainter painter( &pixmap );
    painter.setCompositionMode( QPainter::CompositionMode_SourceIn );
    painter.fillRect( pixmap.rect(), QColor( 255, 0, 0, 200 ) );
    painter.end();
    dropdown->setIcon( QIcon( pixmap ) );
  }
  else {
    dropdown->setIcon( QIcon( ":/icons/1downarrow.svg" ) );
  }
}

bool TranslateBox::eventFilter( QObject * watched, QEvent * event )
{
  if ( watched == translate_line && event->type() == QEvent::InputMethod ) {
    auto imEvent   = static_cast< QInputMethodEvent * >( event );
    m_imeComposing = !imEvent->preeditString().isEmpty();
    if ( m_imeComposing ) {
      completer->popup()->hide();
    }
    else {
      // Committing or cancelling preedit does not necessarily change the text,
      // so no search update may arrive to restore the hidden suggestions.
      // This filter runs before QLineEdit applies the event, so defer the
      // reconciliation until the updated text is visible to the check.
      QTimer::singleShot( 0, this, [ this ]() {
        updatePopupVisibility();
      } );
    }
  }
  else if ( watched == translate_line && event->type() == QEvent::KeyPress ) {
    auto keyEvent   = static_cast< QKeyEvent * >( event );
    QWidget * popup = completer->popup();

    // The Qt::Popup keyboard grab used to route key events through the popup, where
    // QCompleter::eventFilter handled the navigation. Without the grab the events
    // arrive at the line edit directly, so the navigation keys are re-routed to the
    // popup. Other keys (typing, Enter) stay with the line edit, which also keeps
    // the input method working while the popup is open.
    switch ( keyEvent->key() ) {
      case Qt::Key_Up:
      case Qt::Key_Down:
      case Qt::Key_PageUp:
      case Qt::Key_PageDown:
        if ( popup->isVisible() ) {
          QApplication::sendEvent( popup, event );
          return true;
        }
        break;
      case Qt::Key_Escape:
        if ( popup->isVisible() ) {
          m_popupDismissed = true;
          popup->hide();
          return true;
        }
        break;
      default:
        // Any other key means the user keeps typing, so a previously
        // dismissed popup may be shown again by setModel().
        m_popupDismissed = false;
        break;
    }
  }
  return QObject::eventFilter( watched, event );
}

QLineEdit * TranslateBox::translateLine()
{
  return translate_line;
}

QWidget * TranslateBox::completerWidget()
{
  return completer->popup();
}

void TranslateBox::rightButtonClicked()
{
  const bool show = !completer->popup()->isVisible();
  setPopupEnabled( show );
  // An explicit close must survive the next asynchronous result update;
  // typing again clears the dismissal in eventFilter().
  m_popupDismissed = !show;
}
void TranslateBox::setSizePolicy( QSizePolicy::Policy hor, QSizePolicy::Policy ver )
{
  setSizePolicy( QSizePolicy( hor, ver ) );
}
