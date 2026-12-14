# Stage Tour findings (2026-12-14, game v0.4+c004559)

- **Engine**: Unity 6000.3.19f1, URP (Forward+), IL2CPP (global-metadata v39), Direct3D 11 by
  default (the D3D12 Agility folder ships too). Not Unreal: there is no TSR.
- **Game AA setting**: `AntiAliasingEnumSettingValues` = Off / SMAA. The main camera's
  `UniversalAdditionalCameraData.m_Antialiasing` is FXAA. `UseFSR` = FSR 1 (spatial),
  `RenderScale` in `LocalLow\RedOctane Games\Stage Tour\release\save\settings.json`.
- **Switch 2 DLSS**: `SettingsConfig.Switch2DLSSFeatures`; `DLSS.DLSSFeature` (in
  Unity.RenderPipelines.Universal.Runtime) is item 6 of renderer "Renderer"'s features, inactive
  on PC. `DLSS_PRESET` = DEFAULT/H/I, `DLSS_METHOD` = SCALLING_1X_2X / SCALLING_3X / DLAA.
  Settings: scaleRatio 2, optimalScaling true, passEvent BeforeRenderingPostProcessing; the pass
  requests Motion input.
- **On PC** `DLSSRenderPass.ExecutePass` only does `Blitter.BlitTexture(input -> output)`; no NGX
  code; Unity's NVIDIA module classes are stripped. `UpdateJitterMatrix(ref UniversalCameraData,
  int phases, ref Vector2)` exists (Halton offset, `SetViewProjectionAndJitterMatrix`) but nothing
  calls it on PC.
- **Switching the feature on** (`SetActive(true)` + `updatedSettings`) makes it set URP's
  `m_RenderScale` to 1/scaleRatio; the game resets it to its own setting when a scene loads.
- **Pass textures (4K output, Quality)**: colour 2560x1440 R11G11B10_FLOAT, depth
  R32G8X24_TYPELESS, motion R16G16_TYPELESS (URP UV-space current - previous), output 3840x2160
  R11G11B10_FLOAT with SRV|RTV|UAV.
- **Threading**: IL2CPP reflection from a worker thread while the game starts crashed it; all
  IL2CPP work is done on the main thread (PeekMessageW on the UnityWndClass window's thread).
  Unity's crash handler (UnityCrashHandler64.exe) loads version.dll too.
- Other things in the user's install: ReShade (dxgi.dll), RenoDX unityengine add-on, a third-party
  "GITC-Uplift" add-on. No anti-cheat folder; EOS SDK for online play.
