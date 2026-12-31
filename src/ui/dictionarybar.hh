#pragma once

#include <QToolBar>
class QMainWindow;
#include <QSize>
#include <QList>
#include <QHash>
#include <QIcon>
#include <QString>
#include <QTimer>
#include "dict/dictionary.hh"
#include "config.hh"

namespace Instances {
struct Group;
}

/// A bar containing dictionary icons of the currently chosen group.
/// Individual dictionaries can be toggled on and off.
class DictionaryBar: public QToolBar
{
  Q_OBJECT

public:

  /// Constructs an empty dictionary bar
  DictionaryBar( QWidget * parent, const unsigned short & maxDictionaryRefsInContextMenu_ );

  /// Sets dictionaries to be displayed in the bar. Their statuses (enabled/
  /// disabled) are taken from the configuration data.
  void setDictionaries( const std::vector< sptr< Dictionary::Class > > & );
  void setMutedDictionaries( QSet< QString > * mutedDictionaries_ )
  {
    mutedDictionaries = mutedDictionaries_;
  }
  const QSet< QString > * getMutedDictionaries() const
  {
    return mutedDictionaries;
  }

  enum class IconSize {
    Small,
    Normal,
    Large,
    Custom,
  };

  void setDictionaryIconSize( IconSize size );

  /// Sets the pixel size applied when IconSize::Custom is requested.
  void setCustomIconSize( int size )
  {
    customIconSize = size;
    setDictionaryIconSize( IconSize::Custom );
  }

  void updateToGroup( const Instances::Group * grp,
                      QSet< QString > * allGroupMutedDictionaries,
                      Config::Class & cfg,
                      bool isPopup = false );

signals:

  /// Signalled when the user decided to edit group the bar currently
  /// shows.
  void editGroupRequested();

  /// Signal for show dictionary info command from context menu
  void showDictionaryInfo( const QString & id );

  /// Signal for show dictionary headwords command from context menu
  void showDictionaryHeadwords( Dictionary::Class * dict );

  /// Signal for open dictionary folder from context menu
  void openDictionaryFolder( const QString & id );

  /// Signal to close context menu
  void closePopupMenu();

  /// Signal to show status bar message (used instead of direct status bar calls)
  void showStatusBarMessage( const QString & message, int timeout = 3000 );

private:

  QSet< QString > * mutedDictionaries;

  // In temporary selection, shift+click capture selections.
  std::optional< QSet< QString > > tempSelectionCapturedMuted;

  void selectSingleDict( const QString & id );

  /// Updates the action's icon according to its checked state: full-color
  /// when checked, dimmed (lower opacity) when unchecked. The dimmed variant
  /// is alpha-blended, so it fades naturally into both light and dark
  /// backgrounds without relying on Qt style sheets.
  void applyActionIcon( QAction * action, bool checked );

  // how many dictionaries should be shown in the context menu:
  const unsigned short & maxDictionaryRefsInContextMenu;
  std::vector< sptr< Dictionary::Class > > allDictionaries;
  /// All the actions we have added to the toolbar
  QList< QAction * > dictActions;
  /// Full-color icons keyed by action, used when the action is checked.
  QHash< QAction *, QIcon > fullIcons;
  /// Dimmed (reduced-opacity) icons keyed by action, used when unchecked.
  QHash< QAction *, QIcon > dimmedIcons;
  QAction * maxDictionaryRefsAction;

  QSize normalIconSize; // cache icon size set by stylesheet provided by user

  int customIconSize = 24; // pixel size used when IconSize::Custom is requested

protected:

  void contextMenuEvent( QContextMenuEvent * event );

private slots:

  void mutedDictionariesChanged();

  void actionWasTriggered( QAction * );

  void showContextMenu( QContextMenuEvent * event, bool extended = false );

public slots:

  void dictsPaneClicked( const QString & );
};
