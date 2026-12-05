# Pointer tools

Menus that open at the pointer, over the score: the **pointer menu** (a search field and the
view's commands with their keys) and the **ring menu** (up to eight commands around the pointer
for the item under it, one of them "More…" = today's full context menu).

## Rules this module keeps (FD-109)

FontDaw runs upstream's `shortcuts_v2` since the upstream merge (FD-109): no UiActions and no
`src/context` shortcut contexts. This module is built only from what that system offers:

- Its commands are `rcommand` commands (`pointertoolscommands.h`), registered as
  `src/arrangement` does. No UiActions, no `shortcuts.xml` entries, no new shortcut contexts, no
  change in `muse/`.
- No key is bound in this module. The pointer menu opens from **Tools → Command menu**; the ring
  from the existing context-menu route.
- One setting turns the ring on or off:
  `pointertools/ringMenuOnSecondaryClick`, on by default (Preferences → Advanced, "Ring menu on secondary click"). Off: the
  secondary click, the Menu key and Shift+F10 open today's context menu, unchanged.
- The keys shown next to each command come from shortcuts v2's register
  (`CommandShortcutsKeyLookup`, FD-143): the current layout's keys, with the user's changes.

## Parts

| File | What it does |
|---|---|
| `pointertoolsmodule.*` | module and per-window context: registers the parts below |
| `pointertoolscommands.h`, `internal/pointertoolscommandsregister.*`, `…commandsstate.*` | the command "Command menu" (open the pointer menu) and when it is enabled |
| `ipointertoolsconfiguration.h`, `internal/pointertoolsconfiguration.*` | the setting above |
| `ipointertoolscontroller.h`, `internal/pointertoolscontroller.*` | handles the commands; tells the QML layer to open the pointer menu |
| `icommandindex.h`, `internal/commandindex.*` | the command index: merges sources, drops disabled commands, adds keys and sections |
| `internal/icommandindexsource.h`, `internal/rcommandindexsource.*` | the source of commands: every `rcommand` command of the view's modules |
| `internal/icommandkeylookup.h`, `internal/commandshortcutskeylookup.*` | keys for a command, from shortcuts v2's register (FD-143) |
| `internal/commandsections.*` | data: which section of the menu a command is in |
| `internal/commandsearch.*` | ranking for the search field (pure function) |
| `iringmenuprovider.h`, `internal/ringmenuprovider.*` | which ring applies to the selection, and its slots |
| `internal/ringmenutables.*` | data: the ring's commands per item (one note, several notes, audio) |
| `qml/MuseScore/PointerTools/` | `PointerMenuModel`, `RingMenuModel`: the models of the two pop-ups |

**Why only commands in the index:** since the upstream merge (FD-109) every action is an
`rcommand` command, so the menu lists commands only. Their keys come from shortcuts v2's command
shortcuts (FD-143).

**Where the pop-ups live:** in the view, beside today's `ContextMenuLoader`. `NotationView.qml`
loads `PointerToolsLayer.qml` with a `Loader` by URL, so the score view does not import this
module. The hook is in `onShowContextMenuRequested`, which every route to the context menu passes
(the context-menu event in `AbstractNotationPaintView::event`, Shift+F10 through
`openContextMenuOfSelection`, `handleRightClick` before Qt 6.9). `notationviewinputcontroller.cpp`
is not changed: in note input the secondary click still removes the note and asks for no menu.

## Tests

`tests/`, built in the unit-test configuration (the module needs no module that configuration
turns off). The UTest block of `SetupConfigure.cmake` is not edited.
