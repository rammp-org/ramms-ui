# RammsUI

Core UI plugin for the **RAMMP** robotics project, built on Unreal Engine 5.7. Provides a full widget library, camera visualization pipeline, GPU-accelerated 3D projection (PGM), robot command dispatch, orientation-aware layout management, a data-asset theme system, and a central event bus.

**Depends on:** [RammsStreaming](../RammsStreaming) (bridges external RMSS streams into the camera pipeline).

## Architecture

```mermaid
flowchart TB
    subgraph External["External Systems"]
        RMSS["RMSS Server<br/>(Python / ROS)"]
        RemoteAPI["UE Remote Control<br/>HTTP :30010 / WS :30020"]
    end

    subgraph Streaming["RammsStreaming Plugin"]
        Sink["URammsStreamSink<br/>(TCP :30030)"]
        Bridge["URammsStreamCameraBridge<br/>demand-driven forwarding"]
    end

    subgraph Providers["Camera Providers"]
        ProvBase["URammsCameraProviderBase<br/>(actor-based)"]
        ProvComp["URammsCameraProviderComponent<br/>(component-based)"]
        IProvider{{"IRammsCameraProvider<br/>OnCameraFrameReady"}}
    end

    subgraph Projection["Projection Pipeline"]
        ProjMgr["URammsCameraProjectionManager<br/>auto-discover · create · link"]
        Projector["URammsCameraProjectorComponent"]
        Decal["UDecalComponent<br/>2D decal projection"]
        PGM["Projective Grid Mesh<br/>3D RGBD reconstruction"]
    end

    subgraph Subsystem["URammsUISubsystem (World Subsystem)"]
        Registry["Robot Controller<br/>Registry"]
        EventBus["Event Bus<br/>(delegates)"]
        PropStore["Property Store<br/>(key-value)"]
        ThemeMgr["Theme Manager<br/>SetTheme / Dark / Light"]
    end

    subgraph Controllers["Robot Controllers"]
        IRobot{{"IRammsRobotController"}}
        RobotActor["Robot Actor<br/>(BP or C++)"]
    end

    subgraph Widgets["UI Widget Layer"]
        LayoutHost["URammsLayoutHost<br/>orientation · crossfade"]
        LayoutBase["URammsLayoutBase<br/>slot injection"]
        CamWidget["URammsCameraWidget<br/>Fullscreen / Windowed / Corner"]
        StatusPanel["URammsStatusPanel"]
        ArmCtrl["URammsArmController"]
        RammpGen1Ctrl["URammsRammpGen1Controller"]
        Toolbar["URammsToolbar"]
        OtherW["Other Widgets<br/>(Button, Slider, TextBlock, …)"]
    end

    subgraph Style["Theme System"]
        StyleAsset["URammsUIStyle<br/>(DataAsset)"]
        ThemeLib["URammsThemeLibrary<br/>(static BP library)"]
    end

    %% External → Streaming
    RMSS -- "binary frames" --> Sink
    Sink --> Bridge
    RemoteAPI -. "commands / queries" .-> Subsystem

    %% Bridge → Provider interface
    Bridge --> IProvider
    ProvBase --> IProvider
    ProvComp --> IProvider

    %% Provider → Camera Widget (2D display)
    IProvider -- "texture + metadata" --> CamWidget

    %% Provider → Projection (3D scene)
    IProvider -- "texture + metadata" --> ProjMgr
    ProjMgr -- "creates & manages" --> Projector
    Projector --> Decal
    Projector --> PGM

    %% Subsystem ↔ Controllers
    RobotActor --> IRobot
    IRobot -- "register" --> Registry
    EventBus -- "commands" --> IRobot
    IRobot -- "state" --> EventBus

    %% Subsystem ↔ Widgets
    EventBus <-- "events / state" --> Widgets
    ThemeMgr -- "propagate style" --> Widgets

    %% Layout
    LayoutHost -- "inject pool widgets" --> LayoutBase
    LayoutBase -- "contains" --> CamWidget
    LayoutBase -- "contains" --> StatusPanel

    %% Widgets → Subsystem (commands)
    ArmCtrl -- "SendCommand" --> EventBus
    RammpGen1Ctrl -- "SendCommand" --> EventBus
    Toolbar -- "OnToolbarItemClicked" --> EventBus

    %% Theme
    StyleAsset --> ThemeMgr
    ThemeLib -. "create / reset / copy" .-> StyleAsset

    %% Status panel reads state
    EventBus -- "OnRobotStateChanged" --> StatusPanel
    PropStore -- "OnPropertyChanged" --> StatusPanel
```

### Data flow summary

| Path | Flow |
|---|---|
| **Camera frames** | RMSS → StreamSink → Bridge → `IRammsCameraProvider` → CameraWidget (2D) / ProjectionManager (3D) |
| **Robot commands** | Widget → `URammsUISubsystem` → `IRammsRobotController` actor |
| **Robot state** | Controller → `OnRobotStateChanged` → StatusPanel / any subscriber |
| **Theme changes** | `SetTheme()` → subsystem propagates to all live `URammsBaseWidget` instances |
| **Layout transitions** | `URammsLayoutHost` detects orientation or receives request → crossfade → reparent pool widgets |
| **Remote control** | HTTP/WS → UE Remote Control API → `URammsRemoteBridge` → subsystem / widgets |

## Port Assignments

| Service | Port |
|---|---|
| UE Remote Control HTTP | 30010 |
| UE Remote Control WebSocket | 30020 |
| RMSS Binary Streaming | 30030 |

---

## Camera System

Provider → Widget → Display architecture with demand-driven data forwarding.

```
Internal:   URammsCameraProviderBase ──► URammsCameraWidget ──► Display Mode
External:   RMSS Stream ──► URammsStreamCameraBridge ──► IRammsCameraProvider ──► URammsCameraWidget
```

| Class | Role |
|---|---|
| `IRammsCameraProvider` | Interface — any actor can provide camera frames via `OnCameraFrameReady` |
| `URammsCameraProviderBase` | Actor-based provider with socket and transform support |
| `URammsCameraProviderComponent` | Actor component implementing `IRammsCameraProvider` |
| `URammsStreamCameraBridge` | Bridges RammsStreaming sink → `IRammsCameraProvider`; demand-driven raw-data forwarding, auto-registers streams with intrinsics (and lens model: `distortion_model`, `d`)/extrinsics/group/role metadata. Tracks channel→stream_id mapping and re-registers when a stream_id override, or the intrinsics or lens, change mid-session. |
| `URammsCameraWidget` | Display widget — **Fullscreen / Windowed / Corner** modes, aspect-ratio maintenance, collapsible header, drag-to-move, multi-view (RGB / Data / SideBySide / Overlay), material-based data visualization |

---

## 2D Projection — Deferred Decal

Real-time camera-feed projection onto scene surfaces using Deferred Decals.

| Class | Role |
|---|---|
| `URammsCameraProjectorComponent` | Per-camera projector — internal `UDecalComponent` driven by projection material |
| `URammsCameraProjectionManager` | Auto-discovers providers, creates projectors, links depth streams, propagates settings |

### How it works

1. **Provider discovery** — Manager scans for `IRammsCameraProvider` actors and components on `BeginPlay` + deferred timer.
2. **Projector creation** — One `URammsCameraProjectorComponent` per color stream. Depth-only streams are linked to color projectors but never get their own decal.
3. **Decal rendering** — Each projector creates a `UDecalComponent` positioned at the camera extrinsic (world pose). The frustum extent is computed from intrinsics and `MaxProjectionDistance` (a fisheye's is a cube: it sees to and past 90°).
4. **Material reprojection** — The deferred decal material (`RammsProjection.ush`) samples the camera texture and reprojects it into world space using the camera intrinsics, lens model and pose vectors.
5. **Stencil masking & edge fade** — Per-projector stencil value and UV-space edge fade prevent bleeding.

### Projection surfaces

The projectors draw on whatever surfaces carry the target stencil; the plugin has the pieces of a robot-centred ellipsoid (the project places them, e.g. RammpUI's `BP_CameraProjection`). Both face in: from outside, the near side is back-facing and culled, so the robot stays in view and the far inside wall takes the projection; from inside it is a 360° room.

- **`StaticMeshes/half_ellipsoid`**: the lower half, a bowl (150 × 100 × 100 cm radii) open at the top, its rim at its origin.
- **`StaticMeshes/ellipsoid_top`**: the upper half, the bowl mirrored up, on a **`URammsProjectionDomeComponent`** attached to the bowl at its rim. Cameras that see above their own height (fisheyes) land on it. Each frame it stretches vertically so that its top is the **Ellipsoid top height** setting (`URammsUserSettings::EllipsoidTopHeightCM`, 1 m by default) above the rim in world centimetres, whatever the bowl's scale; at 0 it hides, leaving the bowl. It also hides with the bowl (`SetHiddenInGame` on it, which does not reach children by itself). Off `bHeightFromSettings`, it keeps its own `HeightCM`.
- **A plane** (any static mesh, e.g. the engine's `Plane`) tagged **`RammsProjectionPlane`**: the **Plane size** setting (`URammsUserSettings::PlaneSizeCM`, 10 m by default) sizes it, side to side, around its origin.

### Material parameters

| Parameter | Type | Description |
|---|---|---|
| `CameraTexture` | Texture | Current video frame |
| `Intrinsics` | Vector4 | `(fx, fy, cx, cy)` — camera calibration in pixels |
| `ImageSize` | Vector4 | `(width, height, 0, 0)` |
| `CameraWorldPos` | Vector3 | Extrinsic world position |
| `CameraForward` / `CameraRight` / `CameraUp` | Vector3 | Extrinsic orientation axes |
| `FadeWidth` | Scalar | Normalized edge fade `[0..0.5]` |
| `TargetStencil` | Scalar | Scene stencil mask (0 = no filtering) |
| `CameraModel` | Scalar | The lens model (`ERammsCameraModel`): 0 pinhole, 1 Brown-Conrady, 2 equidistant fisheye |
| `Distortion` | Vector4 | Brown-Conrady `(k1, k2, p1, p2)`; equidistant `(k1, k2, k3, k4)` |
| `Distortion2` | Vector4 | Brown-Conrady `(k3, k4, k5, k6)` |
| `LensLimit` | Scalar | Where the lens model stops (`GetLensLimit`): equidistant θ, Brown-Conrady r² (0 = no limit) |

### Lens models

A camera is projected through the lens model its stream says it has: in the metadata `intrinsics`, `distortion_model` and `d`, in ROS `CameraInfo` terms (a producer forwarding a `CameraInfo` sends its `distortion_model` and `d` as they are). `URammsStreamCameraBridge` reads them into `FRammsCameraStreamInfo::CameraModel` and `Distortion`, the projector passes them to the material, and `RammsProjection.ush` maps each surface point through the model (`Ramms_ProjectCameraFromWorldModel`):

| `distortion_model` | `ERammsCameraModel` | A ray θ off the optical axis lands |
|---|---|---|
| none, `pinhole`, or `plumb_bob` / `rational_polynomial` with every coefficient 0 | `Pinhole` | `f tan θ` from the principal point |
| `plumb_bob` (k1 k2 p1 p2 k3), `rational_polynomial` (k1 k2 p1 p2 k3 k4 k5 k6), `brown_conrady` | `BrownConrady` | the pinhole point moved by the radial and tangential terms, as OpenCV's `projectPoints` |
| `equidistant`, `fisheye`, `kannala_brandt` | `Equidistant` | `f θd`, `θd = θ (1 + k1 θ² + k2 θ⁴ + k3 θ⁶ + k4 θ⁸)`: OpenCV's fisheye polynomial, with θ the angle from the optical axis (`atan2(r, z)`), so past 90° too. `cv::fisheye::projectPoints` takes `atan(r / z)`, which folds a ray behind the camera's plane into the front: the two agree in front of the camera |

- **Why it matters.** Pinhole and fisheye part quickly: 45° off axis is `1.0 f` against `0.79 f`, and the edge of a 150° lens (76°) `4.0 f` against `1.3 f`. A fisheye projected as a pinhole puts everything but the middle of its image in the wrong direction.
- **Where the model stops.** The polynomials are fitted over the lens's field of view and turn back beyond it, and can rise again further out, which would draw the world far outside the view onto the image a second time. `URammsCameraProjectorComponent::GetLensLimit` finds each lens's first turn once (for Brown-Conrady also any pole of the rational term), and the shader projects nothing beyond it (`LensLimit`).
- **A lens that changes** while the stream runs (new intrinsics, model or size, which the bridge re-registers in place) reaches the stream's projector with its next frame (`RefreshCalibration`).
- **An unknown model** is projected as a pinhole, with a warning in `LogRammsStreamBridge`.
- **A colour stream without intrinsics** borrows its depth stream's as a pinhole (*Calibration from the depth stream*, below).
- **Pinhole only, still:** the 3D depth view's colour (`RammsPGM.ush`), the point cloud and the depth sheet sample the colour image through a pinhole. Their cameras (RealSense) are pinhole ones.

`ramms-bag` (ramms-tools) sends a bag's other cameras, the fisheyes among them, either converted to a pinhole image (`--convert auto`) or as recorded with their model (`--convert none`), which this projects directly.

### Manager configuration

| Property | Default | Description |
|---|---|---|
| `ProjectionMaterial` | — | Deferred Decal material (Translucent) |
| `bAutoCreateProjectors` | `true` | Auto-discover providers and create projectors |
| `ExcludeStreamIDs` | — | Stream IDs to skip |
| `DefaultMaxDistance` | 5000 cm | Frustum max depth |
| `DefaultFadeWidth` | 0.05 | Edge fade (5%) |
| `DefaultTargetStencil` | 200 | Decal stencil value |

### Depth stream auto-linking

**Primary: GroupID + Role matching.** The manager links depth streams to color projectors by matching `GroupID` (set in stream metadata) and checking `StreamRole`. A depth stream (`StreamRole::Depth`) is linked to the color projector in the same group that has `StreamRole::Color` (falling back to `!bIsDepth` only when role is `Other`/unset). When a depth stream is linked, its `DepthFormat` (from `FRammsCameraStreamInfo`) is applied to the projector via `ApplyDepthStreamFormat()`, automatically configuring `DepthScaleToCM` (e.g. 0.1 for uint16-mm → cm).

**Fallback: channel ± 100 convention (deprecated).** For legacy streams without group/role metadata, the manager falls back to the old `channel + 100` convention (e.g. `stream/0` → `stream/100`).

Auto-linking occurs at three points: initial projector creation (`CreateProjectorsForProvider`), runtime stream activation (`OnCameraStreamStatus`), and first-frame depth delivery (`OnCameraFrameReady`).

---

## 3D Projection — Projective Grid Mapping (PGM)

Real-time RGBD point-cloud reconstruction projected into the 3D viewport.

| Class | Role |
|---|---|
| `URammsCameraProjectorComponent` | Per-camera projector with two rendering paths (see below) |
| `URammsCameraProjectionManager` | Manages multiple projectors — auto-discovers providers, propagates settings, dynamic projector creation |

### GPU mode (default, `bGPUAccelerated = true`)

Static grid mesh + World Position Offset material reads the depth texture and deprojects vertices in the vertex shader via `RammsPGM.ush`. No CPU readback.

- **Exact depth texels.** Each grid vertex carries the UV of its depth pixel's centre, and the shader reads that texel with `Load`. The streamed depth texture is bilinear, and a filtered sample between a near and a far pixel, or between a pixel and a hole (0), is a depth that isn't there: vertices in mid-air at edges, and pulled toward the camera next to holes.
- **No return is never geometry.** A depth of 0 is invalid whatever the nearest depth is, so a nearest depth of 0 cm doesn't put vertices at the camera.
- **The edge limit drops only the far side of a jump.** A vertex is collapsed when a valid neighbour (the four along the grid, and the two along the diagonal the triangles use) is nearer and farther away than the limit. The near object keeps every vertex, so thin things (chair legs, poles) stay, and the background loses one cell along the silhouette. Neighbours without depth aren't checked: triangles touching them are already discarded. The limit is per depth pixel of grid spacing, so it means the same at every 3D detail.
- **Colour** is the camera image at the parallax-corrected point (`RammsPGM_Color`, using `SensorBaselineY`), with the same depth units as the geometry.
- **Calibration from the depth stream.** When the colour stream has no intrinsics or pose (some producers, such as the RAMMP UI bridge, put them on the depth frames only), the projector takes the linked depth stream's, scaled to the colour image, and follows the depth stream's pose updates. Without either, the fallback is a 90° horizontal field of view with square pixels.
- **Not in scene captures; lighting optional.** The depth view is hidden from scene captures (the simulated robot cameras aren't made to see it). It is unlit, and by default takes no part in others' lighting (no shadow, ray tracing, reflection or sky captures, indirect or distance-field lighting), each of which would run its vertex shader again. `bDepthViewLighting` / `SetDepthViewLighting` turn that on.

### CPU mode (fallback)

Per-frame vertex position + color computation from raw RGBD data on the CPU.

### `RammsPGM.ush` shader

Deprojection from depth, parallax-corrected RGB UV lookup, NaN degenerate-vertex collapse, neighbor edge-stretch check.

**Material parameters:** `DepthTexture`, `CameraTexture`, `PGMIntrinsics`, `PGMImageSize`, `PGMDepthConfig`, `PGMParallax`, `PGMColorIntrinsics`, `PGMGridStep`, `PGMDepthUnnormalize`.

`PGMDepthUnnormalize` is automatically derived from `DetectedDepthFormat` (set via stream info) or the depth texture's pixel format (`PF_G16` → 65535.0, otherwise 1.0). This ensures uint16 depth textures (which are GPU-normalized to [0,1]) are correctly rescaled.

**Projector properties:** `Decimation`, `SensorBaselineY`, `MaxEdgeStretchCM`, `DepthScaleToCM`, `MinDepthCM` / `MaxDepthCM`, `DetectedDepthFormat`, `SyncThresholdMS` for frame synchronization. `DetectedDepthFormat` is configured by `ApplyDepthStreamFormat()` when a depth stream is linked.

### Point cloud (`DepthRenderStyle = Points`)

The same depth and colour, intrinsics, sync and depth range, drawn as one small quad per sampled depth pixel, facing the viewer, instead of a mesh over them: nothing is stretched across a jump in depth, so there is no edge limit, and a pixel with no valid depth has no point. GPU only, like the GPU mesh: the grid of quads is built once (four vertices per point, all at the origin; UV0 the pixel's centre, UV1 the corner) and `M_PointCloud`'s World Position Offset reads the depth texture (an exact texel, no filtering) and places each corner via `RammsPointCloud.ush`. It needs vertex texture fetch, as the GPU mesh does, and no compute shaders, so it runs wherever the mesh does (Vulkan on Linux arm64 and Android, Metal on iOS).

`SetDepthRenderStyle(Mesh | Points)` and `SetPointCloudStyle(FRammsPointCloudStyle)` on `URammsCameraProjectionManager` (or a single projector) switch and restyle it at runtime. `FRammsPointCloudStyle`:

| Field | |
|---|---|
| `SizeCM` | Each point's width |
| `MinPixels` | The smallest a point is drawn on screen, however far away, so far points don't fall between pixels |
| `Decimation` | 1 every depth pixel, 2 every second in each direction, ... Its own, not the mesh's `Decimation` |
| `ColorMode` | `Camera` (the colour camera, parallax-corrected as the mesh is), `Distance` (a colour ramp over the depth range in use), `Height` (a ramp over `HeightMinCM`..`HeightMaxCM` above the manager's actor), `Solid` (`SolidColor`) |
| `bRound` | Round points (alpha-tested), or square ones |
| `FadeStartCM`, `FadeEndCM` | Distance fade, from the depth camera (the projection point, not the viewer): past `FadeStartCM` the points thin out, none left from `FadeEndCM`. Each point has a fixed random rank (a hash of its depth pixel), so the cloud thins steadily rather than shimmering (the project runs without temporal AA, which a per-pixel dither would need); the points still drawn shrink to half their size across the fade, softening its edge. Dropped points are collapsed in the vertex shader, so they cost nothing to shade. Off when `FadeEndCM` is not past `FadeStartCM` |
| `DistanceScale`, `ReferenceDistanceCM` | Growth with distance from the depth camera: a point is `SizeCM * (distance / ReferenceDistanceCM) ^ DistanceScale` wide (`MinPixels` still applies). 0 (the default) every point `SizeCM`; 1 in step with the distance, as the camera's pixels grow, so far surfaces fill in as near ones do; up to 2. `ReferenceDistanceCM` is 1 m by default |

The material is `PointCloudMaterial`, `/RammsUI/Materials/M_PointCloud` by default (cooked with `/RammsUI/Materials`). Its parameters are the mesh's (`DepthTexture`, `CameraTexture`, `PGMIntrinsics`, `PGMImageSize`, `PGMDepthConfig`, `PGMParallax`, `PGMColorIntrinsics`, `PGMDepthUnnormalize`) and `PointSize` (size, min pixels, round, colour mode), `PointSolidColor`, `PointColorRange` (the distance ramp's ends, the height ramp's ends in world Z), `PointDistance` (fade start, fade end, distance scale, reference distance).

Cost: four vertices and one depth fetch per vertex for each point. A 640 x 480 depth image is 76,800 points (307,200 vertices) at decimation 2, and four times that at 1.

---

## Layout System

Orientation-aware layout management with crossfade transitions and a shared widget pool.

### `URammsLayoutHost` — root widget

- **Widget pool:** shared `URammsBaseWidget` instances are reparented into the active layout's `NamedSlot` containers on every transition.
- **Orientation detection:** auto-detects portrait / landscape from viewport aspect ratio.
- **Pair mapping:** `PortraitLayoutMap` (`TMap<FName, FName>`) + suffix fallback (`_Portrait` / `_Landscape`) for orientation variants.
- **Crossfade:** overlay-based animated transition (`CrossfadeDuration`, default 0.3 s).

```cpp
enum class ERammsOrientationOverride { Auto, ForceLandscape, ForcePortrait };
```

| Delegate | Signature |
|---|---|
| `OnLayoutTransitionStarted` | `(FName NewLayout, FName PreviousLayout)` |
| `OnLayoutTransitionCompleted` | `(FName NewLayout, FName PreviousLayout)` |
| `OnOrientationChanged` | `(ERammsOrientation NewOrientation)` |

### `URammsLayoutBase` — layout base class

Abstract base for individual layouts. Auto-discovers injection slots (`NamedSlot`, `Overlay`, `SizeBox`) via `DiscoverSlots()`. Provides `InjectWidget()`, `ClearSlot()`, and `RequestLayoutTransition()`.

### Floating panels — `URammsSimLayout` with `bFloatingPanels`

The robot HUD's default layout (`URammsSimLayout`, spawned by `URammsControlHUDSubsystem`) puts each panel in a `URammsFloatingPanel` the user arranges. On by default; turn it off with `URammsControlHUDSettings::bFloatingPanels` (Project Settings > Plugins > Ramms Control HUD) to get the fixed columns back.

- **Title bar:** drag it to move the panel, `-` / `+` to minimise it to the bar, `x` to hide it, the arrow (↗) to pop it out into a window of its own. Close that window to dock the panel back.
- **Resize grip:** the bottom-right corner of the robot panel and any provider panel.
- **Panel tray (top centre):** a slim strip with a button per panel, each marked with its state: ● shown, ▬ minimised, ○ hidden, ↗ in its own window. Click a shown panel to hide it, a hidden one to show it, a minimised one to restore it, and a popped-out one to bring its window forward. After a divider come **Hide all** / **Show all** and **Reset**.
- **Remembered per user.** Each panel's place, size, minimised / hidden / popped-out state and window rectangle are stored in `Saved/Config/<Platform>/GameUserSettings.ini` (`URammsHUDLayoutUserSettings`), never in the project config. A panel's place is a fraction of the room the viewport leaves around it, so a panel against an edge stays there when the window is resized.
- **Console:** `ramms.UI.ResetLayout` and `ramms.UI.Panels [show|hide|toggle]`.
- **Pop-outs** are desktop only. They are turned off by `URammsControlHUDSettings::bAllowPopOut` and whenever the command line asks for Pixel Streaming, which streams only the game viewport. Keyboard focus moves into a popped-out window when you click it, so click back into the game view to drive with the keyboard.

### The Sim look — `ERammsHudLook`

The HUD has two looks. **Classic** is the default and is what every project had before the switch existed. **Sim** is opt-in, per project:

```ini
; Config/DefaultGame.ini
[/Script/RammsUI.RammsControlHUDSettings]
Look=Sim
```

The look is a property of the theme (`URammsUIStyle::HudLook`), so the shared widgets a theme styles follow it and nothing changes for a widget whose theme does not ask. With `Look=Sim` the HUD builds its theme with `URammsUIStyle::CreateSimTheme`: a copy of the `Style` asset (for its fonts, and whatever the look does not set) with the Sim look's tokens over it. A theme asset whose own `HudLook` is Sim is used as it is (`ApplySimLook` turns one into the other in the editor). The HUD stays in the Sim look when `URammsUISubsystem::SetTheme` changes the theme of everything else.

What the Sim look changes:

- **Robot panel in tabs.** `URammsControlHUDSettings::Tabs` maps control-surface groups to tabs (Drive, Safety, Curb, Chassis, Arm, View, Sim by default). A group no tab names gets a tab of its own; a tab the robot has nothing for is left out. A tab shows a dot while a status under it wants attention.
- **One-line rows.** A slider row is label, −, slider, +, value. The slider has a track and a fill; an amber tick marks the live reading against the thumb's target. Clicking the value resets it.
- **Choices on show.** An Off / On control is a switch. An Enum of up to four choices is a segmented control. Longer ones keep the steppers.
- **Actions side by side**, two or three to a line, in three weights: `PrimaryControls` are filled, `DangerControls` are red, the rest are plain. Both lists take control ids with `*` as a wildcard.
- **Sticks and pads two to a line**, each with its caption under it.
- **Status strip (top left):** a chip per control in `StatusControls` that the robot has (`safety.state`, `drive.mode`, `curb.phase`, `sim.running` by default). The strip, the prompts and the tray's buttons follow the robot the panel shows, and exist only in the floating layout.
- **Prompts (bottom centre):** what a Text control reports while its severity is above Info, such as a crossing paused for the rider. A prompt fades in and out (`PromptFadeSeconds`, 0.2 s) and stays up for at least `PromptMinSeconds` (1.5 s), so one the robot raised and cleared within a moment can still be read. `bShowPrompts` turns them off.
- **Sticks follow the robot.** A stick nobody is holding shows what its two controls are commanded by any other source (keys, a gamepad, a script), so the drive stick moves whenever the robot is driven. `URammsSurfaceJoystick::bMirrorCommand` turns this on for one stick in the Classic look; `GetMirroredValue` reads it.
- **Tray actions:** a button on the panel tray per Action control in `TrayControls` that the robot has, a divider between two of different groups, and "Reset layout" in place of "Reset". By default the robot's stops come first (`safety.estop`, `safety.reset`, `safety.power_loss`, `safety.power_restore`), then `sim.pause`. `TrayConditions` says, by another control's reading, when one is shown at all (`ShowValues`) and when it has something to do (`WhenValues`): two controls next to each other whose shown readings part between them take turns in one place. By default that is two places for the four stops, each showing the one action of its pair the state allows (`safety.state`: 0 running, 1 e-stop, 2 power lost, 3 both): **E-stop** at 0 and 2, **Reset E-stop** at 1 and 3 -- at 3 drawn disabled, its tooltip saying to restore power first, as the robot refuses the reset with no power; **Cut power** at 0 and 1, **Restore power** at 2 and 3. Shown with nothing to do, a button is drawn disabled and its tooltip says why (`WhyNot`, else "not while ..."). What lets the robot go on is drawn filled in the theme's Primary blue (`GoControls`: by default `safety.reset` and `safety.power_restore`; the Success green would not carry white words in the Sim look's dark theme), the stops red (`DangerControls`). `TrayLabels` gives a button its words and that look by another control's reading: by default the sim's pause says **Pause** while `sim.running` is 1 and **Resume**, in the go blue, while it is 0 -- one place, saying what a click does now. A robot without those controls gets no button for them, and one without the control a condition reads leaves its button shown and enabled. The robot panel's Safety tab keeps a row for each of the four, each disabled (its tooltip saying why) while its condition's `WhenValues` say it has nothing to do (`URammsControlRow::IsActionEnabled`). The buttons act as the panel does (`URammsControlSurfacePanel::Source`, Touch by default), and, like the panel's own action buttons, a click on one goes through `IRammsControlSink::TriggerAtControls` (RammsControl, C++ only): the robot's own controls, which a robot's stops count as a person. `URammsSimLayout::TriggerControl` and `URammsControlRow::SimulateAction`, being Blueprint-callable, go through `TriggerAction` as any caller does.
- **Theme:** dark surfaces with outlined buttons whose text meets WCAG AA, smaller type, and tighter touch targets.
- **Camera capture panel:** one line saying there is no camera, in place of controls with nothing to act on.

The lists have defaults in code. To empty one, clear it in the ini before adding to it: `!StatusControls=ClearArray`.

`URammsControlSurfacePanel` adds `SelectTab`, `GetSelectedTab`, `GetTabNames` and `FindTabOfControl`; `FindRow` finds a row on any tab. `URammsSimLayout` adds `GetStatusChips`, `GetPrompts`, `GetTrayButtons` (each button enabled, disabled or hidden), `TriggerControl` and, in the editor, `SimulateTrayClick` (a tray button's click as the button delivers one, only while it is shown and enabled, for tests); `URammsControlRow` adds `IsActionEnabled`.

Content can take part in the chrome by implementing `IRammsFloatingPanelContent`: it supplies the title-bar text and drops its own frame while hosted. `URammsControlSurfacePanel` and `URammsCameraCapturePanel` both do.

**Panels from components.** A component on the controlled pawn that implements `IRammsHUDPanelProvider` (RammsControl) offers panels as Slate content, and says whether each is wanted now. The layout hosts each one in a floating panel, wrapped in a `URammsSlateHostWidget`, and shows it while it is wanted. The curb controller's "Curb view" graphs come in this way.

---

## Theme System

Centralized styling via `UDataAsset`.

### `URammsUIStyle`

| Struct | Contents |
|---|---|
| `FRammsColorPalette` | Primary, Secondary, Background, Surface, Text (Primary/Secondary/Disabled), Border, Success, Warning, Error, Info |
| `FRammsTypography` | HeadingLarge/Medium/Small, Body, Caption, Monospace (`FSlateFontInfo`) |
| `FRammsSpacing` | XSmall (2) → XXLarge (32) |
| `FRammsBorderStyle` | Border widths, corner radii (Small / Medium / Large) |
| `FRammsScrollBarStyle` | Thickness, corner radius, thumb/track colors, padding |
| `FRammsSliderStyle` | Thumb size, bar thickness, active/inactive/hover colors |
| `FRammsCheckBoxStyle` | Size, corner radius, checked/unchecked/hover/border colors, check mark color |
| `FRammsAnimationCurve` | Duration, easing (`ERammsUIEasing`), delay — presets for fade, slide, scale, expand/collapse |

**Built-in themes:** `CreateDefaultDarkTheme()` / `CreateDefaultLightTheme()`.

### Theme asset utilities — `URammsThemeLibrary`

Static Blueprint Function Library (no world context needed — usable from Editor Utility Widgets):

| Function | Description |
|---|---|
| `CreateDarkThemeAsset(AssetPath)` | Save a new DataAsset pre-filled with dark defaults |
| `CreateLightThemeAsset(AssetPath)` | Save a new DataAsset pre-filled with light defaults |
| `DuplicateThemeAsAsset(Source, AssetPath)` | Clone any theme to a new DataAsset |
| `CopyTheme(Source, Target)` | Copy all values from one theme into another |

Instance methods on `URammsUIStyle`: `ResetToDarkDefaults()`, `ResetToLightDefaults()`, `CopyFrom(Source)`.

### Theme propagation

`URammsUISubsystem` owns the current theme. `SetTheme()` / `SetDarkTheme()` / `SetLightTheme()` fire `OnThemeChanged` and propagate to every live widget. Widgets auto-apply the subsystem theme in `NativeConstruct` when no explicit style is set (`bAutoApplyStyle`).

### The HUD's details — `FRammsHudStyle` (`Hud`)

What the control HUD drew with a fixed value is in the theme's **HUD Details** group:
- **Colours:** the words on a filled button and on light fills, the switch knob, the panel shadow.
- **Opacities and shading:** how opaque the panel tray and status strip are, the panel outline, the close button under the pointer, a ghost button's wash, the hover and pressed shading, the joystick's base and held knob.
- **Sizes:** the panel title bar buttons and their glyphs, the status chips' corner radius, the prompt outline, the switch knob and track, the slider's live mark.

The defaults are the values the HUD used before, so a theme saved without them looks as it did.

### Editing a theme while it is on screen

A theme asset edited in the editor (its details panel, an undo, Python's `set_editor_property`, or `ApplySimLook` / `CopyFrom` / the resets) broadcasts `URammsUIStyle::OnStyleEdited` (editor builds only; not for transient themes). The control HUD in PIE listens: when the theme it was built from is edited, it is built again, at most ten times a second and on the tab last picked, so a value dragged in the details panel moves on the HUD as it is dragged. It is a new HUD: floating panels come back from their saved places, and groups and a held joystick start afresh; the player's input mode is left as it was. The theme's own calls (`ApplySimLook`, `CopyFrom`, the resets) are recorded for undo inside an editor transaction. `URammsControlHUDSubsystem::SetStyleOverride(Theme)` draws the HUD in another theme until it is cleared with null; while one is set, edits do not rebuild the HUD.

To give a project the Sim look as an asset to edit: `DuplicateThemeAsAsset(UI_DarkTheme, ...)`, then `ApplySimLook()` on the copy and save it. That is exactly the theme the HUD builds in code. Then name the asset as the HUD settings' `Style`. If the settings' `Style` does not load (not cooked, moved), the HUD warns and uses the plugin's `UI_DarkTheme`, whose fonts carry the HUD's glyphs.

### The theme editor — `RammsUIEditor`

**Tools > RAMMS Theme Editor** (or **Open in RAMMS Theme Editor** on a theme asset's menu, or the console's `ramms.UI.ThemeEditor [asset path]`) opens a theme in three columns:

- **Values:** every value of the theme (found by reflection: a new member of a group shows with nothing to register) with its colour, size or number, and how many places in the C++ read it. Pick one and the list below says where: the function and the line, found by name in this project's and its plugins' source (`Colors.Primary`, a group's getter such as `Interaction.GetHeaderButtonFont`, or the whole group handed on, as in `ApplySliderStyle(Slider, Style->Slider)`). Double-click a line to open it in the IDE. An orange 0 means no C++ reads it by name. The source is read once per editor session; **Rescan source** reads it again.
- **Preview:** the robot panel (`URammsControlSurfacePanel`) drawn in the theme, with the controls of a captured robot: **Robot from PIE** (or `ramms.UI.ThemeCaptureRobot`) takes the one playing and keeps it in `Saved/RammsUI/ThemePreviewRobot.json`; without one, `Resources/ThemePreview/PreviewRobot.json` (RAMMP Gen1). Below it: the palette, each colour's contrast on Background, and the type ramp.
- **Details:** the theme asset itself. Edits show at once in the preview, and on the HUD in PIE.

**Pointing out** a picked value (or `ramms.UI.ThemePoint Colors.Info`; without a value it stops): a copy of the theme with that value made loud is drawn in the preview, blinking against the real value. A colour becomes magenta, a font larger with a magenta outline, a size or margin much larger, a switch flipped. With **Point out in PIE**, the HUD in PIE shows the loud copy too, steadily, until the pick is cleared (a PIE started later included). Where nothing changes, the value is not used there.

---

## UI Widgets

All widgets inherit from **`URammsBaseWidget`** (`UUserWidget`), which provides:

- Style application + child propagation
- Animation helpers: `FadeIn/Out`, `SlideIn/Out`, `ScaleIn/Out` with `ERammsUIEasing`
- Robot controller auto-resolution via `URammsUISubsystem`
- Programmatic widget-tree construction (`BuildWidgetTree()`)

### Widget catalogue

| Widget | Description |
|---|---|
| `URammsButton` | Variant-driven button: **Primary / Secondary / Success / Warning / Error / Ghost** |
| `URammsSlider` | Styled numeric slider, themed via `FRammsSliderStyle` |
| `URammsCollapsibleContainer` | Animated expand/collapse container with styled header |
| `URammsStatusPanel` | Data-driven status table with `FRammsStatusField` rows — per-field source (RobotState / PropertyStore / Custom), format, threshold coloring, animated collapse |
| `URammsToolbar` | Horizontal / Vertical toolbar with `FRammsToolbarItem`, per-item toggle state |
| `URammsAxisControl` | Per-axis slider with `FRammsAxisConfig`, ± increment buttons, reset |
| `URammsJoystickWidget` | 2D joystick input for movement commands |
| `URammsRadioButton` | Mutual-exclusion radio group, themed checkboxes via `FRammsCheckBoxStyle` |
| `URammsTextBlock` | Themed text block — variant (`HeadingLarge` … `Monospace`), color mode (`Primary` / `Secondary` / `Accent` / `Custom` / …), auto-updates on theme change |
| `URammsColorPicker` | HSV colour picker with hue rainbow gradient slider, optional saturation/brightness sliders, live colour preview swatch, and hex value display. Gradient textures are generated procedurally. |
| `URammsImageButton` | Icon button with image background |
| `URammsNotificationWidget` | Single toast notification with severity level |
| `URammsNotificationContainer` | Viewport container that stacks and auto-dismisses notifications |
| `URammsPanel` | Simple styled container panel |
| `URammsFloatingPanel` | Window chrome around any widget: move, resize, minimise, hide, pop out into its own window; state kept per user (see [Floating panels](#floating-panels--rammssimlayout-with-bfloatingpanels)) |
| `URammsSlateHostWidget` | Hosts a Slate widget made elsewhere (an `IRammsHUDPanelProvider`'s content) as a UMG widget |
| `URammsArmController` | Kinova Gen3 7-joint arm control widget |
| `URammsRammpGen1Controller` | RAMMP Gen1 motor control widget |
| `URammsArmTaskWidget` | Arm task selection UI |
| `URammsTaskWidget` | General task selection UI |
| `URammsSeatController` | Seat axis adjustment controls |
| `URammsLayoutHost` | Root layout manager (see [Layout System](#layout-system)) |
| `URammsLayoutBase` | Layout base class (see [Layout System](#layout-system)) |
| `URammsLayoutManager` | Legacy responsive layout component |

---

## The 3D scene under the HUD — `URammsWorldTapLayer`

`W_RAMMS_UI`'s root is a full-screen button, `BTN_Back`: a tap on the background closes the engine panel or the camera portal. A button handles every press that reaches it and captures the pointer, and Slate bubbles a press through every ancestor whatever its hit-test visibility. So without help, nothing behind the HUD gets a press at all: no world taps, and no drag for the orbit camera.

`URammsWorldTapLayer` sits inside that button, as the first child of the HUD's overlay, so a press on the scene reaches it before anything else:

- **On a 3D box's label** (the name bubbles `URammsDetectionWorldLabels` draws over the scene): it taps that box's marker, so a label selects its object as the box does. The labels layer takes no press itself; the tap layer asks it (`FindLabelMarkerAt`) where it last drew each label, `LabelTapPadding` (8 units) larger for a finger, the nearest label where two overlap.
- **Labels kept apart.** `URammsDetectionWorldLabels` spreads labels that would cover one another (`bSpreadLabels`, on). It places them in turn, the selected object's first and then nearest first. Each takes the nearest place that covers no label already placed and stays on screen: straight above its box, up a label's height at a time (`MaxSpreadSteps`, 3), half or all of its width to either side, or one step down beside its box as a last resort. If every place is covered, it takes the least covered. A label moved off its box gets a thin line and a dot back to it (`LeaderThickness`, 2; `LeaderMinOffset`, 6). Labels glide to a new place (`LabelGlideRate`, 12 per second) rather than jump as the view turns, keep a place while it stays clear, and go back over their box when that is clear again. The selected object's label is drawn on top. Taps on a label follow it to where it is drawn.
- **On something tappable** (`IRammsWorldTappable`: the 3D markers): it traces the view, calls the interface and keeps the press.
- **On nothing tappable:** it hands the press to the game viewport's own handler and returns its reply, as if no HUD were there. The moves and release that follow reach the viewport too, so a drag orbits the camera. `bPassPressesToScene` off restores the old bubbling to `BTN_Back`.
- **A tap on the background** (one that moved less than `BackgroundTapSlop` and ended within `BackgroundTapSeconds`) also fires `BTN_Back`'s click. A Slate input watcher sees the release even though the viewport captured it. So tapping empty space still closes the panel or the portal, and a drag only orbits.

- **Double-tap and drag zooms** the camera, for anyone who cannot pinch: a tap on the scene, then a press within `DoubleTapSeconds` (0.35 s) and `DoubleTapSlop` (80 units) of it, starts a zoom instead of an orbit. That press is not handed to the scene; the layer keeps the pointer, and sliding down zooms in and up zooms out, as in map apps, `ZoomDragSpan` (600 units) for the whole range. It is on while `bDoubleTapDragZoom` and the operator's setting are, and the view target can zoom (see below). While it is, a background tap's click waits `DoubleTapSeconds` and is dropped when the tap turns out to be the first of a double-tap, so a zoom never closes the portal under it.

- **Tap off to deselect.** A tap that lands on nothing that takes it sends an `object_tapped` event with an empty `instance_id`, which the orchestrator takes as "deselect": a tap on the scene that reaches nothing tappable (with the background click above, and after the double-tap wait), and a tap on a camera image that does not send an image tap of its own (a `URammsSceneCameraView`, or a `URammsCameraWidget` with `bPostImageTaps` off) away from its markers and its own buttons. A tap on the camera overlay's image sends an image tap instead, with the pixel (see [The camera overlay](#the-camera-overlay--rammspassthroughportal)). The watcher sees those for itself, because such a press does not always reach `BTN_Back`. A tap on a 3D box, a marker, a POI or a button sends that object's tap or that button's press, as before. A tap on the engine panel's text or the top bar's background is not a tap off, though it bubbles up to `BTN_Back` too: what was pressed is the nearest user widget above the widget under the finger, and only `URammsCameraWidget`, `URammsSceneCameraView`, `URammsDetectionPOILayer` and `URammsBoundingBoxOverlay` count. It is on while `bTapOffToDeselect` and the operator's **Tap off to deselect** setting are; `GetTapOffsPosted` counts them, for tests.

Presses on the HUD's own widgets (buttons, panels, the open portal) are theirs as before.

## The camera overlay — `RAMMS_PassThroughPortal`

The camera overlay (the "portal": `RAMMS_PassThroughPortal` in `W_RAMMS_UI`, shown by its `ShowPortal` animation) is a camera image with the objects on it as markers. Either side can open and close it:

- **The robot** calls `OpenCameraFeed` / `CloseCameraFeed` on the bridge (`URammsBridgeSubsystem::SetCameraFeedOpen`). Its opens and closes always apply, whatever the setting below. An open while the overlay is already open (to bring it back to Robot view) leaves it in place: `W_RAMMS_UI` plays the overlay's `ShowPortal` animation through `URammsCameraOverlayLibrary::ShowCameraOverlayAnimation` / `HideCameraOverlayAnimation`, which skip a request that changed nothing (`URammsBridgeSubsystem::DidLastCameraFeedRequestChange`) while the animation is at rest. UMG restarts a finished animation from its first frame, so the overlay used to shrink and grow again.
- **The operator** taps the camera button at the top (`RAMMS_StatusBar`'s camera icon). It opens the overlay when it is closed and closes it when it is open (`URammsCameraOverlayLibrary::ToggleCameraOverlay`, which calls `URammsBridgeSubsystem::SetCameraFeedOpenByUser`). A POI tapped on the main screen opens it too (`OpenCameraOverlay`). The robot is not told about the operator's opens and closes; `IsCameraFeedRequestFromUser` says who asked last.
- **A tap outside it** (on `BTN_Back`) closes it, unless the operator's **Robot controls the camera overlay** setting is on (`URammsUserSettings::bRobotControlsCameraOverlay`, off by default). Then only the robot or the camera button closes it. `CloseCameraOverlayOnTapOutside` is what `BTN_Back` calls, and `CanTapOutsideCloseCameraOverlay` says which it is.

A selector just above the overlay's image (`URammsCameraOverlaySourceSelector`, a `URammsSettingsSegmented` on a dark backing) picks what it shows. It sits outside the image so it never covers an object's name: the portal's root is a vertical box (`PortalStack`) with the selector over the framed image. A press on the selector, its backing included, never closes the overlay.

| Option | Camera widget's `StreamSet` | Image and objects |
|---|---|---|
| **Robot view** (default) | `EngineOverlay` | `engine/overlay`, the image and objects the robot sends for the overlay |
| **Scene camera** | `Scene` | `camera/scene/color`, the scene camera's image and objects |

The choice stays while the overlay is closed and reopened by the operator. When the robot opens the overlay, it goes back to **Robot view** (`bRobotViewWhenRobotOpens`), since that is what the robot opened it to show. On a switch the camera widget draws the last objects the bridge received at once (`URammsBridgeSubsystem::GetLastDetectedObjectsJson`), not at the next push.

**Switching camera.** A camera widget that changes stream (the selector, a robot open) shows the new stream's latest frame at once, the one the stream bridge already holds, even if it arrived while the widget showed another stream or before it was created. Until then it showed the previous camera's picture, or nothing, until the robot sent another frame, and it had no image size for Fit. With no frame yet, it shows a blank rather than the other camera's picture. A widget stops only the streams it switched on itself (`StreamsActivatedHere`). A stream that was already active, as the stream bridge's are from their first frame, is shared with the 3D view's projectors. Switching the overlay away from the scene camera used to stop it, which turned the 3D view off until the stream was started again.

**How old the image is.** When the image isn't live, a badge at its bottom left says so: "No image yet" before the camera's first frame, and "Last image 12 s ago" (then minutes, then hours) once its newest frame is `FrameAgeBadgeAfterSeconds` (2 s) old. That happens when the robot stops sending, or sends that camera only now and then. The age is from when the stream bridge received the frame (`URammsCameraWidget::GetFrameAgeSeconds`). The badge is `URammsCameraOverlayPortal`'s, added to the frame over the image, so it scales with the frame and taps go through it. `bShowFrameAge` turns it off; `GetFrameAgeText` is for tests.

**Fill or Fit.** The operator's **Image** setting (Camera overlay; `URammsUserSettings::CameraOverlayFit`) picks the frame's shape. **Fill** (the default) is the square frame as designed, the image filling it and cut off at the sides when it is wider. **Fit** shows the whole image with no borders: the frame keeps its designed width and takes the image's shape, so a 640x360 image gives a frame 56% as tall. `RAMMS_PassThroughPortal`'s parent class, `URammsCameraOverlayPortal`, does this. It sets the height of the size box around the camera widget (`SizeBox_0`, 1000x1000 as designed) from the camera's frame size (`URammsCameraWidget::GetImageSize`) as it ticks, so it follows a switch to a camera whose image has another shape, and keeps the designed size until a frame arrives. The scale box around the frame (`ScaleBox_0`, its content centred at the top) then fits it to the screen: the full width in portrait, as large as fits in landscape.

**Room above the engine panel.** The overlay and the engine panel (`RAMMS_Panel`) share `W_RAMMS_UI`'s column: the overlay on top, filling what is left, the panel under it. The panel slides in and out by a render translation (its `ShowPanel` animation), which doesn't change layout, so it used to keep its full height while off screen and the overlay never had that room: in landscape, nearly half the screen. It now sits in a `URammsRevealBox` (`PanelReveal`), which takes only the part of the panel that is on screen. With no panel the overlay is as tall as the screen allows; as the panel slides in, the overlay shrinks with it, frame by frame, and grows back as it slides out. In portrait there is room for both, so nothing moves.

**Presses while it moves.** While the overlay's frame moves or resizes (the panel sliding, the open animation, a switch between Fill and Fit) and for `SettleSeconds` (0.15 s) after, `URammsCameraOverlayPortal` drops a press on the overlay before its image, markers or selector see it (`NativeOnPreviewMouseButtonDown`, which comes first for touch too), so a tap aimed at something that then moved sends nothing and doesn't close the overlay either. A press on the image already under way when the frame starts moving is cancelled (`URammsCameraWidget::CancelImagePress`). `bIgnorePressesWhileMoving` turns it off; `IsFrameMoving` and `GetPressesIgnored` are for tests.

**Taps on the image.** A tap on the overlay's image, anywhere, sends an `object_tapped` event with the pixel tapped in the frame the robot streamed:

```json
{"event_type": "object_tapped", "instance_id": "", "stream_id": "engine/overlay", "tap_point": [232.6, 300.1], "image_size": [640, 360]}
```

On a marker, `instance_id` is that object's, with the same `tap_point` and `image_size`. Off the markers it is empty, and `tap_point` is what tells an image tap from a deselect (which has none). `stream_id` is the stream on show (`camera/scene/color` with **Scene camera**). It is sent whatever the **Tap off to deselect** setting, and the overlay stays open. A tap is a press that moves less than 20 units and lifts within 0.6 s, by mouse or touch; a drag sends nothing. `URammsCameraWidget::bPostImageTaps` (on by default) turns it off, `IsImageTapAt` says whether a screen point is on the image, and `GetImageTapsPosted` counts them, for tests.

The main screen no longer has the scene camera's view and POIs (`URammsSceneCameraView`) at the top; the camera button that toggled it now opens the overlay, where **Scene camera** shows the same.

## The selected object on every surface

The bridge's `selected_instance_id` is drawn the same way wherever the object is, in the colour of its 3D box (`ARammsDetectionWorldMarker::SelectedColour`, amber), with the other objects dimmed:

- **3D boxes** (`URammsDetectionWorldMarkers`): each box (`ARammsDetectionWorldMarker`) is drawn in the operator's **Box style**: Classic, Clean (the default) or Vivid. See [3D boxes as points of interest](#3d-boxes-as-points-of-interest) below. Classic is the translucent fill and wire box from a `ULineBatchComponent` of its own (`Lines`), redrawn every tick. Neither uses `DrawDebug*`, which Shipping compiles out, so Shipping builds draw the boxes too. Only the optional debug label (`bDrawDebugLabel`, off) is still debug text.
- **Markers on a camera image** (`URammsDetectionMarker`, placed by `URammsBoundingBoxOverlay`: the scene camera view and the portal's overlay camera). `URammsCameraWidget` gives the overlay each push's selection, and the overlay sets `bSelected` on that object's marker and `bOtherSelected` on the rest. After `OnDetectionSet`, `ApplySelectionStyle` draws the selected marker in `SelectedColour`, its label's text in `SelectedTextColour`, and dims the others to `UnselectedOpacity` (0.5). It is a `BlueprintNativeEvent`, so a marker Blueprint can draw selection its own way; `bShowSelection` off turns the default off. `RAMMS_DetectionMarker` used to show only its label, so a selected object looked like every other one there. Its name label is a pill (a rounded box with half-height ends), as the 3D labels (`URammsDetectionWorldLabels`) are; so are the labels `URammsBoundingBoxOverlay` paints itself when it has no marker class.
- **Drawn boxes** (`URammsBoundingBoxOverlay` with `bDrawBoxes`, no marker class): the selected box in `SelectedBoxColor`, `SelectedLineScale` (2) times as thick; the others at `UnselectedBoxOpacity` (0.5).
- **POIs** (`URammsDetectionPOILayer`): the selected POI is drawn as the 3D label is, its dot and label filled with `SelectedPOIColour` and its text in `SelectedPOITextColour` (`bHighlightSelectedPOI`), and the others are dimmed to `UnselectedPOIOpacity` as before. The selected POI used to be only the last one tapped on that layer. Now it also follows the bridge (`bFollowBridgeSelection`). When a push names a different object from the push before it, that object becomes the selected POI, or none for `""`. That covers the orchestrator answering a tap on a 3D box, a camera marker or the layer, and a deselect. A push that repeats the bridge's selection leaves a tap made since as it is.

Drawing a widget as selected (`FRammsSelectionTint`) needs nothing from the widget. Over its own tree:
- a button's outline and fill (where it has them) take the colour;
- a filled border (a POI's dot, a label's background) is filled with it;
- the text on a filled label is drawn dark, as on the 3D labels. A rich text block is given a copy of its style set with every style in that colour, so text in a style of its own (`RAMMS_POI`'s `<body-sm-light>`) changes too.

The designed look is put back when the object is no longer selected.

### 3D boxes as points of interest

`ARammsDetectionWorldMarker` draws its box in one of three styles (`ERammsEffectStyle`), from the operator's **Box style** setting (`URammsUserSettings::DetectionBoxStyle`, read as it draws, so a change shows at once). A project can fix a marker's style instead: `bFollowStyleSetting` off and `Style`. `GetEffectStyle` says which is in use.

- **Classic:** the translucent fill and wire box, as before the effects.
- **Clean** (the default): the shapes below, still and without glow: brackets joined by firmer edges (`CleanEdgeOpacity`), sides that fade upward, a thin ring at the base, and a short fade-in for a new box. No pulse, lock-on, sweep, ping or beam: the selected box stands out by its colour and brighter sides, and the others recede (`OthersWhileSelected`).
- **Vivid:** everything below.

Clean and Vivid are drawn on a procedural mesh of their own (`Effects`) rebuilt every tick with `M_ZoneGlow`, the guidance zones' material (`EffectMaterial`). The tap box (`Bounds`) is the same in every style, so what is drawn is still what can be tapped. Vivid:


- **Brackets:** a glowing L at each of the box's eight corners (`BracketFraction` of each edge, between `BracketMinLength` and `BracketMaxLength`), joined by faint edges (`EdgeOpacity`). Lines face the camera and keep the same width on screen near and far (`LineWidthPerDistance`, `GlowWidthPerDistance`).
- **Sides** that fade upward (`SideOpacity`, `SelectedSideOpacity`), and a faint lid.
- **A ring round its base** (`bBaseRing`, `BaseRingGap`): a rounded outline on whatever the object stands on, the floor or a counter, so a box reads as standing somewhere.
- **Lock-on:** a new marker's brackets close in from outside while it fades in (`LockOnSeconds`, 0.35 s). A marker locks on again when it is selected.
- **Selected:** brighter, wider and gently pulsing, with a light sweeping up through the box (`SweepPeriod`), a ring pinging out from its base, and a beam up from its top (`BeamHeight`, 0 for none) to find it from across the room. While one is selected the others keep `OthersWhileSelected` of their opacity, on top of `UnselectedBrightness`.
- **Stale:** a marker fades towards `StaleBrightness` as before, and loses its glow as it goes, so an old memory reads flat next to a live detection.
- **Light and dark backgrounds:** a glow over a pale sky washes out, so while `URammsUserSettings::bDarkBackground` is off the solid parts are drawn in a darker shade of the colour (`LightBackgroundShade`), more opaque and wider (`LightBackgroundBoost`).
- `EffectIntensity` sets the material's brightness. Colours are the marker's own (`SentColour`, `DerivedColour`, `SelectedColour`).

## Guidance zones — `ARammsGuidanceZones`

Places in the 3D view that an engine shows the user, such as "put the chair here" or "stop anywhere in here". A zone can be placed relative to the chair, the room's map or a detected object. `URammsGuidanceZonesSubsystem` (game and PIE worlds) feeds them to the world's `ARammsGuidanceZones`, and spawns one if the level has none. Place one in a level to change how zones look.

**Sending them.** Both routes take the same JSON:

- **In the engine's panel:** a `"zones"` list in the panel JSON (`RequestUserInput` / `UpdateUserInputPanel`). The bridge relays panel JSON to `UpdatePanel` unchanged, so this works through the bridge as it is. The zones show while that panel is up. Every panel push replaces them, and a panel without `"zones"` clears them.
- **On their own:** `ARammsBridgeReceiver::UpdateGuidanceZones` with `{"zones": [...]}`. It replaces the zones sent this way before, and an empty list clears them. It is in `RCP_RammsBridge` as **Update Guidance Zones** (parameter `ZonesJSON`), next to Update Panel. A packaged project has to allow it, as it does the receiver's other functions (`+CustomAllowedRemoteFunctionCalls` in `DefaultRemoteControl.ini`). The two sets are drawn together.

**One zone.** Units are metres and degrees, in ROS axes (x forward, y left, z up):

```jsonc
{
  "zone_id": "dock",                        // stable id
  "shape": "chair",                         // "chair" | "area" | "box"; default "area"
  "frame": "object",                        // "robot" (base_link) | "map" | "object"; default "robot",
                                            //   or "object" when instance_id is sent
  "instance_id": "fridge_1",                // frame "object": a detected object's 3D box
  "position_m": {"X": 1.1, "Y": 0.0, "Z": 0.0},
  "yaw_deg": 180,                           // or "orientation": {"X","Y","Z","W"}
  "size_m": {"X": 0.5, "Y": 0.5, "Z": 0.3}, // FULL size; chair: the chair's footprint when absent
  "label": "Park here",                     // drawn with the 3D boxes' labels, in the zone's colour
  "state": "target",                        // "target" (blue) | "ok" (green) | "warning" (amber) | "avoid" (red)
  "tolerance_m": 0.10, "tolerance_deg": 10  // chair: within these, it is drawn "ok"
}
```

- **Frames:**
  - `robot` is the chair's own frame, which is the UI's world: the chair stays put and the room moves around it.
  - `map` is the mapper's frame, placed by the robot pose that `ARammsMapMesh` receives (`GetMapToWorld`), so the zone stays fixed in the room. Without a map, or before the first pose arrives, it is the robot's frame.
  - `object` uses the object's 3D box: origin at the box's centre and the box's own axes (x is the object's forward). The zone follows the box, and isn't drawn while no box with that `instance_id` is in the scene.
- **Shapes:**
  - `area` is a rectangle on the floor (`size_m` X by Y, turned by the yaw).
  - `box` is an oriented box.
  - `chair` is where the chair should end up: its footprint on the floor with its base_link at `position_m`, turned by the yaw, and a filled arrowhead off the front edge for the way it should face. While the chair is within `tolerance_m` and `tolerance_deg` of it, the zone is drawn green whatever its `state` (`IsChairInPosition`). The footprint is `ChairFootprintSize` (120 × 71 cm, the RAMMP Gen1 model's base without its arm) about `ChairFootprintOffset` (28 cm behind base_link).
  - `area` and `chair` lie on the floor whatever their frame's height.
- **Look:** chair targets and areas are drawn in one of three styles (`ERammsEffectStyle`), from the operator's **Zone style** setting (`URammsUserSettings::ZoneStyle`, read as they draw); `bFollowStyleSetting` off and `Style` fix it for a project. Box zones look the same in all three.
  - **Classic:** as before the effects (below).
  - **Clean** (the default): Vivid's floor glow, solid outline, bright corners and dashed hidden outline, with a low wall (`CleanWallHeight`, 15 cm) and a chair target's chevrons lit and still. Nothing moves, and there is no halo, no beams and no rings.
  - **Vivid:** like a game's objective zone, as follows.
  - A glowing floor that brightens towards the edge, a solid outline with bright corners and a soft halo, and a light wall round the edge fading upward with a beam up each corner (`ChairWallHeight`, `AreaWallHeight`, `WallOpacity`, `OutlineWidth`).
  - While the zone is still to be reached it breathes (`PulseRate`), rings rise up its wall (`RingCount`, `RingPeriod`), and a chair target has chevrons running off its front the way the chair should face (`ChevronCount`, `ChevronPeriod`). Once it's "ok" (or the chair is in position) they stop and the zone holds still, a little brighter.
  - Where the chair, an object or the map is in front of the outline, that part is drawn again dashed and faint (`bShowHiddenOutline`, `HiddenOpacity`), so you can tell what is behind something from what is in front of it. This uses the scene's depth, so anything opaque counts.
  - `EffectIntensity` sets how bright the effects are. They work on both the light and the dark background.
  - The effects are one procedural mesh (`Effects`) built each tick with two materials in `/RammsUI/Materials`: `M_ZoneGlow` (unlit, translucent, vertex colour) and `M_ZoneGlowHidden` (no depth test, drawn only where the scene is nearer). A project that packages RammsUI has to cook that folder (RammpUI lists it in `DirectoriesToAlwaysCook`).
  - Classic draws zones as before: a flat fill that pulses (`FillOpacity`, `PulseOpacity`, `PulseRate`), an outline (over whatever is in front of it with `bOutlinesThroughObjects`) and an arrowhead off a chair target's front.
  - Boxes, and the outlines without effects, are drawn with a line batch of their own. Nothing here uses debug drawing, so Shipping builds draw zones too.
- **Labels:** drawn by `URammsDetectionWorldLabels` with the 3D boxes' labels and spread with them. Tapping one selects nothing.
- **For tests:** `GetZones`, `GetZoneWorldTransform`, and `URammsGuidanceZonesSubsystem::GetZonesActor`.

## Zoom without a pinch — `IRammsCameraZoom`

A camera the operator can zoom from the HUD implements `IRammsCameraZoom` (`GetCameraZoom`, `SetCameraZoom`, `ResetCameraZoom`; 0 is all the way out, 1 all the way in), on itself or on a component. `URammsCameraZoomLibrary` finds it on the first player's view target and calls it. Two controls use it:

- **Double-tap and drag** on the scene (`URammsWorldTapLayer`, above).
- **The zoom button** (`URammsZoomControl`): a round magnifier at the bottom right of the scene that opens a slider over it (top is in, bottom out), with + and - for a tenth of the range at a time and Reset for the camera's starting zoom. The slider zooms as it moves, and follows the camera while it is not being dragged, so a pinch or a double-tap drag moves it too. A press anywhere else closes it, and still goes on to whatever it landed on (a drag on the scene orbits). While the engine panel (`RAMMS_Panel`) is up where the button would be, the button rises above it, following it as it slides in and out, and goes back down when it closes; it goes no higher than under the top bar, so a panel taller than that is covered at its title rather than its buttons. The slider is as long as the room between the button and the top bar (the bottom of the settings gear's bar) allows, and no longer, so the card never reaches over the top bar or off the screen; on a short screen (landscape at a large interface size) the card goes beside the button, and where there is no room above the button even for that, it reaches down beside the button, over the panel, until it is closed. With no room for a usable slider at all the card keeps + and - and Reset, drawn smaller if it has to be. `URammsSettingsSubsystem` puts it on the viewport at Z-order 100 (above the HUD, below the settings panel) while the "Zoom button" setting is on, and it shows only while the view target can zoom.

A project whose cameras are Blueprints of their own can adapt them with a C++ component rather than by editing them: RammpUI's `URammpCameraZoomComponent` forwards to its cameras' `BPI_Zoomable`.


## Ready-made views — `IRammsVirtualViews`

A project's ready-made views around the chair (virtual cameras: in front of it, over the shoulder, overhead, the 3D orbit view, ...) are offered through `IRammsVirtualViews`, on an actor or one of its components: `GetVirtualViews` (each an `FRammsVirtualView`: an `Id`, a `Label`, a `DiagramPosition` on the picture, 0..1 across and down, and an `Icon`), `GetActiveVirtualView`, `SetActiveVirtualView` and `GetVirtualViewDiagram` (a top-down picture of the chair, front at the top). `URammsVirtualViewsLibrary::FindVirtualViews` finds the world's. RammpUI implements it for BP_MobileViewsActor's `BPI_VirtualCameras` with `URammpVirtualViewsComponent`, which a world subsystem adds, as the zoom adapter is.

- **The view button** (`URammsViewControl`): a round button with an eye at the bottom left of the scene, mirroring the zoom button. It opens a card over it with the picture of the chair and a button on it for each view, placed where that view looks from; a tap switches the screen to that view, and the card names the view in use and highlights its button (following it while open, so a view switched elsewhere shows too). The card stays open to try another, and a press anywhere else closes it (and still goes on to whatever it landed on). It places itself as the zoom button does (`RammsHudCorner`, which both use): above the engine panel while that is where it would be, the card no taller than the room under the top bar, beside the button on a short screen, and drawn smaller where even that does not fit. `URammsSettingsSubsystem` puts it on the viewport at Z-order 100 while the "View button" setting is on, and it shows only while the world has views.

## Arm buttons — `URammsArmButtons`

Two round buttons at the bottom middle of the scene, between the view button and the zoom button and drawn like them: a house, to **home the arm**, and a gripper holding a ball, to **open or close the gripper**. The UI does not move the arm. A tap sends an event to the robot through the bridge's outbound `UIEventsJson` property (`URammsBridgeSubsystem::PostArmControl`), the same channel taps on objects use:

```json
{"event_type": "arm_control", "action": "home_arm", "seq": 41}
{"event_type": "arm_control", "action": "toggle_gripper", "seq": 42}
```

- **One tap sends one event.** The UI keeps no gripper state, so `toggle_gripper` asks for whichever state the gripper is not in.
- **Seeing the tap:** the tapped button lights up in the accent colour for a moment.
- **Placement:** the buttons place themselves with `RammsHudCorner`, as the zoom and view buttons do: above the engine panel while it is where they would be. They step aside while the view button's card is open.
- **Showing them:** `URammsSettingsSubsystem` puts them on the viewport at Z-order 100 while the operator's **Arm controls** setting is on. It is off by default.
- **Other actions:** `PostArmControl` sends any non-empty action as it is, so a project can add arm actions of its own.
- **For tests:** `SimulateTap`, `GetHomeTaps`, `GetGripperTaps`, `GetBottomOffset` and `AreButtonsShown`.

RammpUI's [arm controls page](https://github.com/rammp-org/rammp-ui/blob/main/doc/arm_controls.md) covers handling the event on the robot.

## The engine panel — `RAMMS_Panel` (`URammsInteractionPanelBase`)

`RAMMS_Panel` shows the bridge's `InteractionPanel` payloads (`UpdatePanel` on the receiver; rammp-UI-bridge `USER_INPUT_JSON_SCHEMA.md` §6). `W_RAMMS_UI` passes each one to `ApplyPanelJson`, in its C++ parent class `URammsInteractionPanelBase`, which changes only what the payload changes:

- **The same payload again changes nothing.** The same JSON in any key order or spacing sets no text and rebuilds no button, so a button under a finger or the mouse, and the message's scroll position, are left alone. Producers resend panels all the time (the orchestrator when it takes the UI back, an engine on every progress tick).
- **Otherwise the title, the message and the progress are each set only if they changed**, and a button widget is made only for a button that is new: an unchanged button keeps its widget.
- **Buttons go in rows**, in order, as many to a row as fit with every label at `MinLabelScale` (0.6) of its own size or more, at most `MaxButtonsPerRow` (4). The rows are made even when they still fit that way (5 buttons: 3 and 2). A long label can have a row to itself. If that takes more than `MaxButtonRows` (3) rows, labels may go down to `CrowdedLabelScale` (0.45) to take fewer, so the message keeps its room. Every label is then drawn at one scale, the largest at which all of them fit. A new button is hidden for the frame it takes to measure its label, so it is not seen in a row it then leaves; the buttons already up stay visible meanwhile. Payloads are compared case-sensitively, so a label or `button_id` that changes only in case is a change.
- **The buttons keep `MessageButtonGap` (24) below the message** (or the progress bar), as top padding on the rows in `BOX_Commands`, so a long message doesn't run down to them. A panel without buttons has none.
- **The message scrolls** (`SCROLL_Message`) when it is longer than the panel has room for. The panel is 400 to 600 units tall. A new message starts at the top; an unchanged one keeps its place.
- **The title is never cut off.** It stays on one line while it fits, and wraps onto up to `MaxTitleLines` (2) lines while that fits. Longer than that, it stays on one line and scrolls along by itself: it rests `TitleScrollPause` (2 s) at its start, scrolls to its end at `TitleScrollSpeed` (100 units/s), rests there, and goes back three times as fast. For that, `TXT_Name` is moved into a horizontal scroll box (`TitleScroll`, no scroll bar, no edge shadows) at run time: its row is rebuilt with each child's slot as designed. The title is hidden for the frame or two it takes to measure it, so it is never seen in a layout it then leaves. A new title, or a new width (the interface size, a rotation), measures it again; the same panel sent again does not. `GetTitleLayout` and `GetTitleScroll` are for tests.

`GetButtonRowSizes`, `GetLabelScale`, `GetButtonsCreated` and `GetTextUpdates` report what it did, for tests.

## Settings panel — `URammsSettingsSubsystem`

The gear at the right of the top bar (`URammsSettingsButton`, in `RAMMS_StatusBar`) opens a settings panel over the whole HUD. It works in portrait and in landscape: the full width less a margin in portrait, a centred column in landscape, as tall as its content up to the screen less a margin, scrolling beyond that. A tap on the dimmed area, the close button, Escape or the gamepad's back button closes it. It goes on the viewport at Z-order 500, above `W_RAMMS_UI`, so an engine panel (`RAMMS_Panel`) that slides in while it is open stays under it.

The top bar (`RAMMS_StatusBar`) fits its row at any interface size. The arm and chair status texts take the room that is left, end in an ellipsis when it runs out, and stay at the left and right edges. Between them, the camera overlay button is a camera icon (`/RammsUI/UI/Icons/T_camera-outline`, white like the gear) on a fixed-size button, and the gear keeps its place at the right. Before, every item in the row took its full width, so at a size above 100% the row ran off a portrait screen and the gear went with it.

| Setting | What it does |
|---|---|
| **Projection method**: 3D depth, Ellipsoid, Plane, Point cloud | Point cloud is 3D depth drawn as points: the settings set every projection manager's `DepthRenderStyle` to `Points` (3D depth: `Mesh`) and then send `3DProjectionEnabled`, so the level's handler switches it on as it does 3D depth. Sends `3DProjectionEnabled` / `PlanarProjectionEnabled` / `EllipsoidalProjectionEnabled`, the events `BP_MobileDisplay` (PGM) and `BP_CameraProjection` (the plane and ellipsoid meshes) handle. Until the operator picks one nothing is sent and the level keeps its own; the panel shows the method in use, whoever switched it, and a choice follows a switch made elsewhere |
| **Ellipsoid top height**: Open (bowl), 25 cm to 4 m (Ellipsoid only) | `URammsUserSettings::EllipsoidTopHeightCM`: how far the ellipsoid projection reaches above its rim (its widest point), where cameras that see upward, such as the fisheyes, are drawn. Nothing is pushed: `URammsProjectionDomeComponent`, the ellipsoid's top half, reads it each frame (see *Projection surfaces*). Applied when the finger lifts. 1 m by default |
| **Plane size**: 2 m to 30 m (Plane only) | `URammsUserSettings::PlaneSizeCM`: how wide the projection plane is, side to side (it is square). `URammsSettingsSubsystem` scales every static mesh tagged `RammsProjectionPlane` (`ProjectionPlaneTag`) to it, in world centimetres whatever its mesh and its parent's scale, at start and when it changes. Smaller leaves out the far floor, where faraway things stretch out. Applied when the finger lifts. 10 m by default |
| **3D edge limit**: 1 cm to 2 m (shown for 3D depth only) | Sends `OnPGMStretchChanged`, which `BP_MobileDisplay` hands to `URammsCameraProjectionManager::SetMaxEdgeStretch`: the 3D depth mesh drops a triangle with an edge longer than this, the surface stretched across a jump in depth. 3 cm by default |
| **3D detail**: Full, High, Medium, Low (3D depth only) | `URammsCameraProjectionManager::SetDecimation` (1 to 4) on every manager, straight from C++: how many depth pixels the mesh is built from (High is a quarter of Full's vertices). Full by default |
| **3D lighting effects** (3D depth and Point cloud; off by default) | `URammsCameraProjectionManager::SetDepthViewLighting`: the depth view casts shadows and shows in reflections, ray tracing and indirect lighting. Off is faster |
| **3D nearest depth**: 0 to 1 m, **3D farthest depth**: 1.5 m to 20 m (3D depth and Point cloud) | Send `OnPGMMinDepthChanged` / `OnPGMMaxDepthChanged` (`SetMinDepth` / `SetMaxDepth`): depth outside them is left out of the mesh. 5 cm and 3 m by default. These four (and the detail) are sent at start; set one to a negative value in the ini and nothing is sent for it, the scene keeps its own (the projection manager's, which the panel then shows), and a Reset this session sends the scene's back. A value set elsewhere (`WBP_VisualizationControls`, the robot's side) becomes the operator's, as for the method |
| **Point size**: 0.5 cm to 10 cm, **Point density**: Full, High, Medium, Low (decimation 1 to 4), **Point colour**: Camera, Distance, Height, Solid, **Round points**, **Grow far points**: Off to 200%, **Fade points beyond**: 50 cm to 8 m, or Off, **Fade over**: 10 cm to 5 m (Point cloud only) | `URammsCameraProjectionManager::SetPointCloudStyle` on every manager, straight from C++ (no event): `SizeCM`, `Decimation`, `ColorMode`, `bRound`, `DistanceScale` and the fade (`FadeStartCM`, and `FadeEndCM` the start plus the fade's length) of `FRammsPointCloudStyle`; the rest (`MinPixels`, `SolidColor`, the height ramp, `ReferenceDistanceCM`) stay the scene's. Defaults 0.75 cm, High, Camera, square, no growth, no fade (1 m long when on) |
| **Keep boxes after last seen**: 0 s to 120 s, or Always | `URammsDetectionWorldMarkers::HideUnseenAfterSeconds`: a 3D box goes once its object's `time_since_detection_s` passes it (with 0.25 s of slack), and the 2D POI layer leaves the object out too. The age runs on between pushes only once a push is more than 1 s old, so a box the robot sees on every push never blinks out between them. Always (the default) keeps boxes for as long as the producer reports them |
| **Fade boxes as they age** | `bDimWhenStale` on every marker |
| **Box labels** | Shows or hides `URammsDetectionWorldLabels` |
| **Tap off to deselect** (Selection) | A tap on the 3D view or a camera image, away from every object and button, sends `object_tapped` with an empty `instance_id`: a deselect (see [`URammsWorldTapLayer`](#the-3d-scene-under-the-hud--rammsworldtaplayer)). On by default |
| **Image**: Fill, Fit (Camera overlay) | Fill: the camera overlay's image fills a square frame, cut off at the sides. Fit: the whole image, the frame taking its shape (see [The camera overlay](#the-camera-overlay--rammspassthroughportal)). Fill by default |
| **Robot controls the camera overlay** (Camera overlay) | A tap outside the camera overlay does not close it: only the robot or the camera button at the top does (see [The camera overlay](#the-camera-overlay--rammspassthroughportal)). Off by default |
| **Orbit point**: 2 m behind the chair to 2 m ahead of it, through At the chair (3D view) | `URammsUserSettings::OrbitPointAheadCM`: how far in front of the wheelchair the 3D view's camera orbits, along the chair's forward direction, so a drag turns the view around what the arm is working on; negative is behind the chair. Nothing is pushed: the project's orbit camera reads it and eases there (RammpUI: `URammpOrbitPointComponent`). Applied when the finger lifts. At the chair (0) by default |
| **3D map**: on / off (3D view) | `URammsUserSettings::bShowMap`: shows or hides the robot's 3D map (`ARammsMapMesh`, the mapper's mesh sent as MESH_BLOCKS). Hidden, it still takes every message and builds every chunk, so it is current the moment it is shown. On by default |
| **Map style**: Colour / Muted / Flat / Scan (3D view, while the map is on) | `URammsUserSettings::MapStyle`: how the map is coloured. **Colour**: the mapper's colours as they are (`M_PGM_VertexColor`, or the map's own `Material`). The other three draw with `M_MapStyle` (unlit), whose parameters `ARammsMapMesh::SetMapStyle` sets for each style and for the light or dark background. **Muted**: the colours with most of their colour taken out (**Muted colour**), faded a little towards a quiet grey (`MutedFade`) and lightly shaded by the surfaces' facing, so boxes and zones stand out. **Flat**: one even colour, shaded: grey (`FlatColour`, `FlatColourDark`) or a soft tint of the hue chosen with **Flat colour** (`FlatHueSaturation`, with `FlatHueValue` / `FlatHueValueDark` for its brightness on each background). **Scan**: like a scan in a game: a dark shaded surface (`ScanFillColour`) with its triangles drawn as glowing lines (`ScanLineColour`, `ScanLinesBrightness`) that fade with distance (`ScanLinesFadeStart`, `ScanLinesFadeLength`), height contours every `ScanContourSpacing`, and a ring sweeping out from the chair (`ScanSweepSpeed`, `ScanSweepPeriod`). For Scan's lines, each chunk's triangles carry their corners' barycentric coordinates in UV 0, three of their own a triangle. Colour by default |
| **Flat colour**: Grey, or a hue every 15° shown with its name ("Blue · 210°") (3D view, while the map is Flat) | `URammsUserSettings::MapFlatHue`: the Flat map's colour, a hue in degrees or negative for grey. A dot beside the value shows the colour as the slider moves (`URammsSettingsSlider::SetSwatch`, coloured by `ARammsMapMesh::GetFlatColour` for the background in use). Applied when the finger lifts. Grey by default |
| **Flat opacity**: 10% to 100% (3D view, while the map is Flat) | `URammsUserSettings::MapFlatOpacity`: how solid the Flat map is. Under 100% the map is drawn with `M_MapStyleTranslucent` (`TranslucentStyleMaterial`, the same look with an `Opacity` parameter), so boxes, zones and the rest of the map show through its walls. It writes no depth then, and its chunks draw before the other see-through things (translucency sort priority -1). Applied when the finger lifts. 100% by default |
| **Muted colour**: 0% to 100% (3D view, while the map is Muted) | `URammsUserSettings::MapColourAmount`: how much of its colour the Muted map keeps. Applied when the finger lifts. 30% by default |
| **Map: both sides**: on / off (3D view, while the map is on) | `URammsUserSettings::bMapTwoSided`: draws both sides of the map's surfaces. Off draws only the side facing where the camera saw each one from (the side the mapper's normals point to), so a wall seen from outside the room, or a ceiling from above, does not block the view; on draws every surface from either side, for a view the map is missing from, or to debug it. Off by default |
| **Turntable**: on / off (3D view) | `URammsUserSettings::bTurntable`: turns the 3D view slowly around its orbit point by itself, for demos and recordings, where a drag slow enough to watch turns the view in jumps. A drag or pinch still works while it turns. Nothing is pushed: the project's orbit camera reads it each frame (RammpUI: `URammpOrbitPointComponent`, whose console variable `ramms.Orbit.Turntable`, when not 0, overrides it). Off by default |
| **Turntable speed**: 0.25 to 30 °/s, shown with the time a turn takes (3D view, while the turntable is on) | `URammsUserSettings::TurntableDegreesPerSecond`. Applied when the finger lifts. 0.75 °/s (8 minutes a turn) by default |
| **View button** (3D view) | Shows the view button (`URammsViewControl`) at the bottom left of the scene: a menu of the ready-made views around the chair. On by default |
| **Zoom button** | Shows the zoom button (`URammsZoomControl`) at the bottom right of the scene. On by default |
| **Arm controls** (Robot arm) | Shows the arm buttons (`URammsArmButtons`) at the bottom middle of the scene: home the arm, and open or close the gripper. Each tap sends an `arm_control` event to the robot. Off by default |
| **Double-tap and drag to zoom** | Turns `URammsWorldTapLayer`'s double-tap-and-drag zoom on and off. On by default |
| **Interface size**: 70% to 160% | Multiplies `UUserInterfaceSettings::ApplicationScale` (the project's own value is kept and multiplied), so the whole UI resizes. Applied when the finger lifts |
| **Box style**: Classic / Clean / Vivid (3D detections) | `URammsUserSettings::DetectionBoxStyle`: how the 3D boxes are drawn. Classic: the filled box with a thin outline. Clean: corner brackets, firm edges and a ring at the base, without animation or glow. Vivid: glowing brackets, lock-on, and a sweep, a ping and a beam on the selected box. See [3D boxes as points of interest](#3d-boxes-as-points-of-interest). Clean by default |
| **Zone style**: Classic / Clean / Vivid (Guidance zones) | `URammsUserSettings::ZoneStyle`: how chair targets and floor areas are drawn. Classic: a flat outline and fill that pulse. Clean: a soft floor glow with a solid outline, dashed where something hides it, and nothing moving. Vivid: adds a wall of light, corner beams, and rings and chevrons that move until the zone is reached. See [Guidance zones](#guidance-zones--arammsguidancezones). Clean by default |
| **Dark background**: on / off (Display) | `URammsUserSettings::bDarkBackground`: a black background behind the 3D view instead of the sky, for more contrast and visibility. While on, `URammsSettingsSubsystem` hides the sky and what hangs in front of it: what actors tagged `RammsBackground` and sky spheres (a class named `*SkySphere*` / `*Sky_Sphere*`, as the engine's `BP_Sky_Sphere`) draw, and sky atmosphere, atmospheric fog, height fog and volumetric cloud components wherever they are. It hides components, never a light, so an actor holding the sun with its sky keeps the sun, and the chair, the map and the camera images stay lit. Turned off, only what it hid is shown again. Off by default |
| **Camera positions** (Debugging; off by default) | Puts `URammsCameraPoseDebug` on the viewport (Z-order 90, under the HUD's buttons): for every camera projector of the world's projection managers, its received transform drawn over the scene (axes: forward red, right green, up blue; the edges of its view, 30 cm out, from its intrinsics and lens model), and a label at the end of its view with its name and its position from the chair's origin in metres, in the robot's convention (x forward, y left, z up). The chair's origin (base_link) gets longer axes (forward red, left green, up blue). The lines are a `ULineBatchComponent` of its own, which Shipping builds draw too (`DrawDebug*` is compiled out of them). For checking the robot's camera extrinsics |

Below the settings, a **Connections** section shows, live while the panel is open, how the device is reached: its IP addresses, then a row per server with a dot, its state and what is known about it. The dot's colour always comes with words that say the same.

| Row | Shows |
|---|---|
| **Remote Control HTTP** | Listening, Not listening (the port could not be bound: `LogRemoteControl` says why) or Off (Remote Control was not started in this run: outside the editor it needs `-RCWebControlEnable`). The port and who can reach it, the requests seen, and the last one's age, verb, path and sender. By default the engine's HTTP server listens on `localhost`, so only the device itself reaches it: `[HTTPServer.Listeners]` `DefaultBindAddress` (or a `ListenerOverrides` entry for the port) in the engine config changes that |
| **Remote Control WebSocket** | The same states, the port and who can reach it (`RemoteControlWebsocketServerBindAddress`, all networks by default), and the clients connected now (and since start) |
| **Streaming (RMSS)** | Receiving, Connected (a client, but no new frames for a while), Listening (no client), Failed (with the stream server's reason, such as another program on the port) or Not running. The port, the clients, frames per second and the time since the last frame |

The rows come from `RammsConnectionStatus` (private), which counts Remote Control's HTTP requests through a request preprocessor that lets every request through, follows WebSocket connections through `IWebRemoteControlModule`'s events, and samples the RMSS server's frame count every half second whether or not the panel is open. **`ramms.Connections`** writes the same rows to the log, for a device reached over SSH. The section is for seeing what is wrong; it does not start servers or change ports.

The panel also shows the version and the engine, and ends with **Reset all settings** and **Quit <project>** (in red): side by side, or one over the other at full width when the card is too narrow for both (portrait at a large interface size). Quit asks first: a small dialog over the panel with Cancel and Quit, which a tap off it, Escape or back also cancels. Quit ends the app through `UKismetSystemLibrary::QuitGame` (in the editor, the play session), for a device like the Jetson that runs the app on its own with no desktop to close it from. `URammsSettingsPanel::ShowQuitConfirm` opens the dialog from code.

- **Where the values live:** `URammsUserSettings`, per user in `GameUserSettings.ini` (`Saved/Config/<Platform>`), never in the project's config. They are applied 0.5 s after a world starts (so the level's Blueprints are listening) and again on every change; markers components and label widgets that start later take them as they start. A setting still at its default is not pushed onto anything, so a Blueprint's own values stand until the operator changes it. An ini written under older defaults still holds them (every value is written on save), so at start `URammsUserSettings::UpgradeDefaults` moves each value still at an old default to the new one, once (`DefaultsVersion`; 1: the 3D depth limits and detail set, 0.75 cm square points).
- **Reading them from a Blueprint:** each value is mirrored into the property store as `Settings.ProjectionMethod`, `Settings.DetectionBoxHoldSeconds`, `Settings.FadeAgingDetectionBoxes`, `Settings.ShowDetectionLabels`, `Settings.InterfaceScale`, `Settings.DarkBackground`, `Settings.PGMMaxEdgeStretchCM`, `Settings.PGMMinDepthCM`, `Settings.PGMMaxDepthCM` (negative: unset), `Settings.PGMDecimation` (negative: unset), `Settings.DepthViewLighting`, `Settings.PointSizeCM`, `Settings.PointDecimation`, `Settings.PointColorMode`, `Settings.RoundPoints`, `Settings.PointFadeStartCM` (negative: no fade), `Settings.PointFadeLengthCM`, `Settings.PointSizeDistanceScale`, `Settings.OrbitPointAheadCM`, `Settings.ShowMap`, `Settings.MapTwoSided`, `Settings.Turntable`, `Settings.TurntableDegreesPerSecond`, `Settings.EllipsoidTopHeightCM`, `Settings.PlaneSizeCM`, `Settings.ShowZoomButton`, `Settings.ShowViewButton`, `Settings.ShowArmControls`, `Settings.ShowCameraPoses`, `Settings.DoubleTapDragZoom`, `Settings.TapOffToDeselect`, `Settings.RobotControlsCameraOverlay`, `Settings.CameraOverlayFit`, `Settings.DetectionBoxStyle`, `Settings.ZoneStyle`, `Settings.MapStyle`, `Settings.MapColourAmount`, `Settings.MapFlatHue` and `Settings.MapFlatOpacity`, and `URammsSettingsSubsystem::OnSettingsChanged` fires with the setting's name.
- **Changing them from code:** `URammsSettingsSubsystem` has a setter for each, plus `OpenSettings`, `CloseSettings`, `ToggleSettings` and `ResetToDefaults`.
- **Adding a setting:** a property on `URammsUserSettings`, a setter and an `Apply` step on the subsystem, and a row in `URammsSettingsPanel::BuildContent`. The panel's controls are `URammsSettingsSwitch`, `URammsSettingsSegmented` and `URammsSettingsSlider`.
- **Console:** `ramms.Settings.Open`, `ramms.Settings.Close` and `ramms.Connections`. Outside Shipping, for scripted UI tests and touch debugging: `ramms.UI.Tap X Y` and `ramms.UI.TapWidget Name` click the viewport through Slate; `ramms.UI.TouchDrag X0 Y0 X1 Y1 [Seconds]` drags a finger through Slate's touch events; `ramms.UI.WidgetsAt X Y` logs the widgets a touch at a viewport pixel would hit, leaf first, with their names, visibility and size.

## Event Bus — `URammsUISubsystem`

`UWorldSubsystem` acting as the central event hub.

### Robot controller registry

Auto-discovery: actors implementing `IRammsRobotController` register/unregister via `RegisterRobotController()` / `UnregisterRobotController()`. Query with `FindRobotController()`, `FindRobotControllerByName()`, `GetAllRobotControllers()`.

### Typed event delegates

| Delegate | Payload |
|---|---|
| `OnTaskAction` | `ERammsTaskAction` |
| `OnArmTaskChanged` | `ERammsArmTask NewTask, ERammsArmTask PreviousTask` |
| `OnRobotStateChanged` | `const FRammsRobotState&` |
| `OnSeatStateChanged` | `ERammsSeatAxis, float` |
| `OnToolbarItemClicked` | `FName ItemID` |
| `OnToolbarToggle` | `FName ItemID, bool bIsActive` |
| `OnOverlayToggle` | `ERammsOverlayType, bool bVisible` |
| `OnVisualizationLayerToggle` | `ERammsVisualizationLayer, bool bEnabled` |
| `OnHighlight` | `ERammsHighlightTarget, bool bHighlighted, FLinearColor` |
| `OnLayoutTransitionRequest` | `FName LayoutName, bool bAnimated` |
| `OnCustomUIEvent` | `const FRammsUIEvent&` (rich payload — see below) |
| `OnPropertyChanged` | `FName Key, const FString& Value` |
| `OnRobotCommandSent` | `FName CommandName, bool bAccepted` |
| `OnThemeChanged` | `URammsUIStyle* NewStyle` |

### Custom events — `FRammsUIEvent`

Rich payload struct: `EventName`, typed fields (`bEnabled`, `FloatValue`, `IntValue`, `ColorValue`, `VectorValue`, `StringValue`), an `FInstancedStruct StructPayload`, and a `TMap<FName, FString> Properties` bag with typed getters (`GetPayloadFloat`, `GetPayloadBool`, …).

### Key-value property store

`SetProperty()` / `GetProperty()` with typed convenience: `GetPropertyAsFloat()`, `GetPropertyAsInt()`, `GetPropertyAsBool()`, `GetPropertyAsByte()`. Changes fire `OnPropertyChanged`.

### Robot command dispatch

| Method | Scope |
|---|---|
| `SendRobotCommand(FName)` | First registered controller |
| `SendRobotCommandWithValue(FName, uint8)` | First registered controller |
| `SendRobotCommandWithPayload(FName, FInstancedStruct)` | First registered controller |
| `BroadcastRobotCommand(FName)` | All controllers |
| `BroadcastRobotCommandWithValue(FName, uint8)` | All controllers |
| `BroadcastRobotCommandWithPayload(FName, FInstancedStruct)` | All controllers |

### Layout & theme management

`BroadcastLayoutTransitionRequest(FName, bool bAnimated)` — triggers `OnLayoutTransitionRequest`.
`SetTheme()` / `SetDarkTheme()` / `SetLightTheme()` — see [Theme System](#theme-system).

---

## Interfaces

| Interface | Purpose |
|---|---|
| `IRammsCameraProvider` | Camera frame source (`OnCameraFrameReady`) |
| `IRammsRobotController` | Robot command sink — `SendCommand`, `SendCommandWithValue`, `SendCommandWithPayload`, arm/RAMMP Gen1/seat control, state queries. Full C++ / Blueprint polymorphism via `BlueprintNativeEvent`. |
| `IRammsStateProvider` | Robot state source |
| `IRammsDataSource` | Generic data source |
| `IRammsCommandSink` | Generic command sink |

---

## Shaders

The plugin's `Shaders/` folder is mapped to `/RammsUI` by the `RammsUIShaders` module, which loads at `PostConfigInit`: before any RammsUI class is constructed, so a material that a constructor loads (the camera widget's default `M_CameraImage`) finds its includes.

| File | Purpose |
|---|---|
| `/RammsUI/Private/RammsPGM.ush` | GPU PGM: exact-texel depth reads, deprojection, far-side edge check, degenerate-vertex collapse, parallax-corrected colour |
| `/RammsUI/Private/RammsPointCloud.ush` | GPU point cloud: per-point quads facing the viewer, colour (camera, distance, height, solid), round mask |
| `/RammsUI/Private/RammsRoundedCorners.ush` | SDF-based rounded-corner masking |
| `/RammsUI/Private/RammsProjection.ush` | Camera projection utilities |
| `/RammsUI/Private/RammsOutline.usf` | Outline post-process effect |
| `/RammsUI/Private/RammsOutlineCommon.ush` | Shared outline utilities |

---

## Usage Examples (C++)

### 1. Subscribing to events

```cpp
URammsUISubsystem* UI = GetWorld()->GetSubsystem<URammsUISubsystem>();

// Robot state changes
UI->OnRobotStateChanged.AddDynamic(this, &AMyActor::HandleRobotState);

// Toolbar toggle
UI->OnToolbarToggle.AddDynamic(this, &AMyActor::HandleToolbarToggle);

// Custom events with typed payload
UI->OnCustomUIEvent.AddDynamic(this, &AMyActor::HandleCustomEvent);
```

### 2. Switching themes at runtime

```cpp
URammsUISubsystem* UI = GetWorld()->GetSubsystem<URammsUISubsystem>();

// Built-in presets
UI->SetDarkTheme();
UI->SetLightTheme();

// Custom theme data asset
UI->SetTheme(MyCustomStyleAsset);

// React to changes
UI->OnThemeChanged.AddDynamic(this, &AMyHUD::OnThemeSwitch);
```

### 3. Registering a layout with orientation variants

```cpp
URammsLayoutHost* Host = /* your layout host widget */;

// Register two layouts
Host->AddLayout(UMyDriveLayout::StaticClass(), TEXT("Drive"));
Host->AddLayout(UMyArmLayout::StaticClass(),   TEXT("Arm"));

// Map portrait orientation variants
Host->PortraitLayoutMap.Add(TEXT("Drive"), TEXT("Drive_Portrait"));
Host->PortraitLayoutMap.Add(TEXT("Arm"),   TEXT("Arm_Portrait"));

// Add shared widgets to the pool — they follow the active layout
Host->AddPoolWidget(TEXT("CameraFeed"), MyCameraWidget);
Host->AddPoolWidget(TEXT("StatusBar"),  MyStatusPanel);

// Transition with crossfade
Host->TransitionToLayout(TEXT("Drive"), /*bAnimated=*/ true);
```

### 4. Sending a robot command

```cpp
URammsUISubsystem* UI = GetWorld()->GetSubsystem<URammsUISubsystem>();

// Simple command
UI->SendRobotCommand(TEXT("EStop"));

// Command with value
UI->SendRobotCommandWithValue(TEXT("SetSpeed"), 3);

// Command with struct payload (broadcast to all controllers)
FInstancedStruct Payload;
Payload.InitializeAs<FMyWaypointData>(TargetLocation, Tolerance);
UI->BroadcastRobotCommandWithPayload(TEXT("NavigateTo"), Payload);
```

---

## Remote Control

| Class | Description |
|---|---|
| `URammsRemoteBridge` | Static function library for UE Remote Control API integration — widget discovery, status panel updates, and notification dispatch |

---

## License

See [LICENSE](LICENSE) in this directory.
