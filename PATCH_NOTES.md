# MQ2Events Patch Notes

## 2026-07-17 - Native event manager

### Changed

- Moved the MQ2Events manager UI into the plugin as a native ImGui window.
- Added `/event gui`, `/event manager`, and `/mq2events` to open the native event manager.
- Removed the Lua manager/launcher; use `/event gui` or `/mq2events` instead.
- Added plugin-specific ImGui IDs so a still-running legacy Lua manager cannot merge its controls into the native manager window.

## 2026-07-17 - Standalone OOC phrase matching

### Changed

- OOC triggers that begin at the start of the quoted message, such as `#*#says out of character, 'CC#*#`, now also match the same phrase later in that OOC message when it appears as a standalone phrase.
- The generated OOC phrase match remains case-tolerant for simple triggers and rejects embedded word matches such as `succor`, `succeed`, and `ccpls`.

## 2026-07-05 - Safer startup, per-event toggles, and manager UI

### Added

- Added an event manager UI.
- The manager can:
  - edit the shared `MQ2Events.ini` or the current character's `MQ2Events_<Character>.ini`
  - add new events
  - edit trigger text
  - edit command text
  - enable or disable individual events
  - delete events with a confirmation popup
  - save and reload MQ2Events
  - start or stop global MQ2Events explicitly

### Changed

- MQ2Events now loads disabled by default.
- Events do not fire until `/event on` is used.
- Loading the plugin while already in-game now loads trigger definitions immediately, but still keeps execution disabled.
- `/event on` now loads trigger definitions if they have not been loaded yet.
- `/event load` now marks triggers as loaded so later `/event on` does not miss them.

### Added commands

```eqcommand
/event enable <name>
/event disable <name>
```

- Disabled events remain in the INI but are not registered with the trigger matcher.
- Existing events without an `enabled=` line default to enabled for backward compatibility.

### Fixed

- Fixed an issue where `/event on` could enable MQ2Events with no triggers loaded if the plugin was loaded after already entering the game.
- Hardened plugin unload behavior to avoid stale trigger callbacks.
- Added shutdown guards around trigger feeding and command execution.
- Fixed a bad `EventArg7` pointer assignment.
- Replaced unsafe string copies with truncated safe copies.
- Prevented chat trigger processing while MQ2Events is disabled.
- Fed both incoming-chat and displayed-chat callbacks into the trigger matcher so OOC-style lines are seen reliably.
- Added a short duplicate guard so the same chat line does not fire twice when both chat callbacks receive it.
- Added case-tolerant matching for simple text triggers, so Tractor's `CC` OOC trigger also catches `cc` and mixed-case variants.
- Queued all matching event commands instead of keeping only one pending command. This fixes setups like Tractor's camp-check INI where the same `CC` trigger exists for multiple zones and each command performs its own `${Zone.ID}` check.
- Tightened duplicate protection so a case-insensitive trigger variant cannot queue the same named event twice from one chat line.

### Safety note

Individual events may be enabled in the INI, but MQ2Events still has a global off switch. Nothing fires until global events are turned on with:

```eqcommand
/event on
```

Closing the Lua GUI does not turn events off. Use the GUI's `Stop Events` button or `/event off` when you want to disable event firing.
