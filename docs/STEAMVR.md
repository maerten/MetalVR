# SteamVR

MetalVR's SteamVR driver makes the headset `metalvrd` drives one of SteamVR's own. Windows SteamVR, running under
MetalSharp's Wine, lists it as a headset (an Oculus Rift CV1 shows as "Oculus Rift CV1"), and SteamVR games and
SteamVR Home render into it. OpenXR games don't need SteamVR: they use MetalVR's OpenXR runtime directly.

## How it works

SteamVR loads `driver_metalvr.dll` into its server process, `vrserver.exe`. The driver:

- connects to `metalvrd` on the loopback port, as the OpenXR runtime does, and registers one HMD with the
  headset's name, refresh rate, per-eye render size and field of view. With MetalFX upscaling on, the render size
  it recommends is the headset's divided by the factor and `metalvrd` scales the eyes back up; the driver reads the
  setting from `vrserver.exe`'s environment, where a `[game.exe]` section of Mullion's config does not apply
  ([METALSHARP_WINE.md](METALSHARP_WINE.md#metalfx-upscaling-in-vr));
- sends SteamVR the head's pose about 500 times a second;
- takes SteamVR's frames in **direct mode**. SteamVR's compositor renders each eye into textures the driver made.
  These are Mullion shared textures, so `metalvrd` opens the same Metal textures and shows each frame with its own
  lens correction and reprojection. SteamVR's own distortion is switched off (the identity).

With a Rift's sensors (RIFT.md) the driver also registers each sensor as a tracking reference, which SteamVR shows as
a base station where the sensor stands, once the sensor has seen the headset.

Each `Present` from the compositor waits for SteamVR's sync texture, then waits on a Direct3D 11 fence until the
compositor's drawing into the eye images is done (up to 100 ms), and only then sends the frame to `metalvrd` as one
projection layer. The sync texture's keyed mutex orders only the driver's own GPU queue, not `metalvrd`'s: without
the fence, `metalvrd` could read half-drawn eye images, which show as flashing magenta, red, green or blue blocks and
lines. The compositor's next frame starts at the headset's next refresh, as `metalvrd` paces it.

Nothing orders the game's own drawing into its eye images, though, which happens in the game's process. Read right
away, an image often still holds the picture it had three frames before, under the new frame's pose, and the view
steps back for a frame. So each frame goes to `metalvrd` one `Present` later, with the pose it was drawn with; the
headset still reprojects it to where the head is when it is shown. `metalvrd` also checks each composed frame's
picture: one identical to what its image held last time, while the frame before was different, has not been drawn
yet, and `metalvrd` waits up to 8 ms for the drawing before leaving the frame out. Run `metalvrd --verbose` to see
how often that happens (`undrawn:` and `stale:` lines).

## Setting it up

1. Install MetalVR (`install.sh`). It copies the driver folder into
   `~/.metalsharp/metalvr-runtime/lib/metalvr/steamvr/metalvr`.
2. Start SteamVR once, so the prefix has an `openvrpaths.vrpath`, then quit it.
3. Register the driver with the Steam prefix's SteamVR:

   ```
   ~/.metalsharp/metalvr-runtime/bin/metalvr steamvr
   ```

   `metalvr steamvr --off` takes it out again. The file as it was before the first change is kept beside it as
   `openvrpaths.vrpath.metalvr-orig`. The same command keeps the Steam client itself out of VR (below); quit Steam
   and start it again after it (the command says so when Steam is running).
4. Start `metalvrd` (for a headset on the Mac's own display, its script: `metalvr-rift start`,
   `metalvr-lighthouse start` or `metalvr-psvr2 start`; see its guide in [headsets/](headsets/README.md)), then
   start SteamVR.

SteamVR needs `metalvrd` running when it starts. Without it the driver reports no headset, and SteamVR says so.

## Requirements and limits

- SteamVR, and the driver inside it, must run on Mullion's Direct3D 11 (MetalSharp's `dxmt` pipeline): the
  driver's textures are Mullion shared textures.
- Only one application can show on the headset at a time. While SteamVR's compositor holds `metalvrd`'s session,
  an OpenXR game started outside SteamVR waits; a game started from SteamVR goes through SteamVR.
- SteamVR's compositor, the driver and the applications share Direct3D resources between processes, which Mullion
  does only for a VR runtime: `MULLION_METALVR=1` has to be in the environment SteamVR and its applications start
  with. `metalvr steamvr` sets it in the Steam prefix's user environment (`HKCU\Environment`), which Wine gives every
  Windows process it starts in the prefix, however Steam was started; `metalvr steamvr --off` takes it out. Mullion
  has this from aaf2tbz/mullion `998c32a6` (MetalSharp-Wine's `src/mullion`). Without it an application runs but is
  black in the headset, and logs `Failed to open frame info buffer (D3D11)!`; SteamVR itself does not start ("SteamVR
  Fail", error 461; `vrcompositor.txt` has `Failed to create shared frame info constant buffer!`). A Steam that was
  running before `metalvr steamvr` has no such variable to pass on, so the command also writes it to
  `.metalsharp/launch.env` in SteamVR's folder and in its `bin/win64`, which MetalSharp Wine applies to the programs
  there as they start.
- The Steam client must not join SteamVR as a VR application of its own. It does so through its `openvr_api.dll`,
  to draw itself in the headset, and under Wine that stalls its main loop for good a few seconds after SteamVR
  starts: Steam's windows load forever, and SteamVR, which asks Steam before it loads an application's controller
  bindings, gets no answer, so applications get no controller input. `metalvr steamvr` keeps `steam.exe` alone from
  loading that DLL (a per-application Wine override; games use their own copy). The cost: Steam does not show itself
  in the headset, and writes an assert dump about the DLL when it starts.
- The controllers are registered as the ones in the user's hands, which `metalvrd` names (`metalvr_headsets.h`,
  [HEADSETS.md](HEADSETS.md)): SteamVR's own Touch profile with the CV1's, Rift S's, Quest 2's or Quest 3's models;
  its Index controller profile, with each finger's curl and the hand skeleton; or its Vive controller profile.
  The Steam Frame's controllers are shown as ringless Touch controllers until SteamVR's own names for them are known,
  and the PlayStation VR2's Sense controllers as Touch controllers named for the Sense, with the driver's own models
  of them (`resources/rendermodels` in the driver's directory), whose buttons, triggers and sticks move.
  A Quest and its controllers have the names SteamVR's own Quest driver gives them, and a Quest's or Rift's tracking
  system is named "oculus": games older than SteamVR's input profiles choose the controllers they show by it, and show
  Vive wands for a name they do not know.
  Which ones they are is read when SteamVR starts the driver: a headset that connects later with other controllers
  needs SteamVR started again. Battery levels show where the headset reports them (ALVR's headsets).
- With the Rift's sensors the controllers and the headset are tracked in position; without them, and on the other
  headsets MetalVR drives itself, the headset is tracked in rotation only, at a fixed seated height, and the
  controllers are placed beside the body.
- SteamVR covers the whole view with a fade color when it judges the application's frames or the tracking not good
  enough, and with MetalVR it never lifts that fade: the headset shows one flat color (teal). `metalvr steamvr`
  turns both fades off (`steamvr.doNotFadeToGrid`, `steamvr.forceFadeOnBadTracking`).
- SteamVR takes the Windows session for locked unless Windows says it is not, and Wine did not answer that
  (`WTSQuerySessionInformation`, `WTSSessionInfoEx`). In a locked session SteamVR marks the headset's pose invalid in
  the poses a game draws with. A game that minds, such as Skyrim VR, then shows a fixed view. MetalSharp's Wine answers
  it since December 2026; for an older one `metalvr steamvr` sets `steamvr.allowDisplayLockedMode`.
- A game in the headset is never focused on the Mac: while it is the frontmost application, its frames and SteamVR's
  hold each other up. The driver marks the game's window (the window property `__wine_metalsharp_vr_application`), and
  Wine's Mac driver then gives the focus back to the application that had it, does not take it again, and does not
  move or confine the cursor. Clicks on the window, and keys after one, are passed to the game. The game has the focus
  until the driver finds it, a second or so after it loads SteamVR's client. With a Wine that does not know the
  property, its window only stops taking the focus. `"unfocusedGameWindows": false` under `driver_metalvr` in
  `steamvr.vrsettings` turns it off.
- MetalSharp starts a game on its MetalVR route through the game's VR launch entry (`steam://launch/<id>/VR`). A
  game without VR support still starts flat: Subnautica: Below Zero, for one, ships no OpenVR runtime.

## When it doesn't work

SteamVR writes the driver's messages, each starting with `metalvr:`, to `vrserver.txt` in Steam's `logs` folder
inside the prefix (`drive_c/Program Files (x86)/Steam/logs`).

| Message | Meaning |
| --- | --- |
| `metalvrd is not running` | Start `metalvrd` first, then SteamVR. |
| SteamVR says "SteamVR Fail" (error 461) | Its compositor shares no Direct3D resources: run `metalvr steamvr` again, then quit Steam and start it again. |
| SteamVR closes as a game starts, and has no headset the next time | Its watchdog ends it when a driver does not return for 10 seconds, and blocks the driver ("safe mode"). Drivers before this fix waited for a game's window while the game was loading. `metalvr steamvr` lifts the block; so does starting MetalVR in MetalSharp. |
| Room Setup opens at every start | The driver gives SteamVR a room for a streamed headset (`config\metalvr\room.vrchap`, from the headset's play area); older drivers gave none. |
| `D3D11CreateDevice failed` / `shared texture … failed` | SteamVR isn't running on Mullion's Direct3D 11. |
| `metalvrd's session is held by another application` | An OpenXR game is showing on the headset; close it. |
| `format N is not one the headset can show` | The compositor asked for a texture format the server can't open. |
