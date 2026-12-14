/* This file is (c) 2026 GoldenDict contributors
 * Part of GoldenDict. Licensed under GPLv3 or later, see the LICENSE file */

#pragma once

#include <QAbstractItemView>
#include <QApplication>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QDebug>
#include <QGuiApplication>
#include <QInputDevice>
#include <QMouseEvent>
#include <QScroller>
#include <QStringList>
#include <QStyleHints>
#include <QTimer>
#include <memory>

namespace TouchScroll {

/// Keeps the panning of the view from reaching the view as mouse input, while
/// leaving genuine mouse input alone.
///
/// A view does not accept QTouchEvent itself, so Qt treats the finger movement as
/// unhandled and additionally synthesizes a mouse press / move / release sequence
/// for it (AA_SynthesizeMouseForUnhandledTouchEvents). While a finger pans, those
/// moves must not reach the view: they would extend the selection, start a drag &
/// drop, and the trailing release would produce a click. The release is swallowed
/// with the moves because it often arrives after the scroller has already gone
/// back to Inactive (short flick, or the finger held still before lifting).
///
/// The press needs the same treatment when the guard is used with TouchGesture:
/// letting it through would select the row (and emit selectionChanged(), which
/// triggers a lookup in the favourites pane) before the pan is even recognized.
/// Such a press is therefore buffered and replayed only when the gesture turns out
/// to be a tap, or right before the context menu opens on a long press. When the
/// guard is used with LeftMouseButtonGesture the scroller already delays and
/// withholds the press itself, so the guard only adds the long press detection.
///
/// A finger that stays still opens the context menu, the way a right click would,
/// which is what makes room for "Move Up"/"Move Down" on a device without mouse
/// buttons.
///
/// Use this only for views that must keep drag & drop with a mouse. For plain
/// lists prefer enableTouchScrolling().
class PanGuard: public QObject
{
public:
  PanGuard( QScroller * scroller, QWidget * widget, bool deferPress ):
    QObject( widget ),
    m_scroller( scroller ),
    m_widget( widget ),
    m_deferPress( deferPress )
  {
    m_longPressTimer.setSingleShot( true );

    const int platformInterval = QGuiApplication::styleHints()->mousePressAndHoldInterval();
    m_longPressTimer.setInterval( platformInterval > 0 ? platformInterval : 600 );
    connect( &m_longPressTimer, &QTimer::timeout, this, [ this ] {
      postContextMenu();
    } );

    if ( m_scroller ) {
      connect( m_scroller, &QScroller::stateChanged, this, [ this ]( QScroller::State state ) {
        if ( state == QScroller::Dragging || state == QScroller::Scrolling ) {
          m_longPressTimer.stop();
          m_pendingPress.reset();
          m_panning = true;
        }
      } );
    }
  }

protected:
  bool eventFilter( QObject *, QEvent * ev ) override
  {
    switch ( ev->type() ) {
      case QEvent::TouchBegin:
      case QEvent::TouchCancel:
        m_longPressTimer.stop();
        m_panning         = false;
        m_swallowSequence = false;
        m_pendingPress.reset();
        return false;

      case QEvent::ContextMenu:
        // Some platforms (Windows) already turn a press-and-hold into a context
        // menu of their own; do not post a second one in that case. Deliver a
        // buffered press first so the row under the finger is selected for the
        // menu.
        m_longPressTimer.stop();
        replayPendingPress();
        return false;

      case QEvent::MouseButtonPress:
      case QEvent::MouseMove:
      case QEvent::MouseButtonRelease:
        return filterMouseEvent( static_cast< QMouseEvent * >( ev ) );

      default:
        return false;
    }
  }

private:
  bool filterMouseEvent( QMouseEvent * ev )
  {
    if ( ev->source() != Qt::MouseEventSynthesizedByQt ) {
      // Genuine mouse input starts an interaction of its own.
      m_longPressTimer.stop();
      m_panning         = false;
      m_swallowSequence = false;
      m_pendingPress.reset();
      return false;
    }

    if ( m_replayingPress ) {
      return false;
    }

    const QScroller::State state = m_scroller ? m_scroller->state() : QScroller::Inactive;

    if ( state == QScroller::Dragging || state == QScroller::Scrolling ) {
      m_longPressTimer.stop();
      m_pendingPress.reset();
      m_panning = true;
    }

    if ( ev->type() == QEvent::MouseButtonPress && state != QScroller::Dragging
         && state != QScroller::Scrolling ) {
      // A new touch sequence starts with the press; TouchBegin is not delivered
      // to plain lists (they do not accept touch events).
      m_panning         = false;
      m_swallowSequence = false;
    }

    if ( m_panning || m_swallowSequence ) {
      return true;
    }

    switch ( ev->type() ) {
      case QEvent::MouseButtonPress:
        m_pressPos    = ev->position();
        m_pressGlobal = ev->globalPosition();
        m_longPressTimer.start();
        if ( m_deferPress ) {
          // Keep the press until we know it is a tap and not the beginning of
          // a pan; see the class comment.
          m_pendingPress.reset( static_cast< QMouseEvent * >( ev->clone() ) );
          return true;
        }
        return false;

      case QEvent::MouseMove:
        // A finger that keeps moving is not holding still: no long press.
        if ( ( ev->position() - m_pressPos ).manhattanLength() > QApplication::startDragDistance() ) {
          m_longPressTimer.stop();
          if ( m_deferPress ) {
            // A moving finger will not become a tap; drop its pending press.
            m_pendingPress.reset();
            m_panning = true;
          }
        }
        return m_deferPress && ( m_panning || m_pendingPress );

      case QEvent::MouseButtonRelease:
        m_longPressTimer.stop();
        if ( m_deferPress ) {
          // Tap confirmed: deliver the buffered press right before the release
          // so the view sees a normal click sequence.
          replayPendingPress();
          return false;
        }
        return false;

      default:
        return false;
    }
  }

  void replayPendingPress()
  {
    if ( !m_pendingPress ) {
      return;
    }

    std::unique_ptr< QMouseEvent > press = std::move( m_pendingPress );
    m_pendingPress.reset();

    if ( !m_widget ) {
      return;
    }

    m_replayingPress = true;
    QCoreApplication::sendEvent( m_widget, press.get() );
    m_replayingPress = false;
  }

  void postContextMenu()
  {
    if ( !m_widget ) {
      return;
    }

    // Keep the rest of this sequence away from the view, otherwise lifting the
    // finger would click the row the menu was opened for.
    m_swallowSequence = true;

    // With a deferred press, select the row under the finger before the menu
    // acts on the selection.
    replayPendingPress();

    // For a QAbstractScrollArea the event is delivered to the viewport and then
    // handled by the scroll area itself, which emits customContextMenuRequested()
    // with viewport coordinates - exactly like a right click.
    QContextMenuEvent ev( QContextMenuEvent::Mouse, m_pressPos.toPoint(), m_pressGlobal.toPoint() );
    QCoreApplication::sendEvent( m_widget, &ev );
  }

  QScroller * m_scroller  = nullptr;
  QWidget * m_widget      = nullptr;
  QTimer m_longPressTimer;
  bool m_deferPress       = false;
  bool m_replayingPress   = false;
  std::unique_ptr< QMouseEvent > m_pendingPress;

  /// A pan happened (or is happening) for the current touch sequence.
  bool m_panning = false;

  /// The sequence was turned into a context menu; its remaining events must not
  /// reach the view.
  bool m_swallowSequence = false;

  QPointF m_pressPos;
  QPointF m_pressGlobal;
};

} // namespace TouchScroll

namespace TouchScrollDetail {

inline void prepareView( QAbstractItemView * view )
{
  // QScroller works with pixel deltas; per-item scrolling would make the
  // content jump from one row to the next instead of following the finger.
  view->setVerticalScrollMode( QAbstractItemView::ScrollPerPixel );
  view->setHorizontalScrollMode( QAbstractItemView::ScrollPerPixel );
}

/// True when Qt has registered a touch screen with the platform. Machines driven
/// with keyboard and mouse only then keep their exact previous behaviour: no
/// gesture is grabbed, so a left button drag still rubber-band selects.
inline bool hasTouchScreen()
{
  const auto devices = QInputDevice::devices();
  for ( const QInputDevice * device : devices ) {
    if ( device->type() == QInputDevice::DeviceType::TouchScreen ) {
      return true;
    }
  }
  return false;
}

/// Logs the pointing devices Qt knows about, once per run. When touch scrolling
/// does not kick in on a machine that has a touch screen, this line in gd_log.txt
/// tells whether Qt registered the screen at all - the question that decides
/// whether a platform's touch events ever reach us.
inline void logPointingDevices()
{
  static bool logged = false;
  if ( logged ) {
    return;
  }
  logged = true;

  QStringList devices;
  for ( const QInputDevice * device : QInputDevice::devices() ) {
    devices << QStringLiteral( "%1(type %2)" ).arg( device->name() ).arg( int( device->type() ) );
  }

  qDebug() << "touch scrolling: pointing devices =" << devices.join( QStringLiteral( ", " ) )
           << "| touch screen detected =" << hasTouchScreen();
}

} // namespace TouchScrollDetail

/// Makes an item view usable on a touch screen: a finger drag pans the content
/// instead of selecting rows, a finger tap still clicks, and a finger that
/// stays still opens the context menu.
///
/// LeftMouseButtonGesture is used on purpose: QScroller then takes the whole
/// synthesized mouse stream away from the view (including the press), so a pan
/// never selects or clicks anything. Measured cost: a real mouse click is still
/// delivered immediately, a touch tap gets the platform mouse press delay
/// (~50 ms), and dragging with the left mouse button pans instead of
/// rubber-band selecting - which is why views that need drag & drop must use
/// enableTouchScrollingPreservingMouseDrag() instead.
inline void enableTouchScrolling( QAbstractItemView * view )
{
  if ( !view ) {
    return;
  }

  TouchScrollDetail::logPointingDevices();

  if ( !TouchScrollDetail::hasTouchScreen() ) {
    // Keyboard and mouse only: leave the view exactly as it was, a left button
    // drag keeps rubber-band selecting.
    return;
  }

  TouchScrollDetail::prepareView( view );
  QScroller::grabGesture( view->viewport(), QScroller::LeftMouseButtonGesture );

  // QScroller already withholds the press while a pan is possible; the guard
  // only adds long press detection for the context menu. It has to be installed
  // after grabGesture() so the scroller is already attached.
  view->viewport()->installEventFilter(
    new TouchScroll::PanGuard( QScroller::scroller( view->viewport() ), view->viewport(), false ) );
}

/// Same as enableTouchScrolling(), but keeps genuine mouse drag & drop working
/// (rubber-band selection, reordering). Use it for views that must stay
/// reorderable with a mouse.
///
/// Note for macOS: grabbing TouchGesture also sets WA_AcceptTouchEvents, and
/// Qt's cocoa plugin interprets that as "give me raw touches from the trackpad"
/// (NSTouchTypeMaskIndirect) - Qt itself avoids setting it for that reason.
/// Its touch conversion is still written for the trackpad (qcocoa / qmultitouch_mac
/// anchors the first touch to the mouse position), so whether the touch screen of
/// a MacBook Pro reports anything usable here is not known yet. logPointingDevices()
/// prints what Qt registered, which is the first thing to look at if touch
/// scrolling does not work on such a machine.
inline void enableTouchScrollingPreservingMouseDrag( QAbstractItemView * view )
{
  if ( !view ) {
    return;
  }

  TouchScrollDetail::logPointingDevices();

  if ( !TouchScrollDetail::hasTouchScreen() ) {
    // Keyboard and mouse only: nothing to do, and in particular do not set
    // WA_AcceptTouchEvents (see the note about macOS below).
    return;
  }

  TouchScrollDetail::prepareView( view );
  QScroller::grabGesture( view->viewport(), QScroller::TouchGesture );

  // grabGesture() enables WA_AcceptTouchEvents on the viewport; the guard has to
  // be installed after it so the scroller state is already correct when the
  // synthesized mouse events arrive. With TouchGesture the press reaches the
  // guard directly, so it defers it until the gesture is known to be a tap.
  view->viewport()->installEventFilter(
    new TouchScroll::PanGuard( QScroller::scroller( view->viewport() ), view->viewport(), true ) );
}
