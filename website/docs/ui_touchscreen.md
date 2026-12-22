# Touch screen

A few touch friendly behaviours are enabled when Qt reports a touch screen to the application. On a machine without one nothing changes: the gestures below are not grabbed at all, so a mouse or a trackpad keeps behaving exactly as before.

## Panes

The Search pane (matched words), the Results pane (dictionaries the word was found in), the History pane and the Favorites pane can be scrolled by dragging a finger over them:

* a finger drag pans the list, with kinetic scrolling;
* a tap still selects the entry it lands on;
* while a finger pans, no entry is selected or clicked, so the article is not switched by accident;
* a long press opens the context menu of the pane. That is how a device without mouse buttons reaches commands such as `Move Up` / `Move Down` in [Favorites](ui_favorites.md).

## Article area

The article is rendered by an embedded browser (Chromium), which handles touch input by itself: dragging scrolls, pinching zooms, double tapping selects a word.

A long press on the article shows the browser's own compact menu (usually just `Copy`), not the GoldenDict context menu. Tap the `…` entry of that menu to get the GoldenDict menu with the lookup and favorites commands, so looking a word up or adding it to Favorites from the article takes two taps.

With a hardware keyboard, selecting a word in the article and pressing `Enter` looks it up in the current tab, `Ctrl+Enter` in a new tab - see [Shortcuts](ui_shortcuts.md).

!!! note
    `Double-click translates the word clicked` refers to a mouse double click. A double tap on a touch screen does not trigger it.
