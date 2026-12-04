# Depth sheet: testing the live environment mesh

`ARammsDepthSheet` turns the scene camera's depth stream into a live 3D mesh, rebuilt about
5 times a second. Near objects are drawn in front of a background layer. Behind each object that
layer carries the floor or wall on flat, so there is no hole in its shape. Each near object is drawn as an upright box fitted to its
depth samples, not as rough triangles. The camera's colour image is painted onto the shapes; a
switch in the settings menu turns that off.

It is a prototype: each rebuild shows the latest frame only, with no fusion of earlier frames.

## What you need

- RammpUI built with this plugin (rebuild `RammpUIEditor` after pulling).
- [ramms-tools](https://github.com/rammp-org/ramms-tools) with the `depthsheet` test command, installed
  with `pip install -e .` (see its README).

## Try it with the fake room (no robot)

1. Open RammpUI, open `/Game/Maps/Map_UI` and press Play.
2. Open the console (`` ` ``) and run:

   ```
   Ramms.DepthSheet 1
   ```

3. In a terminal (PowerShell or bash, **not** the Unreal console), stream the fake depth camera:

   ```
   ramms-ui-bridge-test depthsheet --seconds 0
   ```

   This streams a room (floor, walls, ceiling) with a box sliding left and right and a second box
   turned at an angle, as the scene
   camera. Ctrl+C stops it. While it runs, it replaces the scene camera image.

4. Look at the world origin. The camera sits 1.2 m up, facing +X. The room runs from X = 0 to 4.5 m,
   and the box is about 2 m out. If your view is elsewhere, press F8 to eject and fly there.

You should see:

- the floor, walls and ceiling as one mesh, with the camera image on it (the checked floor);
- the yellow box in front of the wall, moving, drawn as a solid box with its camera colours. Its size should match
  the real one, 60 x 60 x 70 cm. The log shows each fitted box (`LogRammsDepthSheet: 1 box(es)`, then
  its centre and size) whenever the number of boxes changes;
- a ball on the right, which the sliding box passes in front of. It is drawn as a box squared to the
  camera, about 56 cm a side, and stays put (and whole) while the sliding box hides part of it;
- a second, blue box standing still to the left, turned 35 degrees to the camera, so two of its faces
  are in view. It should be fitted at that angle, at its real size (50 x 40 x 100 cm), with nothing
  guessed: seen from a corner, its depth is measured, not guessed;
- a plain grey patch on the wall and floor behind the box, which is the filled-in background (the
  camera never saw it, so it gets no image). There is no hole, and no "curtain" hanging from the
  box's edges to the wall. The box's hidden back faces are plain grey for the same reason.

Turn the camera image off in the settings menu (gear, **3D view**, **Camera image on the 3D scene**)
and everything is drawn plain grey and lit.

Options for the test command: `--noise 10` adds 10 mm of depth noise, `--still` holds the box still,
and `--rate 5` sends 5 frames a second.

## With the real robot

Start the bridge as usual, so `camera/scene/depth` is streaming, then run `Ramms.DepthSheet 1`. The
sheet reads the intrinsics and pose the bridge sends on the depth frames.

## Turning it on and off

| From | How |
| --- | --- |
| Console or a key binding | `Ramms.DepthSheet` toggles; `Ramms.DepthSheet 1` / `Ramms.DepthSheet 0` |
| Blueprint (for a UI button) | `Set Depth Sheets Enabled`, `Toggle Depth Sheets`, `Are Depth Sheets Enabled` |
| One placed actor | `Set Depth Sheet Enabled`, `Toggle Depth Sheet`, `On Depth Sheet Toggled` event |

If the level has no `RAMMS Depth Sheet` actor, turning it on spawns one. To tune it, place one in
the level and change its settings under **RAMMS | Depth Sheet**.

## Settings worth knowing

| Setting | Default | What it does |
| --- | --- | --- |
| Depth Stream ID | (scene depth) | Which depth stream to read |
| Update Rate Hz | 5 | Rebuilds per second |
| Sample Stride | 4 | Uses every Nth depth pixel. Lower is finer and slower |
| Min / Max Depth | 20 / 600 cm | Ignores depths outside this range |
| Max Depth Jump Ratio | 0.06 | Cuts the mesh where depth jumps by more than 6% (object edges) |
| Fill Behind Objects | on | The background layer behind near objects |
| Fill Max Object Width | 0.35 | The widest object filled behind, as a fraction of the image width |
| Remember Background | on | While the camera holds still, remembers the furthest surface seen at each point and draws it behind whatever stands in front, however wide. Forgotten when the camera moves (2 cm or 1 degree) |
| Background Forget Seconds | 8 | Something standing in front this long becomes the background |
| Draw Objects As Boxes | on | Each near object as an upright box, not triangles |
| Box Depth Guess | 1 | How deep to make a box, as a fraction of its width (the camera sees only its front). It never reaches past the wall behind it |
| Track Boxes | on | Follows each box from frame to frame: smooths it, joins the pieces it is cut into, keeps it while hidden |
| Box Hold Seconds | 10 | How long a hidden or out-of-view box is kept |
| Box Gone Seconds | 0.4 | How long a box is kept once the camera sees through where it was |
| Box Size / Move Smoothing | 0.5 / 0.1 s | Smoothing of a box's size, and of its place and turn |
| Box Snap Down | 25 cm | Reaches a box down to the floor under it, when the floor is at most this far below |
| Show Camera Image | on | Paints the camera image on. Follows the settings menu switch |
| Color Stream ID | (from the depth stream's camera) | Which colour stream to paint on |
| Material | (none) | Your own material, drawn while the camera image is off. With the image on, `M_DepthSheetCamera` draws |

## Your own material

The settings switch **Camera image on the 3D scene** picks the material: on, `M_DepthSheetCamera` with the
camera image; off, your own Material (or `M_DepthSheetCamera` with the image turned down, if you set none).

The sheet makes a dynamic instance of the material in use and sets two parameters on it, if they exist:

| Parameter | Type | Value |
| --- | --- | --- |
| `CameraTexture` | Texture | The latest colour camera image |
| `CameraImageAmount` | Scalar | 1 with the camera image on, 0 with it off |

The mesh carries:

- **UV0**: the camera image coordinates of each vertex, so `CameraTexture` sampled with UV0 lands on
  what the camera saw.
- **Vertex colour**: white. **Alpha** is 1 where the camera saw the surface, 0 where it is a guess
  (the filled-in background, a box's hidden faces). `M_DepthSheetCamera` blends the image by
  `CameraImageAmount × VertexColor.A`, so guessed parts stay plain.
- **Polygroups**: 0 seen background, 1 filled-in background, 2 object (sheet), 3 box.

Leave the material's colour override off (the actor does): the engine's vertex colour material is
missing in a packaged game and crashes it.

## If nothing appears

The actor's **Status** field (and the `LogRammsDepthSheet` lines in the log) says what it is
waiting for:

- *no camera provider has the stream*: nothing is streaming depth. Start the test command or the bridge.
- *has no intrinsics and pose*: the depth frames are missing the `intrinsics` / `transform` metadata.
- *waiting for depth bytes*: normal for the first moment after turning it on.
- Empty status but nothing visible: the mesh is at the camera's pose, which may be out of view.

Blueprint can read the boxes of the last rebuild with `Get Object Boxes`: each box's world centre,
size, rotation, and how much of its depth was guessed.

## Known limits

- Boxes are only drawn for objects narrower than Fill Max Object Width, with at least Min Box Samples
  samples. The background (floor, walls) is still a sheet, not boxes.
- A box seen face-on has its depth (front to back) guessed: the camera only sees the front and top.
  Seen from a corner, its depth is measured.

- The background is filled row by row, so a hidden corner (two walls meeting behind an object) is
  bridged with a flat surface.
- Objects wider than Fill Max Object Width are treated as background, and keep a hole behind them.
- No memory of earlier frames. Fusing frames into a volume (TSDF) is the planned next step.
