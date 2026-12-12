# Changelog

## 0.6.1

- Restore either save from a fresh game instance when selected in the Windows
  Pause menu. Return to title waits for a new input after a failed restore.
- Offer the other save as a separate choice when a restore fails.
- Cycle weapons with the mouse wheel during gameplay.
- Drag the city map with a hand cursor and highlight options on mouse hover.

## 0.6.0

- Outline district names and keep their positions stable while panning.
- Show paint shops on the minimap and use compact keyboard and mouse hints.
- Use a brighter gameplay crosshair and an arrow in the map and Pause menus.
- Group Pause settings and add adjustable mouse aiming sensitivity.
- Browse dialogue and pager messages with previews from the Pause menu.
- Choose a manual save or mission autosave from Pause.

## 0.5.3

- Reset the mission script and smooth camera when reloading a chapter
  so in-game autosave restoration starts from the same state as the launcher.

## 0.5.2

- Draw each district name once, with clearer text on a dark backing.
- Smooth analog and mouse panning and reduce the work needed to redraw the map.
- Use off-white place markers on the city map and HUD minimap.
- Lay out controller and keyboard map hints in a single row.

## 0.5.1

- Keep place markers for the current level. They survive save and resume
  and checkpoint restores, and clear when the level ends or a new one starts.

## 0.5.0

- Expand the city map and move modes, display options and legend into a toggleable panel.
- Switch map hints to the active input device, with pixel-art controller prompts.
- Add variable-speed stick panning, mouse drag and wheel zoom.
- Save manual place markers by city, independent of Navigator pins.
- Improve district label placement and paint shop icons.

## 0.4.2

- Route map pins to the reachable street on the same tile when the road
  on the other level cannot be reached.

## 0.4.1

- Route across bridges with sloped pavement approaches, including the
  crossing between Law Island and Estoria in Liberty City.
- Make both navigation lines brighter and outline them for contrast on the
  city map and minimap.

## 0.4.0

- Ease the Smooth driving camera forward in the direction of travel at speed.
- Route over short paved joins and better match ramps at street edges.
- Show separate mission and pin routes, clear pins on arrival, and mark
  paint shops on the city map.
- Move the minimap to the lower left, above subtitles.
- Add a pixel crosshair for mouse-enabled controls and retain mouse aim
  while a held shot passes through the player or outside the game view.

## 0.3.4

- Record the chapter’s starting random seed, camera mode, and pager timing
  in new checkpoints and use those values during restoration.

## 0.3.3

- End a failed checkpoint replay after the first verification failure. Full-render
  replay can still be requested with the launcher parameter in START-HERE.txt.

## 0.3.2

- Add a launcher option to restore the latest mission autosave directly.
- Offer a mission autosave after a failed manual restore even when the saves
  belong to different chapters.

## 0.3.1

- Apply the chapter's pager and radio settings when continuing directly from
  the launcher or the title screen.
- Retry the same checkpoint with full rendering if accelerated replay fails
  validation. Offer the same chapter's mission autosave if the manual save
  still fails. Neither attempt writes to the checkpoint files.
- Send a verified autosave recorded on the final frame of a chapter to the
  results screen. Log which part of checkpoint verification failed.

## 0.3.0

First OpenGTA Modern Windows x64 preview, based on upstream OpenGTA 0.2.0
and subsequent upstream development. This release collects the changes from
the earlier test builds.

### Controls and presentation

- Added widescreen, borderless fullscreen, and a smoother driving zoom that
  widens with speed. Classic mode keeps the original camera and 4:3 framing.
- Added direct movement on foot with WASD, arrow keys, or the Xbox left stick.
  Added mouse aiming and firing, F to enter or exit vehicles in the Modern
  layout, and remappable keyboard bindings.
- Added analog acceleration and braking on Xbox triggers. Controller, mouse
  and keyboard remain available in the same session.
- Added a pause menu with audio levels, controls, camera, minimap, subtitle
  timing, mission autosaves and key bindings.

### Navigation and progress

- Added the city map with Paper map, Player marker, and Navigator modes.
  Navigator can display the route on both the city map and minimap, including
  covered streets. It also supports a player-placed pin.
- Added Save and exit, Continue, and mission autosaves on by default. Improved
  checkpoint restore speed for existing saves.
- Added extended subtitle timing and Recent dialogue in the pause menu.

### Fixes

- Fixed low camera heights that could cause a divide-by-zero crash aboard
  trains, including the reported southbound ride in Liberty City level 2.
- Fixed a held Xbox A press advancing through multiple title menu actions.
- Fixed cases where audio did not begin until after a later in-game event.

### Installation

- Run `OpenGTA.exe` from the extracted ZIP. The launcher reuses the game data
  and saves from earlier preview builds. For a fresh installation, supply
  Rockstar's 2002 Windows re-release. See [START-HERE.txt](START-HERE.txt).

### Versioning

Tags match `CMakeLists.txt` and use upstream's numeric format, such as `0.3.0`.
Within the 0.x preview series, fixes use patch releases such as `0.3.1` and
feature updates use minor releases such as `0.4.0`.
