# StageTourDLSS

NVIDIA DLSS Super Resolution for **Stage Tour** (RedOctane, Unity 6000.3, URP, Direct3D 11) on PC.
No ReShade needed.

## How it works

Stage Tour's PC build still contains the DLSS renderer feature from its Nintendo Switch 2 version
(`DLSS.DLSSFeature` on the main URP renderer). On PC it is switched off, never jitters the camera,
and its pass only stretches the low-resolution image to full size. StageTourDLSS, loaded as
`version.dll`:

1. switches that feature on with the chosen DLSS mode's scale ratio, and keeps URP's render scale
   there (the game resets it when a scene loads);
2. calls the feature's own `UpdateJitterMatrix` every frame, so the camera is jittered (Halton);
3. replaces the pass's stretch with DLSS (NGX, Direct3D 11) on Unity's render thread
   (`CommandBuffer.IssuePluginEventAndData`), fed with the pass's own colour, depth and motion
   vectors. Depth and motion vectors get small typed copies first (the game's are typeless).

If anything is missing, or NGX can't start, the game's own pass runs as before.

## Install

Copy `version.dll`, `nvngx_dlss.dll` and (optionally) `StageTourDLSS.ini` next to `StageTour.exe`.
An NVIDIA RTX GPU is needed. The ini is written with defaults on first start.

## Settings (`StageTourDLSS.ini`)

| Key | Values |
|---|---|
| `Enabled` | 1 = DLSS, 0 = the game as it ships |
| `Mode` | `DLAA`, `Quality` (default), `Balanced`, `Performance`, `UltraPerformance` |
| `Preset` | `Auto` (K for DLAA to Balanced, M for Performance, L for Ultra Performance), `J`, `K`, `L`, `M` |
| `[Keys] Toggle` | `F6` (default): DLSS on/off. Off = the game as it ships (its own render scale back) |
| `[Keys] Mode` | `F7` (default): cycle DLAA, Quality, Balanced, Performance, Ultra Performance; applied live and saved as `Mode` |
| `[Debug] Keys` | 1: F8 = cycle jitter signs, F9 = cycle motion vector signs (testing only) |

Keys accept `F1`-`F12` or `None`. Each key press shows a short message near the top of the game
window ("DLSS: On   Quality (67%)"); it is a separate click-through window, so it shows in
borderless and windowed mode but not over exclusive fullscreen.

The game's own Anti-Aliasing and Render Scale settings are overridden while DLSS is on.

## Build

`.\build.ps1 [-Install] [-Uninstall] [-Probe]` (MSVC x64). `-Probe` builds the investigation
probe in `tools\probe` instead (dumps the DLSS classes and live renderer objects; see
`docs\FINDINGS.md`).

## Third-party

MinHook (BSD 2-clause), NVIDIA NGX SDK and DLSS (NVIDIA RTX SDKs license).
