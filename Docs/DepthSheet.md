# Depth sheet: testing the live environment mesh

`ARammsDepthSheet` turns the scene camera's depth stream into a live 3D mesh, rebuilt about
5 times a second. Near objects are drawn in front of a background layer. Behind each object that
layer carries the floor or wall on flat, so there is no hole in its shape. The filled-in part is
drawn dimmer, because it is a guess.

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

   This streams a room (floor, walls, ceiling) with a box sliding left and right, as the scene
   camera. Ctrl+C stops it. While it runs, it replaces the scene camera image.

4. Look at the world origin. The camera sits 1.2 m up, facing +X. The room runs from X = 0 to 4.5 m,
   and the box is about 2 m out. If your view is elsewhere, press F8 to eject and fly there.

You should see:

- the floor, walls and ceiling as one coloured mesh, coloured from near (orange) to far (blue);
- the box in front of the wall, moving;
- a dimmer patch on the wall and floor behind the box, which is the filled-in background. There is
  no hole, and no "curtain" hanging from the box's edges to the wall.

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

## Colours

`Ramms.DepthSheet.Color camera|normal|distance` in the console, `Set Depth Sheets Color Mode` from a Blueprint, or **Color Mode** on a placed actor:

| Mode | What you see |
| --- | --- |
| Camera image (default) | The scene camera's image on the sheet. It's a copy taken with each depth frame, so the picture stays on the geometry it was taken with rather than sliding as the robot moves. The filled-in background behind objects is grey, because the camera saw the object there, not the wall. So is anything the depth camera saw but the colour camera didn't. With no colour frames, the sheet falls back to Distance. |
| Surface direction | Coloured by which way each surface faces in the world (its normal), so the floor, walls and the sides of objects each get their own colour. |
| Distance | Near (orange) to far (blue). |

The image is projected through the colour camera's own intrinsics and pose when its stream has them. Otherwise the colour image is taken to be registered to the depth, and the depth image's coordinates are used. While it shows the camera image, the sheet asks the stream bridge for every stream's frame bytes, not just depth.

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
| Filled Brightness | 0.5 | Brightness of the filled-in part. 1 draws it like the rest |
| Color Mode | Camera image | See **Colours** |
| Material | `M_DepthSheet` (unlit; camera image, surface direction or distance) | Use your own material. The mesh's UVs are the colour image's (the depth image's with no colour); vertex alpha is 1 where the colour image saw the point |

## If nothing appears

The actor's **Status** field (and the `LogRammsDepthSheet` lines in the log) says what it is
waiting for:

- *no camera provider has the stream*: nothing is streaming depth. Start the test command or the bridge.
- *has no intrinsics and pose*: the depth frames are missing the `intrinsics` / `transform` metadata.
- *waiting for depth bytes*: normal for the first moment after turning it on.
- Empty status but nothing visible: the mesh is at the camera's pose, which may be out of view.

## Known limits

- The background is filled row by row, so a hidden corner (two walls meeting behind an object) is
  bridged with a flat surface.
- Objects wider than Fill Max Object Width are treated as background, and keep a hole behind them.
- No memory of earlier frames. Fusing frames into a volume (TSDF) is the planned next step.
