"""SpaceGame UE 5.8 DX12/Vulkan SM6 + Nanite + Lumen Tiered Layered Material System.

Targets full Shader Model 6 (DX12 / Vulkan / M3+ Metal 3) with automatic
MaterialQualitySwitch fallback so Low/Medium (M1 Mac Metal SM5) stays <= 8 texture
samplers (well under Metal's 16-sampler hardware cap) while High/Epic runs the full
3-layer world-aligned triplanar Climate x Wealth x Nanite Displacement stack.

Imports SpaceGame's real CC0 scanned PBR library + high-res UI/signage atlases from
SourceAssets/pbr_library/ into /Game/Materials/PBR/.

Creates:
  - /Game/Materials/PBR/M_SpaceGame_TieredMaster
      * MaterialQualitySwitch:
          - High/Epic/Default (SM6): Full 6-map Triplanar + 3-Layer + Nanite WPO
          - Low/Medium (Metal SM5):  Lightweight 3-map (<= 8 samplers total) UV/single-plane
      * Layer 1: Real scanned PBR (Col, Nor, Rough, AO, Metal, Disp) + Tint + Macro Breakup
      * Layer 2: Wealth / Condition Cavity Grime, Derelict Patina & Edge Wear
      * Layer 3: Climate Top-Slope Accumulation (Arctic Snow, Arid Dust, Volcanic Ash,
                 Wealth-coupled Temperate Moss)
      * Optional Nanite Displacement / WPO relief hook (DisplacementStrength)
  - /Game/Materials/PBR/M_SpaceGame_DecalMaster
      * Deferred Decal master for leaks, rust drips, blast scorches, stencils & sci-fi signage
  - /Game/Materials/PBR/M_SpaceGame_UI_Screen
      * Lumen emissive/scanline aerospace display master wired to ui_screens_atlas.png
        with TileX, TileY, ScanlineIntensity, EmissiveBoost & Tint parameters
  - /Game/Materials/PBR/M_SpaceGame_Emissive
      * Lumen-ready emissive strips, signage & landing pad beacons
  - /Game/Materials/PBR/M_SpaceGame_Glass
      * Translucent PBR architectural glass with Fresnel & refraction
  - /Game/Materials/PBR/Instances/
      * All 15 canonical base PBR instances + MI_PBR_ForgedGunmetal (smooth dark-metal alias)
      * Culture x Climate x Wealth preset instances
      * UI Screen, Decal, Emissive & Glass instances

Usage (inside Unreal Editor Python):
  import tiered_materials
  tiered_materials.build_all()
"""

from __future__ import annotations

import json
import math
import os
import struct
import subprocess
import tempfile
import zlib
from pathlib import Path
from typing import Any

try:
    import unreal
except ImportError:
    unreal = None

HERE = Path(__file__).resolve().parent
PROJECT = HERE.parents[1]
PBR_LIB_DIR = PROJECT / "SourceAssets" / "pbr_library"
SHIP_TEX_DIR = PROJECT / "SourceAssets" / "generated" / "ship_textures"
MANIFEST_PATH = PBR_LIB_DIR / "manifest.json"
MATERIAL_SPEC_PATH = PROJECT / "Content" / "Data" / "material_spec.json"

ROOT_FOLDER = "/Game/Materials/PBR"
TEX_FOLDER = f"{ROOT_FOLDER}/Textures"
DECAL_TEX_FOLDER = f"{ROOT_FOLDER}/Decals"
MI_FOLDER = f"{ROOT_FOLDER}/Instances"


# ---------------------------------------------------------------------------
# HLSL SM6 Shaders (DX12 / Vulkan / Nanite / Lumen — Full Triplanar + 3-Layer)
# ---------------------------------------------------------------------------

TIERED_MASTER_HLSL = r"""
struct FSGTiered
{
    float Hash31(float3 p)
    {
        p = frac(p * 0.1031);
        p += dot(p, p.yzx + 33.33);
        return frac((p.x + p.y) * p.z);
    }
    float Noise3D(float3 p)
    {
        float3 i = floor(p);
        float3 f = frac(p);
        f = f * f * (3.0 - 2.0 * f);
        float n000 = Hash31(i + float3(0,0,0));
        float n100 = Hash31(i + float3(1,0,0));
        float n010 = Hash31(i + float3(0,1,0));
        float n110 = Hash31(i + float3(1,1,0));
        float n001 = Hash31(i + float3(0,0,1));
        float n101 = Hash31(i + float3(1,0,1));
        float n011 = Hash31(i + float3(0,1,1));
        float n111 = Hash31(i + float3(1,1,1));
        float nx00 = lerp(n000, n100, f.x);
        float nx10 = lerp(n010, n110, f.x);
        float nx01 = lerp(n001, n101, f.x);
        float nx11 = lerp(n011, n111, f.x);
        float nxy0 = lerp(nx00, nx10, f.y);
        float nxy1 = lerp(nx01, nx11, f.y);
        return lerp(nxy0, nxy1, f.z);
    }
    float Fbm3D(float3 p)
    {
        return Noise3D(p) * 0.52
             + Noise3D(p * 2.07 + float3(11.3, 5.1, 7.9)) * 0.30
             + Noise3D(p * 4.31 + float3(3.7, 13.7, 2.3)) * 0.18;
    }
    float3 UnpackNor(float4 s, float str)
    {
        float2 xy = (s.rg * 2.0 - 1.0) * str;
        return normalize(float3(xy.x, xy.y, sqrt(saturate(1.0 - dot(xy, xy)))));
    }
};

FSGTiered SG;

// Object/Local position in true physical meters: TransformPosition(WORLD -> LOCAL) divides out
// ActorScale3D / HISM per-instance scale; restoring per-axis scale via |LocalToWorld * e_i| keeps
// 1:1 physical meter triplanar tiling on non-unit-scaled static meshes while preserving sub-mm
// LWC precision on 640+ km spherical planets and 100% axis alignment with walls/floors/roofs!
float3 objScale = max(float3(length(AxisXWS), length(AxisYWS), length(AxisZWS)), float3(1e-4, 1e-4, 1e-4));
float3 lpMeters = (LP * objScale) * 0.01;
float3 nLS = normalize(LNorm * objScale + float3(0.0, 0.0, 1e-5));
float3 nWS = normalize(VNorm + float3(0.0, 0.0, 1e-5));

// Per-instance custom data (HISM, indices 0..5) + CustomPrimitiveData (StaticMeshComponent, indices 0..5)
// Priority: HISM PerInstanceCustomData (>= 0) -> Streamed StaticMesh CustomPrimitiveData (cpdActive && >= 0) -> MI scalar default!
// Unset UPrimitiveComponent CPD slots read 0.0 on GPU, whereas ApplyStaticMeshWeatheringCustomPrimitiveData
// always writes WeatherSeed in [0.001..0.999] into slot 5 (so cpdActive cleanly distinguishes populated CPD from unset 0.0).
bool cpdActive = (CPD_WeatherSeed > 0.0005) || (CPD_DirtGrime > 0.0005) || (CPD_SandblastWear > 0.0005)
               || (CPD_OilRustStreaks > 0.0005) || (CPD_WetPuddleSheen > 0.0005) || (CPD_FloorScuffDust > 0.0005);
float effDirtGrime  = (CID_DirtGrime      >= 0.0) ? saturate(CID_DirtGrime)      : ((cpdActive && CPD_DirtGrime      >= 0.0) ? saturate(CPD_DirtGrime)      : saturate(DirtGrime));
float effSandblast  = (CID_SandblastWear  >= 0.0) ? saturate(CID_SandblastWear)  : ((cpdActive && CPD_SandblastWear  >= 0.0) ? saturate(CPD_SandblastWear)  : saturate(SandblastWear));
float effOilRust    = (CID_OilRustStreaks >= 0.0) ? saturate(CID_OilRustStreaks) : ((cpdActive && CPD_OilRustStreaks >= 0.0) ? saturate(CPD_OilRustStreaks) : saturate(OilRustStreaks));
float effWetPuddle  = (CID_WetPuddleSheen >= 0.0) ? saturate(CID_WetPuddleSheen) : ((cpdActive && CPD_WetPuddleSheen >= 0.0) ? saturate(CPD_WetPuddleSheen) : saturate(WetPuddleSheen));
float effFloorScuff = (CID_FloorScuffDust >= 0.0) ? saturate(CID_FloorScuffDust) : ((cpdActive && CPD_FloorScuffDust >= 0.0) ? saturate(CPD_FloorScuffDust) : saturate(FloorScuffDust));
float effSeed       = (CID_WeatherSeed    >= 0.0) ? frac(CID_WeatherSeed)        : ((cpdActive && CPD_WeatherSeed    >= 0.0) ? frac(CPD_WeatherSeed)        : InstRand);

// Per-instance subtle UV & weathering shift so neighboring buildings never share identical grime patterns
float3 instOff = float3(effSeed * 17.3, effSeed * 9.7, effSeed * 5.1);

// Local-space triplanar weights (crisp blend exponent = 4.0)
float3 triW = pow(abs(nLS), 4.0);
triW /= max(triW.x + triW.y + triW.z, 1e-5);

float tileScale = UVScale / max(PhysicalSizeM, 0.05);
float2 uvX = (lpMeters.yz + instOff.yz) * tileScale;
float2 uvY = (lpMeters.xz + instOff.xz) * tileScale;
float2 uvZ = (lpMeters.xy + instOff.xy) * tileScale;
float2 uvFlat = UV * UVScale;

// LWC-safe camera distance in meters from PixelDepth (works at 640 km planets & in orbit, 0 extra samplers).
float camDistM = max(CamDistCm, 0.0) * 0.01;
float largePanel = smoothstep(5.5, 8.0, PhysicalSizeM);
// Zero blurry 12.5m macro smear at eye-level (0-7 m); full anti-tiling macro breakup in aerial views (>= 26 m).
float macroDistFade = smoothstep(7.0, 26.0, camDistM);
// Eye-level tactile micro-detail (~0.55 m -> ~3,700 px/m) within 0-14 m using already-bound Nor/Rough/AO maps.
float microFade = (1.0 - smoothstep(4.0, 14.0, camDistM)) * lerp(1.0, 0.35, largePanel);

// Precompute UV screen-space gradients outside dynamic branches for quad-coherent Texture2DSampleGrad.
float2 duvX_dx = ddx(uvX); float2 duvX_dy = ddy(uvX);
float2 duvY_dx = ddx(uvY); float2 duvY_dy = ddy(uvY);
float2 duvZ_dx = ddx(uvZ); float2 duvZ_dy = ddy(uvZ);
float2 duvF_dx = ddx(uvFlat); float2 duvF_dy = ddy(uvFlat);

// Sample full SM6 real scanned PBR textures (Triplanar vs UV controlled by UseTriplanar)
float3 colTex;
float roughTex;
float aoTex;
float metalTex;
float dispTex;
float3 norTS;

if (UseTriplanar > 0.5)
{
    // Dual-scale macro weathering (~12.5m architectural panel/weathering scale blended with
    // fine ~2m scanned PBR). Distance-gated so 0-7 m eye-level surfaces stay razor-crisp with
    // zero blurry macro smear, while >= 26 m aerial views keep full anti-tiling macro breakup.
    float macroMix = lerp(0.35, 0.10, largePanel);
    float norMacroMix = lerp(0.32, 0.08, largePanel);
    macroMix *= macroDistFade;
    norMacroMix *= macroDistFade;

    float macroScale = 0.08 * UVScale;
    float macroRatio = macroScale / max(tileScale, 1e-4);
    float2 uvMX = (lpMeters.yz + instOff.yz * 0.41) * macroScale;
    float2 uvMY = (lpMeters.xz + instOff.xz * 0.41) * macroScale;
    float2 uvMZ = (lpMeters.xy + instOff.xy * 0.41) * macroScale;

    float3 colFine = Texture2DSample(TCol, TColSampler, uvX).rgb * triW.x
                   + Texture2DSample(TCol, TColSampler, uvY).rgb * triW.y
                   + Texture2DSample(TCol, TColSampler, uvZ).rgb * triW.z;
    float3 colMacro = colFine;
    if (macroMix > 0.005)
    {
        colMacro = Texture2DSampleGrad(TCol, TColSampler, uvMX, duvX_dx * macroRatio, duvX_dy * macroRatio).rgb * triW.x
                 + Texture2DSampleGrad(TCol, TColSampler, uvMY, duvY_dx * macroRatio, duvY_dy * macroRatio).rgb * triW.y
                 + Texture2DSampleGrad(TCol, TColSampler, uvMZ, duvZ_dx * macroRatio, duvZ_dy * macroRatio).rgb * triW.z;
    }
    colTex = lerp(colFine, colMacro, macroMix);

    float roughFine = Texture2DSample(TRough, TRoughSampler, uvX).r * triW.x
                    + Texture2DSample(TRough, TRoughSampler, uvY).r * triW.y
                    + Texture2DSample(TRough, TRoughSampler, uvZ).r * triW.z;
    float roughMacro = roughFine;
    if (macroMix > 0.005)
    {
        roughMacro = Texture2DSampleGrad(TRough, TRoughSampler, uvMX, duvX_dx * macroRatio, duvX_dy * macroRatio).r * triW.x
                   + Texture2DSampleGrad(TRough, TRoughSampler, uvMY, duvY_dx * macroRatio, duvY_dy * macroRatio).r * triW.y
                   + Texture2DSampleGrad(TRough, TRoughSampler, uvMZ, duvZ_dx * macroRatio, duvZ_dy * macroRatio).r * triW.z;
    }
    roughTex = lerp(roughFine, roughMacro, macroMix);

    aoTex = Texture2DSample(TAO, TAOSampler, uvX).r * triW.x
          + Texture2DSample(TAO, TAOSampler, uvY).r * triW.y
          + Texture2DSample(TAO, TAOSampler, uvZ).r * triW.z;

    metalTex = Texture2DSample(TMetal, TMetalSampler, uvX).r * triW.x
             + Texture2DSample(TMetal, TMetalSampler, uvY).r * triW.y
             + Texture2DSample(TMetal, TMetalSampler, uvZ).r * triW.z;

    dispTex = Texture2DSample(TDisp, TDispSampler, uvX).r * triW.x
            + Texture2DSample(TDisp, TDispSampler, uvY).r * triW.y
            + Texture2DSample(TDisp, TDispSampler, uvZ).r * triW.z;

    float nStr = NormalStrength * lerp(0.65, 0.58, largePanel);
    float3 nx = SG.UnpackNor(Texture2DSample(TNor, TNorSampler, uvX), nStr);
    float3 ny = SG.UnpackNor(Texture2DSample(TNor, TNorSampler, uvY), nStr);
    float3 nz = SG.UnpackNor(Texture2DSample(TNor, TNorSampler, uvZ), nStr);
    float3 norFine = normalize(nx * triW.x + ny * triW.y + nz * triW.z);

    float3 norMacro = norFine;
    if (norMacroMix > 0.005)
    {
        float3 mnx = SG.UnpackNor(Texture2DSampleGrad(TNor, TNorSampler, uvMX, duvX_dx * macroRatio, duvX_dy * macroRatio), nStr * 0.85);
        float3 mny = SG.UnpackNor(Texture2DSampleGrad(TNor, TNorSampler, uvMY, duvY_dx * macroRatio, duvY_dy * macroRatio), nStr * 0.85);
        float3 mnz = SG.UnpackNor(Texture2DSampleGrad(TNor, TNorSampler, uvMZ, duvZ_dx * macroRatio, duvZ_dy * macroRatio), nStr * 0.85);
        norMacro = normalize(mnx * triW.x + mny * triW.y + mnz * triW.z);
    }
    norTS = normalize(lerp(norFine, norMacro, norMacroMix));

    // Close-range calm tactile micro-detail (0 extra samplers; dynamic-branched so distant pixels pay zero cost)
    if (microFade > 0.01)
    {
        float microMult = 3.6;
        float2 uvMicroX = uvX * microMult + float2(0.37, 0.71);
        float2 uvMicroY = uvY * microMult + float2(0.53, 0.19);
        float2 uvMicroZ = uvZ * microMult + float2(0.13, 0.61);

        float3 dnx = SG.UnpackNor(Texture2DSampleGrad(TNor, TNorSampler, uvMicroX, duvX_dx * microMult, duvX_dy * microMult), nStr);
        float3 dny = SG.UnpackNor(Texture2DSampleGrad(TNor, TNorSampler, uvMicroY, duvY_dx * microMult, duvY_dy * microMult), nStr);
        float3 dnz = SG.UnpackNor(Texture2DSampleGrad(TNor, TNorSampler, uvMicroZ, duvZ_dx * microMult, duvZ_dy * microMult), nStr);
        float3 norMicro = normalize(dnx * triW.x + dny * triW.y + dnz * triW.z);

        float roughMicro = Texture2DSampleGrad(TRough, TRoughSampler, uvMicroX, duvX_dx * microMult, duvX_dy * microMult).r * triW.x
                         + Texture2DSampleGrad(TRough, TRoughSampler, uvMicroY, duvY_dx * microMult, duvY_dy * microMult).r * triW.y
                         + Texture2DSampleGrad(TRough, TRoughSampler, uvMicroZ, duvZ_dx * microMult, duvZ_dy * microMult).r * triW.z;
        float aoMicro = Texture2DSampleGrad(TAO, TAOSampler, uvMicroX, duvX_dx * microMult, duvX_dy * microMult).r * triW.x
                      + Texture2DSampleGrad(TAO, TAOSampler, uvMicroY, duvY_dx * microMult, duvY_dy * microMult).r * triW.y
                      + Texture2DSampleGrad(TAO, TAOSampler, uvMicroZ, duvZ_dx * microMult, duvZ_dy * microMult).r * triW.z;

        norTS = normalize(float3(norTS.xy + norMicro.xy * (0.14 * microFade), norTS.z));
        roughTex = saturate(roughTex + (roughMicro - 0.5) * (0.14 * microFade));
        colTex *= lerp(1.0, lerp(0.92, 1.04, aoMicro), 0.25 * microFade);
    }
}
else
{
    colTex   = Texture2DSample(TCol, TColSampler, uvFlat).rgb;
    roughTex = Texture2DSample(TRough, TRoughSampler, uvFlat).r;
    aoTex    = Texture2DSample(TAO, TAOSampler, uvFlat).r;
    metalTex = Texture2DSample(TMetal, TMetalSampler, uvFlat).r;
    dispTex  = Texture2DSample(TDisp, TDispSampler, uvFlat).r;
    norTS    = SG.UnpackNor(Texture2DSample(TNor, TNorSampler, uvFlat), NormalStrength * 0.65);

    // Crisp calm UV-space close-range tactile micro-detail (0 extra samplers)
    if (microFade > 0.01)
    {
        float microMult = 3.6;
        float2 uvFlatMicro = uvFlat * microMult + float2(0.37, 0.71);
        float3 norMicro = SG.UnpackNor(Texture2DSampleGrad(TNor, TNorSampler, uvFlatMicro, duvF_dx * microMult, duvF_dy * microMult), NormalStrength * 0.65);
        float roughMicro = Texture2DSampleGrad(TRough, TRoughSampler, uvFlatMicro, duvF_dx * microMult, duvF_dy * microMult).r;
        float aoMicro = Texture2DSampleGrad(TAO, TAOSampler, uvFlatMicro, duvF_dx * microMult, duvF_dy * microMult).r;

        norTS = normalize(float3(norTS.xy + norMicro.xy * (0.14 * microFade), norTS.z));
        roughTex = saturate(roughTex + (roughMicro - 0.5) * (0.14 * microFade));
        colTex *= lerp(1.0, lerp(0.92, 1.04, aoMicro), 0.25 * microFade);
    }
}

// ---------------------------------------------------------------------------
// LAYER 1: Base Scan + Palette Tint + Daylight Albedo Calibration + AO + Breakup
// ---------------------------------------------------------------------------
float3 noiseP = lpMeters + instOff;
float macroVar = SG.Fbm3D(noiseP * 0.14);
float archPanelVar = SG.Fbm3D(float3(noiseP.x * 0.08, noiseP.y * 0.08, noiseP.z * 0.032));
float driftNoise = SG.Fbm3D(noiseP * 0.65 + float3(macroVar * 1.4, -macroVar * 1.0, macroVar * 0.6));
float fineNoise = SG.Noise3D(noiseP * 4.5 + float3(InstRand * 5.3, 1.7, 3.1));

float wealthClamped = saturate(Wealth);
float wearClamped = saturate(Wear);
float varAmp = 0.09 + (1.0 - wealthClamped) * 0.13;
float macroMult = lerp(1.0 - varAmp, 1.0 + varAmp * 0.55, macroVar * 0.62 + archPanelVar * 0.38);
float vertWall = 1.0 - smoothstep(0.45, 0.78, abs(nLS.z));
float rainStreak = smoothstep(0.56, 0.84, archPanelVar) * vertWall * (0.14 + 0.16 * (1.0 - wealthClamped));
macroMult *= (1.0 - rainStreak);
float instMult = 0.96 + 0.08 * InstRand;

float baseMetal = (MetallicOverride >= 0.0) ? saturate(MetallicOverride) : saturate(metalTex * MetallicScale);
float baseRough = clamp(roughTex + RoughBias + (0.5 - wealthClamped) * 0.14, RoughMin, RoughMax);
float baseAO = clamp(aoTex, 0.22, 1.0);
float3 baseNor = norTS;

// Cycles-matched albedo calibration (0.68..0.85 dielectrics, ~0.85+ metals so surfaces stay rich, never crushed dark).
float3 rawCol = colTex * PrimaryTint.rgb * lerp(1.0, aoTex, 0.45) * macroMult * instMult;
float calScale = lerp(max(AlbedoCalibration, 0.10), lerp(max(AlbedoCalibration, 0.10), 0.92, 0.55), step(0.45, baseMetal));
float3 baseCol = rawCol * calScale;

// ---------------------------------------------------------------------------
// LAYER 2: Wealth / Condition Cavity Grime, Derelict Patina & Edge Wear
// ---------------------------------------------------------------------------
// Guard against UE5 default white (1,1,1) VertexColor on meshes without baked Wear vertex colors!
// Baked Wear meshes encode R=convex edge, G=cavity grime, B=0.0; un-baked meshes have R=G=B=1.0.
// Without this guard, un-baked dark metallic meshes trigger full-face 22cm fineNoise edge sparkle!
float hasBakedVCol = 1.0 - step(0.95, min(WearVCol.r, min(WearVCol.g, WearVCol.b)));
float vEdge = saturate(WearVCol.r) * hasBakedVCol;
float vCavity = saturate(WearVCol.g) * hasBakedVCol;

float grimeIntensity = saturate((1.0 - wealthClamped) * 0.60 + wearClamped * 0.35);
float edgeIntensity = saturate(wearClamped * 0.65 + (1.0 - wealthClamped) * 0.30);

// Crevice cavity driven by scanned AO + VertexColor.G (baked architectural cavity)
float cavity = saturate(pow(vCavity, 1.5) * 0.55 + (1.0 - aoTex) * 0.58);
float grimeMask = saturate(cavity * lerp(0.35, 1.05, driftNoise) * grimeIntensity);

// Low-wealth derelict blotchy rust/staining across open panels (refined to avoid heavy brown camo)
float derelictAmt = saturate((0.45 - wealthClamped) * 1.45);
float stainMask = smoothstep(0.52, 0.80, driftNoise) * derelictAmt * 0.24;
float3 stainCol = lerp(float3(0.06, 0.055, 0.05), float3(0.09, 0.055, 0.036), saturate(baseMetal + 0.15));
baseCol = lerp(baseCol, stainCol, stainMask);
baseRough = lerp(baseRough, 0.88, stainMask);
baseMetal = lerp(baseMetal, 0.08, stainMask);

// Apply dark crevice grime/soot
baseCol = lerp(baseCol, float3(0.025, 0.022, 0.019), grimeMask * 0.56);
baseRough = lerp(baseRough, 0.90, grimeMask);
baseMetal = lerp(baseMetal, 0.04, grimeMask);
baseAO = clamp(baseAO * lerp(1.0, 0.66, grimeMask), 0.18, 1.0);

// Edge wear driven by VertexColor.R (baked convex edges) + fine scuff breakup
float edgeMask = saturate(pow(vEdge, 1.7) * lerp(0.35, 1.15, fineNoise) * edgeIntensity);
float3 metalEdgeCol = float3(0.34, 0.36, 0.39);
float3 stoneEdgeCol = saturate(baseCol * 1.25 + 0.03);
baseCol = lerp(baseCol, lerp(stoneEdgeCol, metalEdgeCol, step(0.25, baseMetal)), edgeMask * 0.55);
baseRough = lerp(baseRough, lerp(0.86, 0.36, step(0.25, baseMetal)), edgeMask * 0.65);
baseMetal = lerp(baseMetal, lerp(baseMetal, 0.88, step(0.25, baseMetal)), edgeMask * 0.65);

// ---------------------------------------------------------------------------
// LAYER 2B: Generalizable 4-Tier 5-Vector Procedural Weathering (0 Extra Samplers!)
//   Refined architectural balance: preserves clean sandstone/slate/painted-steel base tones
//   with realistic baseboard splash (Z=0..1.4m), subtle vertical streaks & gentle edge patina,
//   80% rooftop grime/rust suppression (nLS.z > 0.75 & groundH > 3.0m -> <= 0.18 darken),
//   and crisp flush shader-level mirror puddles on upward horizontal roads/sidewalks!
// ---------------------------------------------------------------------------
float groundH = max(lpMeters.z, 0.0);
float topFaceStrictW = smoothstep(0.78, 0.90, nLS.z);
float topFaceSoftW   = smoothstep(0.70, 0.88, nLS.z + (driftNoise - 0.5) * 0.14);
float upperRoofMask  = smoothstep(0.75, 0.88, nLS.z) * smoothstep(2.6, 3.4, groundH);
float nonRoofW       = 1.0 - upperRoofMask * 0.82;
float heavyDirt      = smoothstep(0.42, 0.90, effDirtGrime);
float extremeDirt    = smoothstep(0.72, 1.00, effDirtGrime);
float heavySand      = smoothstep(0.42, 0.92, effSandblast);
float heavyOil       = smoothstep(0.42, 0.92, effOilRust);

// 2B-1. Ground-contact baseboard splash (Z = 0..1.45m) + subtle eave/underside soot + refined ambient grime
float splashMaxH = lerp(0.95, 1.48, heavyDirt);
float splashBand = (1.0 - smoothstep(0.04, splashMaxH, groundH + (driftNoise - 0.5) * 0.42)) * vertWall;
float splashGrime = saturate(splashBand * lerp(0.45, 0.92, driftNoise) * effDirtGrime * lerp(0.48, 0.68, heavyDirt));
// Subtle underside / eave shadow soot (strictly dialed back on walls & suppressed on upper roofs)
float eaveSootBand = smoothstep(2.35, 3.30, groundH + (driftNoise - 0.5) * 0.35) * (vertWall * 0.34 + smoothstep(0.65, 0.92, -nLS.z) * 0.82);
float eaveSoot = saturate(eaveSootBand * smoothstep(0.42, 0.76, driftNoise) * heavyDirt * 0.34) * nonRoofW;
// Tasteful ambient patina & scorch breakup (~60% dialed back on walls/catwalks, ~82% suppressed on upper rooftops)
float ambientGrime = smoothstep(0.38, 0.72, driftNoise) * effDirtGrime * lerp(0.16, 0.36, heavyDirt) * nonRoofW;
float scorchMask = smoothstep(0.54, 0.74, macroVar * 0.55 + driftNoise * 0.45) * extremeDirt * 0.28 * nonRoofW;
float totalDirt = saturate(splashGrime + eaveSoot + ambientGrime * (0.45 + 0.55 * (1.0 - aoTex)) + scorchMask);
float dirtBlend = saturate(totalDirt * lerp(0.40, 0.54, extremeDirt));
dirtBlend = lerp(dirtBlend, min(dirtBlend, 0.18), upperRoofMask);
baseCol = lerp(baseCol, GrimeColor.rgb * lerp(0.68, 1.12, fineNoise), dirtBlend);
baseRough = lerp(baseRough, 0.92, saturate(totalDirt * 0.55));
baseMetal = lerp(baseMetal, 0.04, saturate(totalDirt * 0.48));
baseAO = clamp(baseAO * lerp(1.0, 0.68, totalDirt), 0.18, 1.0);

float sandDriftMaxH = lerp(0.75, 1.35, heavySand);
float sandDriftBase = saturate((1.0 - smoothstep(0.04, sandDriftMaxH, groundH + (driftNoise - 0.5) * 0.42)) * vertWall * effSandblast * lerp(0.45, 0.66, heavySand));
baseCol = lerp(baseCol, DustColor.rgb * 0.56 * lerp(0.86, 1.12, fineNoise), saturate(sandDriftBase * 0.54));
baseRough = lerp(baseRough, 0.94, sandDriftBase * 0.62);
baseMetal = lerp(baseMetal, 0.0, sandDriftBase * 0.60);

// 2B-2. Subtle vertical rain / oil / rust runoff streaks down walls, pipes & eaves (never mottled camo)
float3 streakCoord = float3(noiseP.x * 2.15, noiseP.y * 2.15, noiseP.z * 0.15) + float3(effSeed * 9.1, effSeed * 5.7, macroVar * 0.55);
float streakMacro = SG.Fbm3D(streakCoord);
float streakFine = SG.Noise3D(float3(noiseP.x * 6.8, noiseP.y * 6.8, noiseP.z * 0.38) + float3(effSeed * 3.7, 1.3, 0.0));
float streakVal = streakMacro * 0.72 + streakFine * 0.28;
float streakMask = smoothstep(lerp(0.56, 0.48, heavyOil), lerp(0.78, 0.68, heavyOil), streakVal) * vertWall * saturate(effOilRust * 0.65 + effDirtGrime * 0.15) * nonRoofW;
float rustWeight = saturate(baseMetal * 0.55 + 0.24 * streakFine + 0.12 * heavyOil);
float3 oilCol = float3(0.018, 0.020, 0.024);
float3 dripCol = lerp(oilCol, RustColor.rgb * lerp(0.78, 1.18, fineNoise), rustWeight);
baseCol = lerp(baseCol, dripCol, saturate(streakMask * lerp(0.36, 0.50, heavyOil)));
baseRough = lerp(baseRough, lerp(0.38, 0.88, rustWeight), saturate(streakMask * 0.50));
baseMetal = lerp(baseMetal, 0.06, saturate(streakMask * 0.44));
baseAO = clamp(baseAO * lerp(1.0, 0.74, streakMask), 0.18, 1.0);

// 2B-3. Refined peeling paint & sandblasted plaster reveal (tasteful substrate wear; 80%+ suppressed on upper roofs)
float erodeMacro = SG.Fbm3D(noiseP * 0.48 + float3(3.1 + effSeed * 4.3, 7.4, 1.9));
float erodeMicro = SG.Fbm3D(noiseP * 2.85 + float3(erodeMacro * 1.35, -erodeMacro * 0.95, 0.5));
float erodeField = erodeMacro * 0.56 + erodeMicro * 0.44;
float erodeMask = smoothstep(lerp(0.54, 0.46, heavySand), lerp(0.76, 0.66, heavySand), erodeField) * effSandblast * nonRoofW;
float peelMask = smoothstep(0.54, 0.64, erodeField) * saturate(heavySand * 0.55 + heavyDirt * 0.28) * nonRoofW;
float revealMask = saturate(max(erodeMask, peelMask * 0.65));
float3 revealCol = lerp(SubstrateColor.rgb, RustColor.rgb, saturate(baseMetal * 0.46 + heavyOil * 0.14));
float revealBlend = saturate(revealMask * lerp(0.34, 0.46, heavySand));
revealBlend = lerp(revealBlend, min(revealBlend, 0.12), upperRoofMask);
baseCol = lerp(baseCol, revealCol * lerp(0.78, 1.16, erodeMicro), revealBlend);
float bleachMask = smoothstep(0.54, 0.78, erodeMacro) * effSandblast * 0.20 * nonRoofW;
baseCol = lerp(baseCol, DustColor.rgb * 0.58, bleachMask);
baseRough = lerp(baseRough, 0.94, saturate(revealMask * 0.58));
baseMetal = lerp(baseMetal, 0.05, saturate(revealMask * 0.52));
baseNor = normalize(baseNor + float3((erodeMicro - 0.5) * 0.36, (fineNoise - 0.5) * 0.36, 0.0) * revealMask);

// 2B-4. 100% Pure Shader-Level Rain Puddles: Seamless Actor-Relative Organic Pools + Tight Capillary Wet Rim + Flat-Normal Mirror Core!
// Using ActorRelCm (LWC-safe WP - ActorPositionWS) makes puddles flow organically across 16m street/plaza tile seams with ZERO straight-line cutoffs,
// restored rich alley/street pool coverage (lerp 0.78 -> 0.50 @ freq 0.38), and upper-roof suppression so puddles pool strictly on streets, alleys & plazas!
float3 puddleP = ActorRelCm * 0.01;
float wetEnable = saturate(effWetPuddle * 2.5) * (1.0 - upperRoofMask);
float puddleThresh = lerp(0.78, 0.50, saturate(effWetPuddle));
float2 puddleWarp = float2(
    SG.Noise3D(float3(puddleP.x * 0.24 + 4.1, puddleP.y * 0.24 - 2.7, puddleP.z * 0.14 + 1.3)) - 0.5,
    SG.Noise3D(float3(puddleP.x * 0.24 - 6.3, puddleP.y * 0.24 + 5.9, puddleP.z * 0.14 + 2.7)) - 0.5
) * 1.45;
float puddleFbm = SG.Fbm3D(float3((puddleP.x + puddleWarp.x) * 0.38, (puddleP.y + puddleWarp.y) * 0.38, puddleP.z * 0.14 + 0.35));
float puddleHalo = topFaceStrictW * smoothstep(puddleThresh - 0.065, puddleThresh + 0.008, puddleFbm) * wetEnable;
float puddleCore = topFaceStrictW * smoothstep(puddleThresh, puddleThresh + 0.035, puddleFbm) * wetEnable;
baseCol *= lerp(1.0, 0.58, puddleHalo * (1.0 - baseMetal * 0.45));
baseCol *= lerp(1.0, 0.56, puddleCore * (1.0 - baseMetal * 0.55));
float wetBaseRough = lerp(baseRough, 0.24, puddleHalo * 0.88);
baseRough = lerp(wetBaseRough, 0.016, puddleCore * 0.995);
baseNor = normalize(lerp(baseNor, float3(0.0, 0.0, 1.0), puddleCore * 0.98));

// 2B-5. Floor scuff, foot-traffic wear & interior corner dust (suppressed on flat upper rooftops & inside standing water!)
float scuffFbm = SG.Fbm3D(noiseP * 0.92 + float3(fineNoise * 0.35, -fineNoise * 0.25, effSeed * 6.7));
float floorScuffMask = topFaceSoftW * smoothstep(0.36, 0.68, scuffFbm) * effFloorScuff * nonRoofW;
float baseboardScuff = (1.0 - smoothstep(0.02, lerp(0.45, 0.85, heavyDirt), groundH)) * vertWall * effFloorScuff * 0.42;
float totalScuff = saturate(floorScuffMask * lerp(0.48, 0.65, heavyDirt) + baseboardScuff);
float3 scuffTint = lerp(GrimeColor.rgb * 1.35, DustColor.rgb * 0.50, effSandblast);
float scuffBlend = saturate(totalScuff * lerp(0.36, 0.52, heavyDirt));
scuffBlend = lerp(scuffBlend, min(scuffBlend, 0.14), upperRoofMask) * (1.0 - puddleCore);
baseCol = lerp(baseCol, scuffTint, scuffBlend);
baseRough = lerp(baseRough, lerp(0.82, 0.95, fineNoise), saturate(totalScuff * 0.62) * (1.0 - puddleCore));
baseAO = clamp(baseAO * lerp(1.0, 0.72, totalScuff * (1.0 - puddleCore)), 0.18, 1.0);

// ---------------------------------------------------------------------------
// LAYER 3: Climate Top-Slope Accumulation (STRICT Upward-Facing nLS.z > 0.78!)
// ---------------------------------------------------------------------------
// nLS.z is ALWAYS true planet-up for every building on any spherical planet (0 on vertical walls!)
float upDot = nLS.z;
float topFaceStrict = smoothstep(0.78, 0.90, upDot);
float topFaceSoft = smoothstep(0.72, 0.88, upDot + (driftNoise - 0.5) * 0.12);

// 3a. Temperate Moss & Rain Wetness — STRICTLY horizontal upward-facing roofs/ledges ONLY (suppressed inside standing puddles!)
float mossWeight = saturate(MossAmount) * clamp(1.15 - 0.85 * wealthClamped, 0.05, 0.85);
float mossShed = lerp(1.0, 0.16, smoothstep(0.72, 0.92, wealthClamped));
float mossPatch = smoothstep(0.34, 0.74, driftNoise);
float mossMask = topFaceStrict * mossPatch * mossWeight * mossShed * 0.72 * (1.0 - puddleCore);
float wetAmt = saturate(Wetness);
float dampMask = saturate(wetAmt * topFaceStrict * 0.65 + mossMask * 0.45);
baseCol *= lerp(1.0, 0.76, dampMask * (1.0 - baseMetal * 0.5) * (1.0 - puddleCore));
baseRough = lerp(baseRough, 0.46, dampMask * 0.45 * (1.0 - puddleCore));
float3 mossCol = lerp(float3(0.038, 0.072, 0.025), float3(0.085, 0.125, 0.042), fineNoise);
baseCol = lerp(baseCol, mossCol, mossMask);
baseRough = lerp(baseRough, 0.78, mossMask);
baseMetal = lerp(baseMetal, 0.0, mossMask);

// 3b. Arid Desert Sand / Volcanic Basalt Ash (upward ledges & crevices; suppressed inside standing mirror puddles!)
float dustAmt = saturate(DustAmount);
float dustMask = saturate(topFaceSoft * smoothstep(0.25, 0.75, driftNoise) * dustAmt * 0.75) * (1.0 - puddleCore);
float3 dustCol = DustColor.rgb * 0.48 * lerp(0.86, 1.14, driftNoise);
baseCol = lerp(baseCol, dustCol, dustMask * 0.78);
baseRough = lerp(baseRough, 0.90, dustMask);
baseMetal = lerp(baseMetal, 0.0, dustMask);

// 3c. Arctic Snow & Frost Accumulation (upward-facing roofs & ledges; suppressed inside standing puddles!)
float snowAmt = saturate(SnowAmount);
float snowMask = saturate(topFaceStrict * smoothstep(0.22, 0.72, driftNoise) * snowAmt * 1.15) * (1.0 - puddleCore);
float3 snowCol = lerp(float3(0.46, 0.52, 0.58), float3(0.58, 0.62, 0.66), fineNoise);
baseCol = lerp(baseCol, snowCol, snowMask);
baseRough = lerp(baseRough, lerp(0.58, 0.72, fineNoise), snowMask);
baseMetal = lerp(baseMetal, 0.0, snowMask);
baseNor = normalize(lerp(baseNor, float3(0.0, 0.0, 1.0), snowMask * 0.78));

// Subtle pixel-shader relief AO accent (DisplacementStrength kept wired for MI parity;
// MP_WORLD_POSITION_OFFSET is unbound so PixelDepth CamDistCm stays 100% PS-safe & Nanite skips WPO!)
baseAO = clamp(baseAO * lerp(1.0, lerp(0.88, 1.06, dispTex), saturate(DisplacementStrength)), 0.16, 1.0);

Metallic = saturate(baseMetal);
Roughness = saturate(baseRough);
Normal = baseNor;
AO = baseAO;
return baseCol;
"""


# ---------------------------------------------------------------------------
# Lightweight SM5 / Mac Metal Fallback Branch (<= 3 Textures / <= 8 Samplers)
# Routed via MaterialQualitySwitch for Low / Medium quality tiers
# ---------------------------------------------------------------------------

TIERED_MASTER_SM5_HLSL = r"""
struct FSGLite
{
    float Hash31(float3 p)
    {
        p = frac(p * 0.1031);
        p += dot(p, p.yzx + 33.33);
        return frac((p.x + p.y) * p.z);
    }
    float Noise3D(float3 p)
    {
        float3 i = floor(p);
        float3 f = frac(p);
        f = f * f * (3.0 - 2.0 * f);
        float n000 = Hash31(i + float3(0,0,0));
        float n100 = Hash31(i + float3(1,0,0));
        float n010 = Hash31(i + float3(0,1,0));
        float n110 = Hash31(i + float3(1,1,0));
        float n001 = Hash31(i + float3(0,0,1));
        float n101 = Hash31(i + float3(1,0,1));
        float n011 = Hash31(i + float3(0,1,1));
        float n111 = Hash31(i + float3(1,1,1));
        float nx00 = lerp(n000, n100, f.x);
        float nx10 = lerp(n010, n110, f.x);
        float nx01 = lerp(n001, n101, f.x);
        float nx11 = lerp(n011, n111, f.x);
        return lerp(lerp(nx00, nx10, f.y), lerp(nx01, nx11, f.y), f.z);
    }
    float3 UnpackNor(float4 s, float str)
    {
        float2 xy = (s.rg * 2.0 - 1.0) * str;
        return normalize(float3(xy.x, xy.y, sqrt(saturate(1.0 - dot(xy, xy)))));
    }
};

FSGLite SG;

// Local-space physical meters & normal: restores per-axis ActorScale3D / HISM instance scale so
// non-unit-scaled static meshes never stretch triplanar tiling while keeping planetary LWC precision!
float3 objScale = max(float3(length(AxisXWS), length(AxisYWS), length(AxisZWS)), float3(1e-4, 1e-4, 1e-4));
float3 lpMeters = (LP * objScale) * 0.01;
float3 nLS = normalize(LNorm * objScale + float3(0.0, 0.0, 1e-5));
bool cpdActiveL = (CPD_WeatherSeed > 0.0005) || (CPD_DirtGrime > 0.0005) || (CPD_SandblastWear > 0.0005)
                || (CPD_OilRustStreaks > 0.0005) || (CPD_WetPuddleSheen > 0.0005) || (CPD_FloorScuffDust > 0.0005);
float effDirtGrime  = (CID_DirtGrime      >= 0.0) ? saturate(CID_DirtGrime)      : ((cpdActiveL && CPD_DirtGrime      >= 0.0) ? saturate(CPD_DirtGrime)      : saturate(DirtGrime));
float effSandblast  = (CID_SandblastWear  >= 0.0) ? saturate(CID_SandblastWear)  : ((cpdActiveL && CPD_SandblastWear  >= 0.0) ? saturate(CPD_SandblastWear)  : saturate(SandblastWear));
float effOilRust    = (CID_OilRustStreaks >= 0.0) ? saturate(CID_OilRustStreaks) : ((cpdActiveL && CPD_OilRustStreaks >= 0.0) ? saturate(CPD_OilRustStreaks) : saturate(OilRustStreaks));
float effWetPuddle  = (CID_WetPuddleSheen >= 0.0) ? saturate(CID_WetPuddleSheen) : ((cpdActiveL && CPD_WetPuddleSheen >= 0.0) ? saturate(CPD_WetPuddleSheen) : saturate(WetPuddleSheen));
float effFloorScuff = (CID_FloorScuffDust >= 0.0) ? saturate(CID_FloorScuffDust) : ((cpdActiveL && CPD_FloorScuffDust >= 0.0) ? saturate(CPD_FloorScuffDust) : saturate(FloorScuffDust));
float effSeed       = (CID_WeatherSeed    >= 0.0) ? frac(CID_WeatherSeed)        : ((cpdActiveL && CPD_WeatherSeed    >= 0.0) ? frac(CPD_WeatherSeed)        : InstRand);
float3 instOff = float3(effSeed * 13.7, effSeed * 7.3, effSeed * 3.1);
float tileScale = UVScale / max(PhysicalSizeM, 0.05);

// Dominant-axis single-plane local projection (1 sample per texture -> 3 total texture samplers!)
float3 an = abs(nLS);
float2 projUV = (an.z >= an.x && an.z >= an.y)
    ? ((lpMeters.xy + instOff.xy) * tileScale)
    : ((an.x >= an.y) ? ((lpMeters.yz + instOff.yz) * tileScale) : ((lpMeters.xz + instOff.xz) * tileScale));
float2 sampleUV = (UseTriplanar > 0.5) ? projUV : (UV * UVScale);
float2 dUV_dx = ddx(sampleUV);
float2 dUV_dy = ddy(sampleUV);

float3 colTex   = Texture2DSample(TCol, TColSampler, sampleUV).rgb;
float  roughTex = Texture2DSample(TRough, TRoughSampler, sampleUV).r;
float3 baseNor  = SG.UnpackNor(Texture2DSample(TNor, TNorSampler, sampleUV), NormalStrength * 0.65);

// Lightweight calm eye-level micro-detail breakup (0 extra samplers -> strictly <= 8 samplers total on Metal SM5!)
float microFade = (1.0 - smoothstep(4.0, 14.0, max(CamDistCm, 0.0) * 0.01)) * 0.65;
if (microFade > 0.01)
{
    float microMult = 3.6;
    float2 microUV = sampleUV * microMult + float2(0.37, 0.71);
    float3 norMicro = SG.UnpackNor(Texture2DSampleGrad(TNor, TNorSampler, microUV, dUV_dx * microMult, dUV_dy * microMult), NormalStrength * 0.65);
    float roughMicro = Texture2DSampleGrad(TRough, TRoughSampler, microUV, dUV_dx * microMult, dUV_dy * microMult).r;
    baseNor = normalize(float3(baseNor.xy + norMicro.xy * (0.14 * microFade), baseNor.z));
    roughTex = saturate(roughTex + (roughMicro - 0.5) * (0.14 * microFade));
}

float3 noiseP = lpMeters + instOff;
float macroVar   = SG.Noise3D(noiseP * 0.16);
float driftNoise = SG.Noise3D(noiseP * 0.65 + float3(macroVar * 1.2, -macroVar, 0.5));

float wealthClamped = saturate(Wealth);
float wearClamped   = saturate(Wear);
float varAmp = 0.06 + (1.0 - wealthClamped) * 0.10;
float macroMult = lerp(1.0 - varAmp, 1.0 + varAmp * 0.45, macroVar);

// Guard against UE5 default white (1,1,1) VertexColor on meshes without baked Wear vertex colors
float hasBakedVCol = 1.0 - step(0.95, min(WearVCol.r, min(WearVCol.g, WearVCol.b)));
float vEdge = saturate(WearVCol.r) * hasBakedVCol;
float vCavity = saturate(WearVCol.g) * hasBakedVCol;

float  baseMetal = (MetallicOverride >= 0.0) ? saturate(MetallicOverride) : 0.0;
float  baseRough = clamp(roughTex + RoughBias + (0.5 - wealthClamped) * 0.14, RoughMin, RoughMax);
float  baseAO    = clamp(1.0 - vCavity * 0.40, 0.28, 1.0);

// Cycles-matched albedo calibration so tones stay rich, never crushed dark or blown out white!
float3 rawCol = colTex * PrimaryTint.rgb * macroMult * (0.96 + 0.08 * InstRand);
float calScale = lerp(max(AlbedoCalibration, 0.10), lerp(max(AlbedoCalibration, 0.10), 0.92, 0.55), step(0.45, baseMetal));
float3 baseCol = rawCol * calScale;

// Wealth grime & convex edge wear from VertexColor
float grimeIntensity = saturate((1.0 - wealthClamped) * 0.55 + wearClamped * 0.30);
float cavity = saturate(vCavity * 0.65);
float grimeMask = saturate(cavity * lerp(0.40, 1.05, driftNoise) * grimeIntensity);
baseCol   = lerp(baseCol, float3(0.028, 0.024, 0.020), grimeMask * 0.70);
baseRough = lerp(baseRough, 0.92, grimeMask);
baseMetal = lerp(baseMetal, 0.04, grimeMask);

float edgeMask = saturate(vEdge * lerp(0.4, 1.1, driftNoise) * saturate(wearClamped * 0.65 + (1.0 - wealthClamped) * 0.30));
baseCol   = lerp(baseCol, lerp(saturate(baseCol * 1.25 + 0.03), float3(0.34, 0.36, 0.39), step(0.25, baseMetal)), edgeMask * 0.52);
baseRough = lerp(baseRough, lerp(0.86, 0.36, step(0.25, baseMetal)), edgeMask * 0.60);

// Lightweight 4-Tier 5-vector procedural weathering for Metal SM5 (0 extra samplers -> strictly 3 total!)
// Balanced exterior building/catwalk/roof patina (80% upper rooftop grime/rust suppression) + crisp mirror puddles!
float vertWallL      = 1.0 - smoothstep(0.45, 0.78, abs(nLS.z));
float groundHL       = max(lpMeters.z, 0.0);
float upperRoofMaskL = smoothstep(0.75, 0.88, nLS.z) * smoothstep(2.6, 3.4, groundHL);
float nonRoofWL      = 1.0 - upperRoofMaskL * 0.82;
float heavyDirtL     = smoothstep(0.42, 0.90, effDirtGrime);
float heavySandL     = smoothstep(0.42, 0.92, effSandblast);
float splashMaxHL    = lerp(0.95, 1.48, heavyDirtL);
float splashL        = saturate((1.0 - smoothstep(0.04, splashMaxHL, groundHL + (driftNoise - 0.5) * 0.42)) * vertWallL * effDirtGrime * lerp(0.48, 0.68, heavyDirtL));
float eaveSootL      = saturate(smoothstep(2.35, 3.30, groundHL) * (vertWallL * 0.34 + smoothstep(0.65, 0.92, -nLS.z) * 0.82) * heavyDirtL * 0.34) * nonRoofWL;
float streakL        = smoothstep(0.50, 0.74, SG.Noise3D(float3(noiseP.x * 2.15, noiseP.y * 2.15, noiseP.z * 0.16))) * vertWallL * saturate(effOilRust * 0.65 + effDirtGrime * 0.15) * nonRoofWL;
float erodeL         = SG.Noise3D(noiseP * 1.15 + float3(3.1, 7.4, 1.9));
float sandL          = saturate(max(smoothstep(0.50, 0.72, erodeL) * effSandblast, smoothstep(0.54, 0.64, erodeL) * saturate(heavySandL * 0.55 + heavyDirtL * 0.28))) * nonRoofWL;
float topFaceL       = smoothstep(0.78, 0.90, nLS.z);
// Pure shader-level decoupled coverage + seamless actor-relative organic pooling + flat-normal mirror puddle core on SM5!
float3 puddlePL      = ActorRelCm * 0.01;
float wetEnableL     = saturate(effWetPuddle * 2.5) * (1.0 - upperRoofMaskL);
float puddleThreshL  = lerp(0.78, 0.50, saturate(effWetPuddle));
float puddleNL       = SG.Noise3D(float3(puddlePL.x * 0.38, puddlePL.y * 0.38, puddlePL.z * 0.14 + 0.35)) * 0.68
                     + SG.Noise3D(float3(puddlePL.x * 0.85 + 7.1, puddlePL.y * 0.85 - 4.3, puddlePL.z * 0.14 + 1.2)) * 0.32;
float puddleHaloL    = topFaceL * smoothstep(puddleThreshL - 0.065, puddleThreshL + 0.008, puddleNL) * wetEnableL;
float puddleCoreL    = topFaceL * smoothstep(puddleThreshL, puddleThreshL + 0.035, puddleNL) * wetEnableL;
float scuffL         = topFaceL * smoothstep(0.36, 0.68, driftNoise) * effFloorScuff * nonRoofWL;

float dirtBlendL     = saturate((splashL + eaveSootL + effDirtGrime * lerp(0.16, 0.36, heavyDirtL) * driftNoise * nonRoofWL) * 0.48);
dirtBlendL           = lerp(dirtBlendL, min(dirtBlendL, 0.18), upperRoofMaskL);
float revealBlendL   = lerp(sandL * 0.42, min(sandL * 0.42, 0.12), upperRoofMaskL);
float scuffBlendL    = lerp(scuffL * 0.42, min(scuffL * 0.42, 0.14), upperRoofMaskL) * (1.0 - puddleCoreL);

baseCol   = lerp(baseCol, GrimeColor.rgb, dirtBlendL);
baseCol   = lerp(baseCol, lerp(float3(0.018, 0.020, 0.024), RustColor.rgb, saturate(baseMetal * 0.55 + 0.18)), streakL * 0.44);
baseCol   = lerp(baseCol, lerp(SubstrateColor.rgb, RustColor.rgb, saturate(baseMetal * 0.48)), revealBlendL);
baseCol   = lerp(baseCol, lerp(GrimeColor.rgb * 1.35, DustColor.rgb * 0.50, effSandblast), scuffBlendL);
baseCol  *= lerp(1.0, 0.58, puddleHaloL * (1.0 - baseMetal * 0.45));
baseCol  *= lerp(1.0, 0.56, puddleCoreL * (1.0 - baseMetal * 0.55));
baseRough = lerp(baseRough, 0.94, saturate(splashL + sandL + scuffL) * 0.56 * (1.0 - puddleCoreL));
float wetBaseRoughL = lerp(baseRough, 0.24, puddleHaloL * 0.88);
baseRough = lerp(wetBaseRoughL, 0.016, puddleCoreL * 0.995);
baseMetal = lerp(baseMetal, 0.05, saturate(splashL + streakL + sandL) * 0.48);
baseNor   = normalize(lerp(baseNor, float3(0.0, 0.0, 1.0), puddleCoreL * 0.98));

// Climate accumulation — STRICT upward-facing horizontal surfaces (nLS.z > 0.78) ONLY (suppressed inside standing puddles!)
float upDot = nLS.z;
float topFaceStrict = smoothstep(0.78, 0.90, upDot);
float topFaceSoft   = smoothstep(0.72, 0.88, upDot + (driftNoise - 0.5) * 0.12);

float mossWeight = saturate(MossAmount) * clamp(1.15 - 0.85 * wealthClamped, 0.05, 0.85);
float mossShed   = lerp(1.0, 0.16, smoothstep(0.72, 0.92, wealthClamped));
float mossMask   = topFaceStrict * smoothstep(0.34, 0.74, driftNoise) * mossWeight * mossShed * 0.72 * (1.0 - puddleCoreL);
baseCol   = lerp(baseCol, float3(0.052, 0.095, 0.032), mossMask);
baseRough = lerp(baseRough, 0.78, mossMask);
baseMetal = lerp(baseMetal, 0.0, mossMask);

float dustAmt  = saturate(DustAmount);
float dustMask = saturate(topFaceSoft * smoothstep(0.25, 0.75, driftNoise) * dustAmt * 0.75) * (1.0 - puddleCoreL);
baseCol   = lerp(baseCol, DustColor.rgb * 0.48, dustMask * 0.78);
baseRough = lerp(baseRough, 0.90, dustMask);
baseMetal = lerp(baseMetal, 0.0, dustMask);

float snowAmt  = saturate(SnowAmount);
float snowMask = saturate(topFaceStrict * smoothstep(0.22, 0.72, driftNoise) * snowAmt * 1.15) * (1.0 - puddleCoreL);
baseCol   = lerp(baseCol, float3(0.52, 0.56, 0.62), snowMask);
baseRough = lerp(baseRough, 0.65, snowMask);
baseMetal = lerp(baseMetal, 0.0, snowMask);

Metallic  = saturate(baseMetal);
Roughness = saturate(baseRough);
Normal    = baseNor;
AO        = baseAO;
return baseCol;
"""


# ---------------------------------------------------------------------------
# Sci-Fi UI Display Atlas Master HLSL (4x4 Tile Selection + OLED Scanlines)
# ---------------------------------------------------------------------------

UI_SCREEN_HLSL = r"""
float cols = max(floor(GridCols + 0.5), 1.0);
float rows = max(floor(GridRows + 0.5), 1.0);
float tx = floor(clamp(TileX, 0.0, cols - 1.0) + 0.01);
float ty = floor(clamp(TileY, 0.0, rows - 1.0) + 0.01);

float2 localUV = frac(UV);
float2 tileUV = (localUV + float2(tx, ty)) / float2(cols, rows);
float4 texel = Texture2DSample(TScreen, TScreenSampler, tileUV);

// Subtle aerospace OLED scanlines + micro bezel vignette
float scanWave = 0.5 + 0.5 * sin(localUV.y * max(ScanlineDensity, 16.0) * 6.2831853);
float scanMult = lerp(1.0, 0.72 + 0.28 * scanWave, saturate(ScanlineIntensity));
float2 vigD = localUV * 2.0 - 1.0;
float vig = saturate(1.0 - 0.16 * dot(vigD, vigD));

float3 litCol = texel.rgb * Tint.rgb * scanMult * vig;
EmissiveOut = litCol * max(EmissiveBoost, 0.0);
return litCol * 0.16;
"""


# ---------------------------------------------------------------------------
# Unreal Asset & Material Graph Helpers
# ---------------------------------------------------------------------------

def _require_unreal():
    if unreal is None:
        raise RuntimeError("This function must be executed inside Unreal Editor Python.")


def _assets():
    return unreal.EditorAssetLibrary


def _tools():
    return unreal.AssetToolsHelpers.get_asset_tools()


def _edit():
    return unreal.MaterialEditingLibrary


def _expr(material, cls, x: int, y: int):
    return _edit().create_material_expression(material, cls, x, y)


def _connect(src, src_pin: str, dst, dst_pin: str):
    _edit().connect_material_expressions(src, src_pin, dst, dst_pin)


def _connect_prop(src, src_pin: str, material, prop):
    _edit().connect_material_property(src, src_pin, prop)


def _scalar_param(material, name: str, default: float, x: int, y: int):
    node = _expr(material, unreal.MaterialExpressionScalarParameter, x, y)
    node.set_editor_property("parameter_name", name)
    node.set_editor_property("default_value", float(default))
    return node


def _vector_param(material, name: str, rgba: tuple[float, float, float, float], x: int, y: int):
    node = _expr(material, unreal.MaterialExpressionVectorParameter, x, y)
    node.set_editor_property("parameter_name", name)
    node.set_editor_property("default_value", unreal.LinearColor(*rgba))
    return node


def _tex_obj_param(material, name: str, tex, sampler_type, x: int, y: int):
    node = _expr(material, unreal.MaterialExpressionTextureObjectParameter, x, y)
    node.set_editor_property("parameter_name", name)
    if tex is not None:
        node.set_editor_property("texture", tex)
    node.set_editor_property("sampler_type", sampler_type)
    return node


def _custom_node(material, code: str, output_type, sources, x: int, y: int, extra_outputs=()):
    node = _expr(material, unreal.MaterialExpressionCustom, x, y)
    inputs = []
    for name, _, _ in sources:
        entry = unreal.CustomInput()
        entry.set_editor_property("input_name", name)
        inputs.append(entry)
    node.set_editor_property("inputs", inputs)
    outputs = []
    for name, kind in extra_outputs:
        entry = unreal.CustomOutput()
        entry.set_editor_property("output_name", name)
        entry.set_editor_property("output_type", kind)
        outputs.append(entry)
    if outputs:
        node.set_editor_property("additional_outputs", outputs)
    node.set_editor_property("output_type", output_type)
    node.set_editor_property("code", code)
    for name, src, pin in sources:
        _connect(src, pin, node, name)
    return node


def _material_asset(folder: str, name: str, fresh: bool = True):
    path = f"{folder}/{name}"
    if fresh and _assets().does_asset_exist(path):
        _assets().delete_asset(path)
        unreal.SystemLibrary.collect_garbage()
    if _assets().does_asset_exist(path):
        mat = _assets().load_asset(path)
        _edit().delete_all_material_expressions(mat)
    else:
        mat = _tools().create_asset(name, folder, unreal.Material, unreal.MaterialFactoryNew())
    if mat is None:
        raise RuntimeError(f"Could not create material {path}")
    return mat, path


def _finish_material(material, path: str):
    _edit().recompile_material(material)
    if not _assets().save_asset(path, only_if_is_dirty=False):
        raise RuntimeError(f"Could not save material {path}")
    return material


def _pascal(snake: str) -> str:
    return "".join(part.capitalize() for part in snake.split("_") if part)


def load_manifest() -> dict[str, Any]:
    if not MANIFEST_PATH.exists():
        raise FileNotFoundError(
            f"Missing {MANIFEST_PATH}. Run `python3 Tools/assets/fetch_pbr_library.py` first."
        )
    return json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))


def load_material_spec(path: Path = MATERIAL_SPEC_PATH) -> dict[str, Any]:
    """Loads the canonical single-source Cycles-to-UE material calibration table (`Content/Data/material_spec.json`)."""
    if not path.exists():
        raise FileNotFoundError(f"Missing canonical material spec: {path}")
    return json.loads(path.read_text(encoding="utf-8"))


def _write_png_rgb(path: Path, width: int, height: int, rgb_bytes: bytes) -> None:
    """Minimal zero-dependency RGB PNG writer compatible with UE 5.8's embedded Python."""
    def _chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    raw = bytearray()
    stride = width * 3
    for y in range(height):
        raw.append(0)
        raw.extend(rgb_bytes[y * stride : (y + 1) * stride])
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    png = b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", ihdr) + _chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + _chunk(b"IEND", b"")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(png)


def _lin_to_srgb_u8(c: float) -> int:
    v = max(0.0, min(1.0, c))
    s = 12.92 * v if v <= 0.0031308 else 1.055 * (v ** (1.0 / 2.4)) - 0.055
    return int(round(max(0.0, min(1.0, s)) * 255.0))


def generate_kilim_rug_png(out_path: Path, size: int = 512) -> Path:
    """Synthesizes a seamless geometric diamond-medallion woven desert Kilim rug matching
    Cycles `make_woven_kilim_mat` (rich muted terracotta-crimson, rust, antique ochre, indigo)."""
    c_crimson = (0.28, 0.09, 0.06)
    c_rust = (0.34, 0.13, 0.07)
    c_ochre = (0.38, 0.24, 0.11)
    c_indigo = (0.09, 0.12, 0.17)
    c_charcoal = (0.07, 0.06, 0.05)

    buf = bytearray(size * size * 3)
    cells = 3.0
    idx = 0
    for py in range(size):
        v = py / float(size)
        for px in range(size):
            u = px / float(size)
            warp = 0.94 + 0.06 * math.sin(px * 1.8) * math.cos(py * 0.6)
            weft = 0.96 + 0.04 * math.sin(py * 2.2)
            fu = (u * cells) % 1.0 - 0.5
            fv = (v * cells) % 1.0 - 0.5
            d = abs(fu) + abs(fv)
            if d < 0.14:
                col = c_ochre
            elif d < 0.21:
                col = c_indigo
            elif d < 0.48:
                col = c_crimson
            elif d < 0.54:
                col = c_charcoal
            elif d < 0.72:
                col = c_rust
            elif d < 0.79:
                col = c_ochre
            else:
                col = c_crimson
            m = warp * weft
            buf[idx] = _lin_to_srgb_u8(col[0] * m)
            buf[idx + 1] = _lin_to_srgb_u8(col[1] * m)
            buf[idx + 2] = _lin_to_srgb_u8(col[2] * m)
            idx += 3
    _write_png_rgb(out_path, size, size, bytes(buf))
    return out_path


def generate_emerald_gold_rug_png(out_path: Path, size: int = 512) -> Path:
    """Synthesizes a seamless woven luxury emerald & antique-gold geometric medallion rug."""
    c_emerald = (0.07, 0.24, 0.20)
    c_forest = (0.05, 0.17, 0.14)
    c_gold = (0.58, 0.44, 0.18)
    c_ivory = (0.68, 0.63, 0.52)
    c_charcoal = (0.08, 0.10, 0.10)

    buf = bytearray(size * size * 3)
    cells = 4.0
    idx = 0
    for py in range(size):
        v = py / float(size)
        for px in range(size):
            u = px / float(size)
            warp = 0.95 + 0.05 * math.sin(px * 1.9) * math.cos(py * 0.7)
            weft = 0.96 + 0.04 * math.sin(py * 2.1)
            fu = (u * cells) % 1.0 - 0.5
            fv = (v * cells) % 1.0 - 0.5
            d = abs(fu) + abs(fv)
            if d < 0.16:
                col = c_gold
            elif d < 0.24:
                col = c_ivory
            elif d < 0.46:
                col = c_emerald
            elif d < 0.54:
                col = c_charcoal
            elif d < 0.72:
                col = c_forest
            elif d < 0.80:
                col = c_gold
            else:
                col = c_emerald
            m = warp * weft
            buf[idx] = _lin_to_srgb_u8(col[0] * m)
            buf[idx + 1] = _lin_to_srgb_u8(col[1] * m)
            buf[idx + 2] = _lin_to_srgb_u8(col[2] * m)
            idx += 3
    _write_png_rgb(out_path, size, size, bytes(buf))
    return out_path


# ---------------------------------------------------------------------------
# Texture Importer (Real Scanned CC0 PBR + RGBA Decals)
# ---------------------------------------------------------------------------

def _split_orm_channels(orm_path: Path, out_dir: Path) -> tuple[Path, Path, Path]:
    """Splits a packed RGB ORM PNG (R=AO, G=Roughness, B=Metallic) into 3 grayscale PNGs."""
    out_dir.mkdir(parents=True, exist_ok=True)
    stem = orm_path.stem
    ao_path = out_dir / f"{stem}_ao.png"
    rough_path = out_dir / f"{stem}_rough.png"
    metal_path = out_dir / f"{stem}_metal.png"
    src_mtime = orm_path.stat().st_mtime
    if all(p.exists() and p.stat().st_mtime >= src_mtime for p in (ao_path, rough_path, metal_path)):
        return ao_path, rough_path, metal_path

    # Fast path 1: Pillow in-process
    try:
        from PIL import Image  # type: ignore

        img = Image.open(orm_path).convert("RGB")
        r_ch, g_ch, b_ch = img.split()
        r_ch.save(ao_path, format="PNG")
        g_ch.save(rough_path, format="PNG")
        b_ch.save(metal_path, format="PNG")
        return ao_path, rough_path, metal_path
    except Exception:
        pass

    # Fast path 2: System python3 with Pillow (UE embedded Python may not bundle PIL)
    split_code = (
        "import sys; from PIL import Image; "
        "r,g,b = Image.open(sys.argv[1]).convert('RGB').split(); "
        "r.save(sys.argv[2]); g.save(sys.argv[3]); b.save(sys.argv[4])"
    )
    proc = subprocess.run(
        ["python3", "-c", split_code, str(orm_path), str(ao_path), str(rough_path), str(metal_path)],
        capture_output=True,
        text=True,
    )
    if proc.returncode == 0 and all(p.exists() for p in (ao_path, rough_path, metal_path)):
        return ao_path, rough_path, metal_path

    # Fallback: pure-Python PNG decoder (8-bit RGB, filter modes 0..4) + grayscale writer
    raw = orm_path.read_bytes()
    pos = 8
    idat = bytearray()
    w = h = 0
    while pos < len(raw):
        ln, ct = struct.unpack_from(">I4s", raw, pos)
        data = raw[pos + 8 : pos + 8 + ln]
        pos += 12 + ln
        if ct == b"IHDR":
            w, h, _bd, _ctype = struct.unpack(">IIBB", data[:10])
        elif ct == b"IDAT":
            idat.extend(data)
        elif ct == b"IEND":
            break
    dec = zlib.decompress(bytes(idat))
    bpp = 3
    row_bytes = w * bpp
    prev = bytearray(row_bytes)
    ch_rows = [bytearray(h * (w + 1)) for _ in range(3)]
    for y in range(h):
        off = y * (row_bytes + 1)
        flt = dec[off]
        cur = bytearray(dec[off + 1 : off + 1 + row_bytes])
        if flt == 1:
            for i in range(bpp, row_bytes):
                cur[i] = (cur[i] + cur[i - bpp]) & 0xFF
        elif flt == 2:
            for i in range(row_bytes):
                cur[i] = (cur[i] + prev[i]) & 0xFF
        elif flt == 3:
            for i in range(row_bytes):
                a = cur[i - bpp] if i >= bpp else 0
                cur[i] = (cur[i] + ((a + prev[i]) >> 1)) & 0xFF
        elif flt == 4:
            for i in range(row_bytes):
                a = cur[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                cur[i] = (cur[i] + pr) & 0xFF
        prev = cur
        dst_off = y * (w + 1)
        for ch in range(3):
            ch_rows[ch][dst_off] = 0
            ch_rows[ch][dst_off + 1 : dst_off + 1 + w] = cur[ch::3]

    def _write_gray_png(dst: Path, raw_rows: bytearray) -> None:
        def _chunk(kind: bytes, body: bytes) -> bytes:
            return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)

        ihdr = struct.pack(">IIBBBBB", w, h, 8, 0, 0, 0, 0)
        comp = zlib.compress(bytes(raw_rows), level=4)
        dst.write_bytes(b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", ihdr) + _chunk(b"IDAT", comp) + _chunk(b"IEND", b""))

    _write_gray_png(ao_path, ch_rows[0])
    _write_gray_png(rough_path, ch_rows[1])
    _write_gray_png(metal_path, ch_rows[2])
    return ao_path, rough_path, metal_path


def _apply_crisp_texture_props(tex, kind: str) -> None:
    """Enforces full-resolution non-streaming crisp settings on Custom-HLSL PBR Texture2D assets.

    UE5's texture streamer cannot trace UV tiling math inside MaterialExpressionCustom HLSL nodes
    (M_SpaceGame_TieredMaster, M_SpaceGame_PadSurface, M_SpaceGame_DecalMaster, etc.) and drops
    streamed TextureObjectParameter maps down to blurry 64-256 px mips. Setting never_stream=True
    guarantees full native 2K/4K Mip 0 sampling with hardware 16x anisotropic mip selection.
    """
    if kind == "normal":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
        tex.set_editor_property("srgb", False)
        # Poly Haven scans ship OpenGL normals (+Y up); UE5 expects DirectX (-Y up)
        tex.set_editor_property("flip_green_channel", True)
        tex.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    elif kind == "normal_dx":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_NORMALMAP)
        tex.set_editor_property("srgb", False)
        tex.set_editor_property("flip_green_channel", False)
        tex.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    elif kind == "linear":
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_GRAYSCALE)
        tex.set_editor_property("srgb", False)
        tex.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_FROM_TEXTURE_GROUP)
    else:
        tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_DEFAULT)
        tex.set_editor_property("srgb", True)
        tex.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_SHARPEN2)

    tex.set_editor_property("never_stream", True)
    tex.set_editor_property("virtual_texture_streaming", False)
    tex.set_editor_property("lod_bias", 0)
    tex.set_editor_property("max_texture_size", 0)
    tex.set_editor_property("filter", unreal.TextureFilter.TF_DEFAULT)


def import_texture(file_path: str | Path, folder: str, name: str, kind: str, force: bool = False):
    """Imports a texture into UE5 with proper compression, sRGB, crisp non-streaming flags & DX normal flip.

    kind:
      - 'color'     : TC_DEFAULT, sRGB=True, TMGS_SHARPEN2
      - 'normal'    : TC_NORMALMAP, sRGB=False, flip_green_channel=True (Poly Haven nor_gl -> UE DX)
      - 'normal_dx' : TC_NORMALMAP, sRGB=False, flip_green_channel=False (native DirectX/UE normal)
      - 'linear'    : TC_GRAYSCALE (or TC_MASKS), sRGB=False (rough, ao, metal, disp)
      - 'decal'     : TC_DEFAULT, sRGB=True, TMGS_SHARPEN2 (RGBA decal with crisp alpha)
    """
    _require_unreal()
    asset_path = f"{folder}/{name}"
    if not force and _assets().does_asset_exist(asset_path):
        existing = _assets().load_asset(asset_path)
        if existing is not None:
            # Preserve existing Texture2D GUID & warm DDC cache (never re-dirty on shader-only rebuilds)
            return existing

    fp = str(Path(file_path).resolve())
    if not os.path.exists(fp):
        raise FileNotFoundError(f"Missing texture file: {fp}")

    task = unreal.AssetImportTask()
    task.set_editor_property("filename", fp)
    task.set_editor_property("destination_path", folder)
    task.set_editor_property("destination_name", name)
    task.set_editor_property("automated", True)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("save", False)
    _tools().import_asset_tasks([task])

    tex = _assets().load_asset(asset_path)
    if tex is None:
        raise RuntimeError(f"UE5 texture import failed for {fp} -> {asset_path}")

    _apply_crisp_texture_props(tex, kind)
    _assets().save_asset(asset_path, only_if_is_dirty=False)
    return tex


def import_pbr_library(manifest: dict[str, Any] | None = None) -> dict[str, Any]:
    """Imports all 15 real scanned PBR texture sets, clean 2K aerospace panel textures, and decal/signage atlases."""
    _require_unreal()
    if manifest is None:
        manifest = load_manifest()

    imported_mats: dict[str, dict[str, Any]] = {}
    for mat_id in manifest.get("canonical_order", list(manifest["materials"].keys())):
        spec = manifest["materials"][mat_id]
        prefix = f"T_PBR_{_pascal(mat_id)}"
        maps = spec["maps"]
        entry: dict[str, Any] = {"spec": spec}

        entry["col"] = import_texture(PBR_LIB_DIR / maps["col"], TEX_FOLDER, f"{prefix}_Col", "color")
        entry["nor"] = import_texture(PBR_LIB_DIR / maps["nor_gl"], TEX_FOLDER, f"{prefix}_Nor", "normal")
        entry["rough"] = import_texture(PBR_LIB_DIR / maps["rough"], TEX_FOLDER, f"{prefix}_Rough", "linear")

        if "ao" in maps:
            entry["ao"] = import_texture(PBR_LIB_DIR / maps["ao"], TEX_FOLDER, f"{prefix}_AO", "linear")
        else:
            entry["ao"] = None

        if "disp" in maps:
            entry["disp"] = import_texture(PBR_LIB_DIR / maps["disp"], TEX_FOLDER, f"{prefix}_Disp", "linear")
        else:
            entry["disp"] = None

        if "metal" in maps:
            entry["metal"] = import_texture(PBR_LIB_DIR / maps["metal"], TEX_FOLDER, f"{prefix}_Metal", "linear")
        else:
            entry["metal"] = None

        imported_mats[mat_id] = entry

    # Clean 2K aerospace composite panel set (Wyvern V4.5 ship_hull_composite) — eliminates corrosion
    # blotches & Lumen stochastic grain on architectural titanium, dark slate & military armor!
    hull_col = SHIP_TEX_DIR / "ship_hull_composite_col.png"
    hull_nor = SHIP_TEX_DIR / "ship_hull_composite_nor.png"
    hull_orm = SHIP_TEX_DIR / "ship_hull_composite_orm.png"
    if hull_col.exists() and hull_nor.exists() and hull_orm.exists():
        unpack_dir = Path(tempfile.gettempdir()) / "sg_pbr_unpack"
        ao_png, rough_png, metal_png = _split_orm_channels(hull_orm, unpack_dir)
        ap_prefix = "T_PBR_AerospacePanel"
        ap_ao = import_texture(ao_png, TEX_FOLDER, f"{ap_prefix}_AO", "linear")
        imported_mats["aerospace_panel"] = {
            "spec": {
                "id": "aerospace_panel",
                "physical_size_m": 2.0,
                "bump_default": 0.30,
                "rough_clamp": [0.32, 0.48],
                "is_metal": True,
                "default_metallic": 0.80,
                "default_tint": [1.0, 1.0, 1.0],
            },
            "col": import_texture(hull_col, TEX_FOLDER, f"{ap_prefix}_Col", "color"),
            "nor": import_texture(hull_nor, TEX_FOLDER, f"{ap_prefix}_Nor", "normal_dx"),
            "rough": import_texture(rough_png, TEX_FOLDER, f"{ap_prefix}_Rough", "linear"),
            "ao": ap_ao,
            "metal": import_texture(metal_png, TEX_FOLDER, f"{ap_prefix}_Metal", "linear"),
            "disp": ap_ao,
        }
        unreal.log(f"[SpaceGame TieredMaterials] Imported clean 2K aerospace panel suite -> {TEX_FOLDER}/{ap_prefix}_*")
    else:
        unreal.log_warning(f"[SpaceGame TieredMaterials] Missing ship_hull_composite textures in {SHIP_TEX_DIR}")

    # Procedural woven rug color textures (Kilim & Emerald-Gold) generated & imported idempotently
    # so full `tiered_materials.build_all()` runs NEVER wipe out Blender-parity woven carpets!
    proc_dir = Path(tempfile.gettempdir()) / "sg_pbr_procedural"
    kilim_png = generate_kilim_rug_png(proc_dir / "T_PBR_KilimRug_Col.png", size=512)
    emerald_png = generate_emerald_gold_rug_png(proc_dir / "T_PBR_EmeraldGoldRug_Col.png", size=512)
    procedural_textures: dict[str, Any] = {
        "kilim_rug": import_texture(kilim_png, TEX_FOLDER, "T_PBR_KilimRug_Col", "color"),
        "emerald_gold_rug": import_texture(emerald_png, TEX_FOLDER, "T_PBR_EmeraldGoldRug_Col", "color"),
    }

    imported_decals: dict[str, Any] = {}
    for decal_id, dspec in manifest.get("decals", {}).items():
        dname = f"T_Decal_{_pascal(decal_id)}"
        imported_decals[decal_id] = import_texture(
            PBR_LIB_DIR / dspec["path"], DECAL_TEX_FOLDER, dname, "decal"
        )

    # Also auto-import SpaceGame's shared 2048x2048 UI Screen, Sci-Fi Signage & Urban Storefront Signage atlases
    for extra_id, rel_path, asset_name in [
        ("ui_screens_atlas", "decals/ui_screens_atlas.png", "T_Decal_UiScreensAtlas"),
        ("scifi_signage_atlas", "decals/scifi_signage_atlas.png", "T_Decal_ScifiSignageAtlas"),
        ("urban_storefront_signage", "ui_decals/urban_storefront_signage_atlas.png", "T_Decal_UrbanStorefrontSignage"),
    ]:
        extra_fp = PBR_LIB_DIR / rel_path
        if extra_id not in imported_decals and extra_fp.exists():
            imported_decals[extra_id] = import_texture(
                extra_fp, DECAL_TEX_FOLDER, asset_name, "decal"
            )

    return {"materials": imported_mats, "decals": imported_decals, "procedural_textures": procedural_textures}


def _enable_mesh_usages(material, include_nanite: bool = True, include_skeletal: bool = False) -> None:
    """Enables HISM, optional SkeletalMesh, and (for opaque materials) Nanite material usage flags safely across UE 5.x builds."""
    flags = ["MATUSAGE_INSTANCED_STATIC_MESHES"]
    if include_nanite:
        flags.append("MATUSAGE_NANITE")
    if include_skeletal:
        flags.append("MATUSAGE_SKELETAL_MESH")
    for flag_name in flags:
        flag = getattr(unreal.MaterialUsage, flag_name, None)
        if flag is not None:
            try:
                _edit().set_base_material_usage(material, flag, True)
            except Exception:
                pass


def _custom_data_expr(material, data_index: int, default_value: float, x: int, y: int):
    """Creates a MaterialExpressionPerInstanceCustomData node with sentinel default (-1.0 = MI fallback)."""
    node = _expr(material, unreal.MaterialExpressionPerInstanceCustomData, x, y)
    node.set_editor_property("data_index", int(data_index))
    node.set_editor_property("const_default_value", float(default_value))
    return node


def _cpd_scalar_param(material, name: str, data_index: int, default_value: float, x: int, y: int):
    """Creates a MaterialExpressionScalarParameter wired to CustomPrimitiveData[data_index] so streamed
    non-HISM UStaticMeshComponents (interiors, doors, props) receive live per-room weathering!"""
    node = _expr(material, unreal.MaterialExpressionScalarParameter, x, y)
    node.set_editor_property("parameter_name", name)
    node.set_editor_property("default_value", float(default_value))
    node.set_editor_property("use_custom_primitive_data", True)
    node.set_editor_property("primitive_data_index", int(data_index))
    return node


def _quality_switch(material, high_src, high_pin: str, low_src, low_pin: str, x: int, y: int):
    """Routes High/Epic/Default -> SM6 full stack, Low/Medium -> Metal SM5 <=8-sampler stack."""
    sw = _expr(material, unreal.MaterialExpressionQualitySwitch, x, y)
    for pin in ("Default", "High", "Epic"):
        try:
            _connect(high_src, high_pin, sw, pin)
        except Exception:
            pass
    for pin in ("Low", "Medium"):
        try:
            _connect(low_src, low_pin, sw, pin)
        except Exception:
            pass
    return sw


# ---------------------------------------------------------------------------
# Master Material Builders (UE 5.8 DX12 / Vulkan SM6 + Nanite + Lumen + SM5 Switch)
# ---------------------------------------------------------------------------

def build_tiered_master(imported: dict[str, Any], folder: str = ROOT_FOLDER):
    """Builds /Game/Materials/PBR/M_SpaceGame_TieredMaster.

    Uses MaterialQualitySwitch:
      - High/Epic/Default (DX12/Vulkan SM6 / M3+ Metal 3): Full 6-map Triplanar + 3-Layer + Nanite WPO
      - Low/Medium (M1 Mac Metal SM5): Lightweight 3-map (<= 8 total samplers) branch automatically
    """
    _require_unreal()
    mat, path = _material_asset(folder, "M_SpaceGame_TieredMaster", fresh=True)
    _enable_mesh_usages(mat, include_nanite=True, include_skeletal=True)
    default_set = imported["materials"]["adobe_plaster"]
    default_metal_tex = imported["materials"]["dark_metal"]["metal"]

    uv = _expr(mat, unreal.MaterialExpressionTextureCoordinate, -1400, -240)
    wp = _expr(mat, unreal.MaterialExpressionWorldPosition, -1400, -140)
    # LWC-safe Actor-Relative position in cm (WP - ActorPositionWS) so rain puddles flow seamlessly across 16m street tiles!
    actor_pos = _expr(mat, unreal.MaterialExpressionActorPositionWS, -1400, -195)
    actor_rel_cm = _expr(mat, unreal.MaterialExpressionSubtract, -1140, -195)
    _connect(wp, "", actor_rel_cm, "A")
    _connect(actor_pos, "", actor_rel_cm, "B")
    # Convert World Position -> Local/Instance Position (LWC-safe on 640+ km planets, axis-aligned with walls!)
    lp_xf = _expr(mat, unreal.MaterialExpressionTransformPosition, -1140, -140)
    lp_xf.set_editor_property("transform_source_type", unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_WORLD)
    lp_xf.set_editor_property("transform_type", unreal.MaterialPositionTransformSource.TRANSFORMPOSSOURCE_LOCAL)
    _connect(wp, "", lp_xf, "")

    # Recover exact per-axis ActorScale3D / HISM instance scale via Local->World unit basis transforms
    # (0 extra texture samplers, 0 interpolators, works identically on Nanite, StaticMesh & HISM instances).
    def _local_basis_ws(vec_rgba: tuple[float, float, float, float], y_pos: int):
        basis = _expr(mat, unreal.MaterialExpressionConstant3Vector, -1400, y_pos)
        basis.set_editor_property("constant", unreal.LinearColor(*vec_rgba))
        xf = _expr(mat, unreal.MaterialExpressionTransform, -1140, y_pos)
        xf.set_editor_property("transform_source_type", unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_LOCAL)
        xf.set_editor_property("transform_type", unreal.MaterialVectorCoordTransform.TRANSFORM_WORLD)
        _connect(basis, "", xf, "")
        return xf

    axis_x_ws = _local_basis_ws((1.0, 0.0, 0.0, 0.0), -340)
    axis_y_ws = _local_basis_ws((0.0, 1.0, 0.0, 0.0), -420)
    axis_z_ws = _local_basis_ws((0.0, 0.0, 1.0, 0.0), -500)
    # 100% LWC-safe camera distance in cm (works at 640 km planet surfaces & orbit, 0 extra samplers)
    cam_dist = _expr(mat, unreal.MaterialExpressionPixelDepth, -1400, -580)

    vnorm = _expr(mat, unreal.MaterialExpressionVertexNormalWS, -1400, -40)
    # Convert World Normal -> Local/Instance Normal so LNorm.z is ALWAYS true planet-up at any lat/lon!
    lnorm_xf = _expr(mat, unreal.MaterialExpressionTransform, -1140, -40)
    lnorm_xf.set_editor_property("transform_source_type", unreal.MaterialVectorCoordTransformSource.TRANSFORMSOURCE_WORLD)
    lnorm_xf.set_editor_property("transform_type", unreal.MaterialVectorCoordTransform.TRANSFORM_LOCAL)
    _connect(vnorm, "", lnorm_xf, "")

    vcol = _expr(mat, unreal.MaterialExpressionVertexColor, -1200, 60)
    inst = _expr(mat, unreal.MaterialExpressionPerInstanceRandom, -1200, 160)

    # Layer 1 parameters
    p_tint = _vector_param(mat, "PrimaryTint", (1.0, 1.0, 1.0, 1.0), -1200, 280)
    p_albedo_cal = _scalar_param(mat, "AlbedoCalibration", 0.76, -1200, 360)
    p_tri = _scalar_param(mat, "UseTriplanar", 1.0, -1200, 420)
    p_uv_scale = _scalar_param(mat, "UVScale", 1.0, -1200, 500)
    p_phys_m = _scalar_param(mat, "PhysicalSizeM", 2.0, -1200, 580)
    p_nor_str = _scalar_param(mat, "NormalStrength", 0.32, -1200, 660)
    p_rbias = _scalar_param(mat, "RoughBias", 0.0, -1200, 740)
    p_rmin = _scalar_param(mat, "RoughMin", 0.35, -1200, 820)
    p_rmax = _scalar_param(mat, "RoughMax", 0.96, -1200, 900)
    p_mscale = _scalar_param(mat, "MetallicScale", 1.0, -1200, 980)
    p_mover = _scalar_param(mat, "MetallicOverride", -1.0, -1200, 1060)
    p_disp = _scalar_param(mat, "DisplacementStrength", 0.0, -1200, 1140)

    # Layer 2 (Wealth / Condition) + Generalizable 5-Vector Procedural Weathering (0 Extra Samplers!)
    p_wealth = _scalar_param(mat, "Wealth", 0.55, -860, 200)
    p_wear = _scalar_param(mat, "Wear", 0.35, -860, 280)
    p_dirt_grime = _scalar_param(mat, "DirtGrime", 0.15, -860, 360)
    p_sandblast = _scalar_param(mat, "SandblastWear", 0.0, -860, 440)
    p_oil_rust = _scalar_param(mat, "OilRustStreaks", 0.08, -860, 520)
    p_wet_puddle = _scalar_param(mat, "WetPuddleSheen", 0.0, -860, 600)
    p_floor_scuff = _scalar_param(mat, "FloorScuffDust", 0.10, -860, 680)
    p_grime_c = _vector_param(mat, "GrimeColor", (0.042, 0.040, 0.038, 1.0), -1200, 1260)
    p_rust_c = _vector_param(mat, "RustColor", (0.16, 0.062, 0.025, 1.0), -1200, 1400)
    p_sub_c = _vector_param(mat, "SubstrateColor", (0.18, 0.13, 0.09, 1.0), -1200, 1540)

    # PerInstanceCustomData[0..5] overrides for HISM exterior buildings (sentinel -1.0 -> fallback)
    cid_dirt = _custom_data_expr(mat, 0, -1.0, -1480, 200)
    cid_sand = _custom_data_expr(mat, 1, -1.0, -1480, 280)
    cid_oil = _custom_data_expr(mat, 2, -1.0, -1480, 360)
    cid_wet = _custom_data_expr(mat, 3, -1.0, -1480, 440)
    cid_scuff = _custom_data_expr(mat, 4, -1.0, -1480, 520)
    cid_seed = _custom_data_expr(mat, 5, -1.0, -1480, 600)

    # CustomPrimitiveData[0..5] overrides for streamed UStaticMeshComponent interiors (0 extra permutations!)
    cpd_dirt = _cpd_scalar_param(mat, "CPD_DirtGrime", 0, -1.0, -1720, 200)
    cpd_sand = _cpd_scalar_param(mat, "CPD_SandblastWear", 1, -1.0, -1720, 280)
    cpd_oil = _cpd_scalar_param(mat, "CPD_OilRustStreaks", 2, -1.0, -1720, 360)
    cpd_wet = _cpd_scalar_param(mat, "CPD_WetPuddleSheen", 3, -1.0, -1720, 440)
    cpd_scuff = _cpd_scalar_param(mat, "CPD_FloorScuffDust", 4, -1.0, -1720, 520)
    cpd_seed = _cpd_scalar_param(mat, "CPD_WeatherSeed", 5, -1.0, -1720, 600)

    # Layer 3 (Climate Accumulation — strictly top-facing LNorm.z > 0.78)
    p_snow = _scalar_param(mat, "SnowAmount", 0.0, -860, 760)
    p_dust = _scalar_param(mat, "DustAmount", 0.12, -860, 840)
    p_dust_c = _vector_param(mat, "DustColor", (0.64, 0.50, 0.35, 1.0), -860, 920)
    p_moss = _scalar_param(mat, "MossAmount", 0.0, -860, 1020)
    p_wet = _scalar_param(mat, "Wetness", 0.0, -860, 1100)

    # Full SM6 6-map scanned PBR texture parameters (Low/Med branch samples only Col/Nor/Rough -> <= 3 samplers!)
    t_col = _tex_obj_param(mat, "ColTex", default_set["col"], unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, -860, 1220)
    t_nor = _tex_obj_param(mat, "NorTex", default_set["nor"], unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL, -860, 1340)
    t_rough = _tex_obj_param(mat, "RoughTex", default_set["rough"], unreal.MaterialSamplerType.SAMPLERTYPE_GRAYSCALE, -860, 1460)
    t_ao = _tex_obj_param(mat, "AOTex", default_set["ao"], unreal.MaterialSamplerType.SAMPLERTYPE_GRAYSCALE, -860, 1580)
    t_metal = _tex_obj_param(mat, "MetalTex", default_metal_tex, unreal.MaterialSamplerType.SAMPLERTYPE_GRAYSCALE, -860, 1700)
    t_disp = _tex_obj_param(mat, "DispTex", default_set["disp"], unreal.MaterialSamplerType.SAMPLERTYPE_GRAYSCALE, -860, 1820)

    # Branch A: High/Epic SM6 full 6-map Local-Space Triplanar + 3-Layer + 5-Vector Procedural Weathering
    node_sm6 = _custom_node(
        mat,
        TIERED_MASTER_HLSL,
        unreal.CustomMaterialOutputType.CMOT_FLOAT3,
        [
            ("UV", uv, ""), ("LP", lp_xf, ""), ("ActorRelCm", actor_rel_cm, ""), ("AxisXWS", axis_x_ws, ""), ("AxisYWS", axis_y_ws, ""), ("AxisZWS", axis_z_ws, ""), ("CamDistCm", cam_dist, ""), ("LNorm", lnorm_xf, ""), ("VNorm", vnorm, ""), ("WearVCol", vcol, ""), ("InstRand", inst, ""),
            ("PrimaryTint", p_tint, ""), ("AlbedoCalibration", p_albedo_cal, ""), ("UseTriplanar", p_tri, ""), ("UVScale", p_uv_scale, ""),
            ("PhysicalSizeM", p_phys_m, ""), ("NormalStrength", p_nor_str, ""),
            ("RoughBias", p_rbias, ""), ("RoughMin", p_rmin, ""), ("RoughMax", p_rmax, ""),
            ("MetallicScale", p_mscale, ""), ("MetallicOverride", p_mover, ""),
            ("DisplacementStrength", p_disp, ""),
            ("Wealth", p_wealth, ""), ("Wear", p_wear, ""),
            ("DirtGrime", p_dirt_grime, ""), ("SandblastWear", p_sandblast, ""), ("OilRustStreaks", p_oil_rust, ""), ("WetPuddleSheen", p_wet_puddle, ""), ("FloorScuffDust", p_floor_scuff, ""),
            ("GrimeColor", p_grime_c, ""), ("RustColor", p_rust_c, ""), ("SubstrateColor", p_sub_c, ""),
            ("CID_DirtGrime", cid_dirt, ""), ("CID_SandblastWear", cid_sand, ""), ("CID_OilRustStreaks", cid_oil, ""), ("CID_WetPuddleSheen", cid_wet, ""), ("CID_FloorScuffDust", cid_scuff, ""), ("CID_WeatherSeed", cid_seed, ""),
            ("CPD_DirtGrime", cpd_dirt, ""), ("CPD_SandblastWear", cpd_sand, ""), ("CPD_OilRustStreaks", cpd_oil, ""), ("CPD_WetPuddleSheen", cpd_wet, ""), ("CPD_FloorScuffDust", cpd_scuff, ""), ("CPD_WeatherSeed", cpd_seed, ""),
            ("SnowAmount", p_snow, ""), ("DustAmount", p_dust, ""), ("DustColor", p_dust_c, ""),
            ("MossAmount", p_moss, ""), ("Wetness", p_wet, ""),
            ("TCol", t_col, ""), ("TNor", t_nor, ""), ("TRough", t_rough, ""),
            ("TAO", t_ao, ""), ("TMetal", t_metal, ""), ("TDisp", t_disp, ""),
        ],
        -380,
        120,
        extra_outputs=[
            ("Metallic", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ("Roughness", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ("Normal", unreal.CustomMaterialOutputType.CMOT_FLOAT3),
            ("AO", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
        ],
    )

    # Branch B: Low/Medium Mac Metal SM5 lightweight 3-map stack (strictly 3 samplers <= 8 Metal SM5 budget!)
    node_sm5 = _custom_node(
        mat,
        TIERED_MASTER_SM5_HLSL,
        unreal.CustomMaterialOutputType.CMOT_FLOAT3,
        [
            ("UV", uv, ""), ("LP", lp_xf, ""), ("ActorRelCm", actor_rel_cm, ""), ("AxisXWS", axis_x_ws, ""), ("AxisYWS", axis_y_ws, ""), ("AxisZWS", axis_z_ws, ""), ("CamDistCm", cam_dist, ""), ("LNorm", lnorm_xf, ""), ("WearVCol", vcol, ""), ("InstRand", inst, ""),
            ("PrimaryTint", p_tint, ""), ("AlbedoCalibration", p_albedo_cal, ""), ("UseTriplanar", p_tri, ""), ("UVScale", p_uv_scale, ""),
            ("PhysicalSizeM", p_phys_m, ""), ("NormalStrength", p_nor_str, ""),
            ("RoughBias", p_rbias, ""), ("RoughMin", p_rmin, ""), ("RoughMax", p_rmax, ""),
            ("MetallicOverride", p_mover, ""),
            ("Wealth", p_wealth, ""), ("Wear", p_wear, ""),
            ("DirtGrime", p_dirt_grime, ""), ("SandblastWear", p_sandblast, ""), ("OilRustStreaks", p_oil_rust, ""), ("WetPuddleSheen", p_wet_puddle, ""), ("FloorScuffDust", p_floor_scuff, ""),
            ("GrimeColor", p_grime_c, ""), ("RustColor", p_rust_c, ""), ("SubstrateColor", p_sub_c, ""),
            ("CID_DirtGrime", cid_dirt, ""), ("CID_SandblastWear", cid_sand, ""), ("CID_OilRustStreaks", cid_oil, ""), ("CID_WetPuddleSheen", cid_wet, ""), ("CID_FloorScuffDust", cid_scuff, ""), ("CID_WeatherSeed", cid_seed, ""),
            ("CPD_DirtGrime", cpd_dirt, ""), ("CPD_SandblastWear", cpd_sand, ""), ("CPD_OilRustStreaks", cpd_oil, ""), ("CPD_WetPuddleSheen", cpd_wet, ""), ("CPD_FloorScuffDust", cpd_scuff, ""), ("CPD_WeatherSeed", cpd_seed, ""),
            ("SnowAmount", p_snow, ""), ("DustAmount", p_dust, ""), ("DustColor", p_dust_c, ""),
            ("MossAmount", p_moss, ""),
            ("TCol", t_col, ""), ("TNor", t_nor, ""), ("TRough", t_rough, ""),
        ],
        -380,
        780,
        extra_outputs=[
            ("Metallic", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ("Roughness", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ("Normal", unreal.CustomMaterialOutputType.CMOT_FLOAT3),
            ("AO", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
        ],
    )

    sw_col   = _quality_switch(mat, node_sm6, "return",    node_sm5, "return",    -60, 0)
    sw_metal = _quality_switch(mat, node_sm6, "Metallic",  node_sm5, "Metallic",  -60, 220)
    sw_rough = _quality_switch(mat, node_sm6, "Roughness", node_sm5, "Roughness", -60, 440)
    sw_nor   = _quality_switch(mat, node_sm6, "Normal",    node_sm5, "Normal",    -60, 660)
    sw_ao    = _quality_switch(mat, node_sm6, "AO",        node_sm5, "AO",        -60, 880)

    _connect_prop(sw_col,   "", mat, unreal.MaterialProperty.MP_BASE_COLOR)
    _connect_prop(sw_metal, "", mat, unreal.MaterialProperty.MP_METALLIC)
    _connect_prop(sw_rough, "", mat, unreal.MaterialProperty.MP_ROUGHNESS)
    _connect_prop(sw_nor,   "", mat, unreal.MaterialProperty.MP_NORMAL)
    _connect_prop(sw_ao,    "", mat, unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)

    return _finish_material(mat, path)


def build_decal_master(imported: dict[str, Any], folder: str = ROOT_FOLDER):
    """Builds /Game/Materials/PBR/M_SpaceGame_DecalMaster (Deferred Decal for pad markings, grime & stencils)."""
    _require_unreal()
    mat, path = _material_asset(folder, "M_SpaceGame_DecalMaster", fresh=True)
    decal_domain = getattr(unreal.MaterialDomain, "MD_DEFERRED_DECAL", None) or getattr(unreal.MaterialDomain, "MD_DECAL")
    mat.set_editor_property("material_domain", decal_domain)
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    for dbm_name in ("DBM_DBUFFER_TRANSLUCENT_COLOR_ROUGHNESS", "DBM_TRANSLUCENT"):
        dbm = getattr(unreal.DecalBlendMode, dbm_name, None)
        if dbm is not None:
            try:
                mat.set_editor_property("decal_blend_mode", dbm)
                break
            except Exception:
                pass

    uv = _expr(mat, unreal.MaterialExpressionTextureCoordinate, -880, 0)
    p_uv_scale = _vector_param(mat, "UVScaleOffset", (1.0, 1.0, 0.0, 0.0), -880, 140)
    p_tint = _vector_param(mat, "TintColor", (1.0, 1.0, 1.0, 1.0), -580, 260)
    p_op = _scalar_param(mat, "OpacityMultiplier", 1.0, -580, 420)
    p_rough = _scalar_param(mat, "RoughnessOverride", 0.62, -580, 500)

    default_decal = imported["decals"].get("scifi_pad_markings")
    t_decal = _tex_obj_param(mat, "DecalTex", default_decal, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, -580, 0)

    decal_hlsl = r"""
    float2 subUV = UV * UVScaleOffset.xy + UVScaleOffset.zw;
    float4 s = Texture2DSample(TDecal, TDecalSampler, subUV);
    Alpha = saturate(s.a * OpacityMultiplier);
    return s.rgb * TintColor.rgb;
    """
    node = _custom_node(
        mat,
        decal_hlsl,
        unreal.CustomMaterialOutputType.CMOT_FLOAT3,
        [
            ("UV", uv, ""),
            # The default output of a VectorParameter is RGB. Offset Y
            # lives in alpha and must reach the custom expression as well.
            ("UVScaleOffset", p_uv_scale, "RGBA"),
            ("TintColor", p_tint, ""),
            ("OpacityMultiplier", p_op, ""),
            ("TDecal", t_decal, ""),
        ],
        -180,
        60,
        extra_outputs=[("Alpha", unreal.CustomMaterialOutputType.CMOT_FLOAT1)],
    )

    _connect_prop(node, "return", mat, unreal.MaterialProperty.MP_BASE_COLOR)
    _connect_prop(node, "Alpha", mat, unreal.MaterialProperty.MP_OPACITY)
    _connect_prop(p_rough, "", mat, unreal.MaterialProperty.MP_ROUGHNESS)

    return _finish_material(mat, path)


def build_ui_screen_master(imported: dict[str, Any], folder: str = ROOT_FOLDER):
    """Builds /Game/Materials/PBR/M_SpaceGame_UI_Screen (Lumen aerospace OLED/scanline atlas)."""
    _require_unreal()
    mat, path = _material_asset(folder, "M_SpaceGame_UI_Screen", fresh=True)
    _enable_mesh_usages(mat)

    uv = _expr(mat, unreal.MaterialExpressionTextureCoordinate, -820, -40)
    p_tile_x = _scalar_param(mat, "TileX", 0.0, -820, 60)
    p_tile_y = _scalar_param(mat, "TileY", 0.0, -820, 140)
    p_cols = _scalar_param(mat, "GridCols", 4.0, -820, 220)
    p_rows = _scalar_param(mat, "GridRows", 4.0, -820, 300)
    p_scan = _scalar_param(mat, "ScanlineIntensity", 0.22, -820, 380)
    p_scan_d = _scalar_param(mat, "ScanlineDensity", 240.0, -820, 460)
    p_boost = _scalar_param(mat, "EmissiveBoost", 2.8, -820, 540)
    p_tint = _vector_param(mat, "Tint", (1.0, 1.0, 1.0, 1.0), -820, 620)
    p_rough = _scalar_param(mat, "Roughness", 0.14, -520, 460)

    default_atlas = imported["decals"].get("ui_screens_atlas")
    t_screen = _tex_obj_param(
        mat,
        "ScreenAtlasTex",
        default_atlas,
        unreal.MaterialSamplerType.SAMPLERTYPE_COLOR,
        -520,
        -40,
    )

    node = _custom_node(
        mat,
        UI_SCREEN_HLSL,
        unreal.CustomMaterialOutputType.CMOT_FLOAT3,
        [
            ("UV", uv, ""),
            ("TileX", p_tile_x, ""),
            ("TileY", p_tile_y, ""),
            ("GridCols", p_cols, ""),
            ("GridRows", p_rows, ""),
            ("ScanlineIntensity", p_scan, ""),
            ("ScanlineDensity", p_scan_d, ""),
            ("EmissiveBoost", p_boost, ""),
            ("Tint", p_tint, ""),
            ("TScreen", t_screen, ""),
        ],
        -180,
        120,
        extra_outputs=[("EmissiveOut", unreal.CustomMaterialOutputType.CMOT_FLOAT3)],
    )

    _connect_prop(node, "return", mat, unreal.MaterialProperty.MP_BASE_COLOR)
    _connect_prop(node, "EmissiveOut", mat, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    _connect_prop(p_rough, "", mat, unreal.MaterialProperty.MP_ROUGHNESS)
    return _finish_material(mat, path)


def build_emissive_master(folder: str = ROOT_FOLDER):
    """Builds /Game/Materials/PBR/M_SpaceGame_Emissive (Lumen signage, landing lights & backlit armored visors)."""
    _require_unreal()
    mat, path = _material_asset(folder, "M_SpaceGame_Emissive", fresh=True)
    _enable_mesh_usages(mat)
    p_col = _vector_param(mat, "EmissiveColor", (1.0, 0.84, 0.56, 1.0), -420, 0)
    p_str = _scalar_param(mat, "EmissiveStrength", 6.0, -420, 180)
    p_rough = _scalar_param(mat, "Roughness", 0.25, -420, 280)
    p_metal = _scalar_param(mat, "Metallic", 0.0, -420, 360)
    p_base_scale = _scalar_param(mat, "BaseColorScale", 1.0, -420, 440)

    mul_emi = _expr(mat, unreal.MaterialExpressionMultiply, -140, 40)
    _connect(p_col, "", mul_emi, "A")
    _connect(p_str, "", mul_emi, "B")
    # A ship's own lamps go down with the light outside (SpaceSeatLevel.cpp).
    p_seat = _scalar_param(mat, "SeatLevel", 1.0, -420, 520)
    mul_seat = _expr(mat, unreal.MaterialExpressionMultiply, 40, 40)
    _connect(mul_emi, "", mul_seat, "A")
    _connect(p_seat, "", mul_seat, "B")
    # And those behind a cockpit door are run up by day (SpaceOneEye.h).
    import cabin_lift_material
    lit = cabin_lift_material.add(mat, mul_seat, "")

    mul_base = _expr(mat, unreal.MaterialExpressionMultiply, -140, -120)
    _connect(p_col, "", mul_base, "A")
    _connect(p_base_scale, "", mul_base, "B")

    _connect_prop(mul_base, "", mat, unreal.MaterialProperty.MP_BASE_COLOR)
    _connect_prop(p_metal, "", mat, unreal.MaterialProperty.MP_METALLIC)
    _connect_prop(lit, "", mat, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    _connect_prop(p_rough, "", mat, unreal.MaterialProperty.MP_ROUGHNESS)
    return _finish_material(mat, path)


def build_pad_surface_master(imported: dict[str, Any], folder: str = ROOT_FOLDER):
    """Builds /Game/Materials/PBR/M_SpaceGame_PadSurface (Surface-domain tarmac + T_Decal_ScifiPadMarkings)."""
    _require_unreal()
    mat, path = _material_asset(folder, "M_SpaceGame_PadSurface", fresh=True)
    _enable_mesh_usages(mat, include_nanite=True)

    asphalt = imported["materials"]["asphalt_pad"]
    pad_decal = imported["decals"].get("scifi_pad_markings")

    uv = _expr(mat, unreal.MaterialExpressionTextureCoordinate, -920, -40)
    cam_dist = _expr(mat, unreal.MaterialExpressionPixelDepth, -920, -120)
    p_tile = _scalar_param(mat, "AsphaltTile", 16.0, -920, 60)
    p_tint = _vector_param(mat, "AsphaltTint", (0.14, 0.145, 0.155, 1.0), -920, 140)
    p_mark_tint = _vector_param(mat, "MarkingTint", (0.52, 0.50, 0.44, 1.0), -920, 280)
    p_mark_str = _scalar_param(mat, "MarkingStrength", 0.92, -920, 420)

    t_col = _tex_obj_param(mat, "AsphaltColTex", asphalt["col"], unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, -620, -60)
    t_nor = _tex_obj_param(mat, "AsphaltNorTex", asphalt["nor"], unreal.MaterialSamplerType.SAMPLERTYPE_NORMAL, -620, 60)
    t_rough = _tex_obj_param(mat, "AsphaltRoughTex", asphalt["rough"], unreal.MaterialSamplerType.SAMPLERTYPE_GRAYSCALE, -620, 180)
    t_mark = _tex_obj_param(mat, "PadMarkingTex", pad_decal, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, -620, 300)

    pad_hlsl = r"""
    float2 aUV = UV * max(AsphaltTile, 1.0);
    float2 daUV_dx = ddx(aUV);
    float2 daUV_dy = ddy(aUV);
    float camDistM = max(CamDistCm, 0.0) * 0.01;
    float microFade = 1.0 - smoothstep(4.0, 16.0, camDistM);

    float3 aCol = Texture2DSample(TCol, TColSampler, aUV).rgb * AsphaltTint.rgb;
    float  aRough = clamp(Texture2DSample(TRough, TRoughSampler, aUV).r, 0.66, 0.94);
    float4 nSamp = Texture2DSample(TNor, TNorSampler, aUV);
    float2 nXY = (nSamp.rg * 2.0 - 1.0) * 0.92;
    float3 aNor = normalize(float3(nXY.x, nXY.y, sqrt(saturate(1.0 - dot(nXY, nXY)))));

    // Eye-level millimeter asphalt gravel aggregate breakup (0-16 m, 0 extra samplers)
    if (microFade > 0.01)
    {
        float microMult = 3.6;
        float2 mUV = aUV * microMult + float2(0.37, 0.71);
        float3 mCol = Texture2DSampleGrad(TCol, TColSampler, mUV, daUV_dx * microMult, daUV_dy * microMult).rgb;
        float  mRough = Texture2DSampleGrad(TRough, TRoughSampler, mUV, daUV_dx * microMult, daUV_dy * microMult).r;
        float4 mNSamp = Texture2DSampleGrad(TNor, TNorSampler, mUV, daUV_dx * microMult, daUV_dy * microMult);
        float2 mNXY = (mNSamp.rg * 2.0 - 1.0) * 0.92;
        float3 mNor = normalize(float3(mNXY.x, mNXY.y, sqrt(saturate(1.0 - dot(mNXY, mNXY)))));

        float mLuma = dot(mCol, float3(0.299, 0.587, 0.114));
        aCol *= lerp(1.0, lerp(0.76, 1.24, saturate(mLuma * 2.8)), 0.55 * microFade);
        aRough = clamp(aRough + (mRough - 0.5) * (0.28 * microFade), 0.62, 0.96);
        aNor = normalize(float3(aNor.xy + mNor.xy * (0.48 * microFade), aNor.z));
    }

    // Sample crisp PAD 01 stencil & chevron markings directly on pad quad UV [0..1]
    float4 mark = Texture2DSample(TMark, TMarkSampler, saturate(UV));
    float  mAlpha = saturate(mark.a * MarkingStrength);
    // Preserve paint wear slightly via asphalt roughness
    float3 mCol = mark.rgb * MarkingTint.rgb * lerp(0.84, 1.04, aRough);

    Roughness = lerp(aRough, 0.56, mAlpha * 0.65);
    Normal = aNor;
    return lerp(aCol, mCol, mAlpha);
    """
    node = _custom_node(
        mat,
        pad_hlsl,
        unreal.CustomMaterialOutputType.CMOT_FLOAT3,
        [
            ("UV", uv, ""),
            ("CamDistCm", cam_dist, ""),
            ("AsphaltTile", p_tile, ""),
            ("AsphaltTint", p_tint, ""),
            ("MarkingTint", p_mark_tint, ""),
            ("MarkingStrength", p_mark_str, ""),
            ("TCol", t_col, ""),
            ("TNor", t_nor, ""),
            ("TRough", t_rough, ""),
            ("TMark", t_mark, ""),
        ],
        -180,
        80,
        extra_outputs=[
            ("Roughness", unreal.CustomMaterialOutputType.CMOT_FLOAT1),
            ("Normal", unreal.CustomMaterialOutputType.CMOT_FLOAT3),
        ],
    )
    _connect_prop(node, "return", mat, unreal.MaterialProperty.MP_BASE_COLOR)
    _connect_prop(node, "Roughness", mat, unreal.MaterialProperty.MP_ROUGHNESS)
    _connect_prop(node, "Normal", mat, unreal.MaterialProperty.MP_NORMAL)
    return _finish_material(mat, path)


def build_signage_surface_master(imported: dict[str, Any], folder: str = ROOT_FOLDER):
    """Builds /Game/Materials/PBR/M_SpaceGame_SignageSurface (Surface-domain illuminated sci-fi signage)."""
    _require_unreal()
    mat, path = _material_asset(folder, "M_SpaceGame_SignageSurface", fresh=True)
    _enable_mesh_usages(mat, include_nanite=True)

    sign_tex = imported["decals"].get("scifi_signage_atlas") or imported["decals"].get("decal_stencils")
    uv = _expr(mat, unreal.MaterialExpressionTextureCoordinate, -820, -40)
    p_tint = _vector_param(mat, "Tint", (0.72, 0.72, 0.72, 1.0), -820, 80)
    p_emi = _scalar_param(mat, "EmissiveBoost", 5.5, -820, 220)
    t_sign = _tex_obj_param(mat, "SignTex", sign_tex, unreal.MaterialSamplerType.SAMPLERTYPE_COLOR, -520, -40)

    sign_hlsl = r"""
    float4 s = Texture2DSample(TSign, TSignSampler, UV);
    float3 backing = float3(0.035, 0.040, 0.048);
    float3 col = lerp(backing, s.rgb * Tint.rgb, saturate(s.a));
    EmissiveOut = s.rgb * Tint.rgb * saturate(s.a) * max(EmissiveBoost, 0.0);
    return col * 0.45;
    """
    node = _custom_node(
        mat,
        sign_hlsl,
        unreal.CustomMaterialOutputType.CMOT_FLOAT3,
        [("UV", uv, ""), ("Tint", p_tint, ""), ("EmissiveBoost", p_emi, ""), ("TSign", t_sign, "")],
        -180,
        40,
        extra_outputs=[("EmissiveOut", unreal.CustomMaterialOutputType.CMOT_FLOAT3)],
    )
    c_rough = _expr(mat, unreal.MaterialExpressionConstant, -180, 220)
    c_rough.set_editor_property("r", 0.28)
    _connect_prop(node, "return", mat, unreal.MaterialProperty.MP_BASE_COLOR)
    _connect_prop(node, "EmissiveOut", mat, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    _connect_prop(c_rough, "", mat, unreal.MaterialProperty.MP_ROUGHNESS)
    return _finish_material(mat, path)


def build_glass_master(folder: str = ROOT_FOLDER):
    """Builds /Game/Materials/PBR/M_SpaceGame_Glass (Translucent Fresnel reflective architectural glass)."""
    _require_unreal()
    mat, path = _material_asset(folder, "M_SpaceGame_Glass", fresh=True)
    # Translucent materials render cleanly via fallback mesh on HISM without forcing Nanite flag
    _enable_mesh_usages(mat, include_nanite=False)
    mat.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    mat.set_editor_property("two_sided", True)
    try:
        mat.set_editor_property("translucency_lighting_mode", unreal.TranslucencyLightingMode.TLM_SURFACE)
    except Exception:
        pass

    p_tint = _vector_param(mat, "GlassTint", (0.08, 0.16, 0.21, 1.0), -520, -60)
    p_rough = _scalar_param(mat, "Roughness", 0.05, -520, 100)
    p_spec = _scalar_param(mat, "Specular", 0.95, -520, 180)
    p_metal = _scalar_param(mat, "Metallic", 0.12, -520, 260)
    p_op = _scalar_param(mat, "BaseOpacity", 0.34, -520, 340)
    p_fresnel_op = _scalar_param(mat, "FresnelOpacity", 0.68, -520, 420)
    p_ior = _scalar_param(mat, "RefractionIOR", 1.48, -520, 500)

    fresnel = _expr(mat, unreal.MaterialExpressionFresnel, -520, 600)
    lerp_op = _expr(mat, unreal.MaterialExpressionLinearInterpolate, -200, 340)
    _connect(p_op, "", lerp_op, "A")
    _connect(p_fresnel_op, "", lerp_op, "B")
    _connect(fresnel, "", lerp_op, "Alpha")

    _connect_prop(p_tint, "", mat, unreal.MaterialProperty.MP_BASE_COLOR)
    _connect_prop(p_metal, "", mat, unreal.MaterialProperty.MP_METALLIC)
    _connect_prop(p_spec, "", mat, unreal.MaterialProperty.MP_SPECULAR)
    _connect_prop(p_rough, "", mat, unreal.MaterialProperty.MP_ROUGHNESS)
    _connect_prop(lerp_op, "", mat, unreal.MaterialProperty.MP_OPACITY)
    _connect_prop(p_ior, "", mat, unreal.MaterialProperty.MP_REFRACTION)
    return _finish_material(mat, path)


# ---------------------------------------------------------------------------
# Material Instance Factory (15 Canonical + Culture x Climate x Wealth)
# ---------------------------------------------------------------------------

def create_material_instance(
    folder: str,
    name: str,
    parent,
    scalars: dict[str, float] | None = None,
    vectors: dict[str, tuple[float, float, float, float]] | None = None,
    textures: dict[str, Any] | None = None,
):
    _require_unreal()
    path = f"{folder}/{name}"
    if _assets().does_asset_exist(path):
        mi = _assets().load_asset(path)
    else:
        mi = _tools().create_asset(name, folder, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    if mi is None:
        raise RuntimeError(f"Could not create MaterialInstance {path}")

    _edit().set_material_instance_parent(mi, parent)
    for k, v in (scalars or {}).items():
        _edit().set_material_instance_scalar_parameter_value(mi, k, float(v))
    for k, rgba in (vectors or {}).items():
        _edit().set_material_instance_vector_parameter_value(mi, k, unreal.LinearColor(*rgba))
    for k, tex in (textures or {}).items():
        if tex is not None:
            _edit().set_material_instance_texture_parameter_value(mi, k, tex)

    _edit().update_material_instance(mi)
    _assets().save_asset(path, only_if_is_dirty=False)
    return mi


CLIMATE_PRESETS: dict[str, dict[str, Any]] = {
    "Arid": {
        "scalars": {"SnowAmount": 0.0, "DustAmount": 0.35, "MossAmount": 0.0, "Wetness": 0.0},
        "vectors": {"DustColor": (0.62, 0.46, 0.30, 1.0)},
    },
    "Arctic": {
        "scalars": {"SnowAmount": 0.62, "DustAmount": 0.0, "MossAmount": 0.0, "Wetness": 0.0},
        "vectors": {"DustColor": (0.82, 0.86, 0.92, 1.0)},
    },
    "Volcanic": {
        "scalars": {"SnowAmount": 0.0, "DustAmount": 0.45, "MossAmount": 0.0, "Wetness": 0.0},
        "vectors": {"DustColor": (0.06, 0.058, 0.055, 1.0)},
    },
    "Temperate": {
        # Top-only horizontal ledges/roofs (LNorm.z > 0.78) get subtle organic moss; vertical walls stay 100% clean!
        "scalars": {"SnowAmount": 0.0, "DustAmount": 0.0, "MossAmount": 0.32, "Wetness": 0.12},
        "vectors": {"DustColor": (0.35, 0.34, 0.30, 1.0)},
    },
}

WEALTH_PRESETS: dict[str, dict[str, float]] = {
    "Derelict": {"Wealth": 0.12, "Wear": 0.80},
    "Frontier": {"Wealth": 0.55, "Wear": 0.38},
    "Pristine": {"Wealth": 0.92, "Wear": 0.12},
}

def _rgba_tuple(vals: list[float] | tuple[float, ...]) -> tuple[float, float, float, float]:
    return (float(vals[0]), float(vals[1]), float(vals[2]), float(vals[3] if len(vals) > 3 else 1.0))


def _load_spec_tables() -> dict[str, Any]:
    spec = load_material_spec()
    culture_base: dict[str, tuple[str, tuple[float, float, float, float]]] = {}
    culture_overrides: dict[str, dict[str, float]] = {}
    for cname, cdata in spec["culture_overrides"].items():
        culture_base[cname] = (str(cdata["source"]), _rgba_tuple(cdata["tint"]))
        culture_overrides[cname] = {
            k: float(v)
            for k, v in cdata.items()
            if k not in ("source", "tint")
        }

    fg = dict(spec["forged_gunmetal"])
    fg["tint"] = _rgba_tuple(fg["tint"])

    def _norm_recipes(rows: list[dict[str, Any]]) -> list[dict[str, Any]]:
        out: list[dict[str, Any]] = []
        for r in rows:
            d = dict(r)
            d["tint"] = _rgba_tuple(d["tint"])
            out.append(d)
        return out

    base_specs: dict[str, dict[str, Any]] = {}
    base_cal: dict[str, tuple[tuple[float, float, float, float], float]] = {}
    for mid, mdata in spec["base_pbr_calibration"].items():
        d = dict(mdata)
        d["tint"] = _rgba_tuple(d["tint"])
        base_specs[mid] = d
        base_cal[mid] = (d["tint"], float(d["albedo_cal"]))

    emissives = [
        (
            str(e["name"]),
            _rgba_tuple(e["color"]),
            float(e["strength"]),
            float(e["roughness"]),
            float(e["metallic"]),
            float(e["base_color_scale"]),
        )
        for e in spec["emissive_instances"]
    ]
    glasses = [
        (
            str(g["name"]),
            _rgba_tuple(g["tint"]),
            float(g["roughness"]),
            float(g["opacity"]),
            float(g["ior"]),
        )
        for g in spec["glass_instances"]
    ]
    return {
        "spec": spec,
        "culture_base": culture_base,
        "culture_overrides": culture_overrides,
        "forged_gunmetal": fg,
        "specialized": _norm_recipes(spec["specialized_pbr"]),
        "sc_ship_interior": _norm_recipes(spec["sc_ship_interior_pbr"]),
        "semantic_interior": _norm_recipes(spec["semantic_interior_pbr"]),
        "base_specs": base_specs,
        "base_cal": base_cal,
        "emissives": emissives,
        "glasses": glasses,
    }


_SPEC_TABLES = _load_spec_tables()

# Single-source Cycles-calibrated material recipes loaded directly from Content/Data/material_spec.json
CULTURE_BASE_RECIPES: dict[str, tuple[str, tuple[float, float, float, float]]] = _SPEC_TABLES["culture_base"]
CULTURE_SCALAR_OVERRIDES: dict[str, dict[str, float]] = _SPEC_TABLES["culture_overrides"]
FORGED_GUNMETAL_SPEC: dict[str, Any] = _SPEC_TABLES["forged_gunmetal"]
SPECIALIZED_PBR_RECIPES: list[dict[str, Any]] = _SPEC_TABLES["specialized"]
SC_SHIP_INTERIOR_RECIPES: list[dict[str, Any]] = _SPEC_TABLES["sc_ship_interior"]
SEMANTIC_INTERIOR_RECIPES: list[dict[str, Any]] = _SPEC_TABLES["semantic_interior"]
BASE_PBR_SPECS: dict[str, dict[str, Any]] = _SPEC_TABLES["base_specs"]
BASE_PBR_CALIBRATION: dict[str, tuple[tuple[float, float, float, float], float]] = _SPEC_TABLES["base_cal"]
EMISSIVE_PRESETS: list[tuple[str, tuple[float, float, float, float], float, float, float, float]] = _SPEC_TABLES["emissives"]
GLASS_PRESETS: list[tuple[str, tuple[float, float, float, float], float, float, float]] = _SPEC_TABLES["glasses"]

# Canonical 4x4 UI Screen Material Instances backed by ui_screens_atlas.png
UI_SCREEN_PRESETS: list[tuple[str, int, int, tuple[float, float, float, float]]] = [
    ("MI_UIScreen_StarChart",      0, 0, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_HullDiag",       1, 0, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_Departures",     2, 0, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_GeoBore",        3, 0, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_Hydroponic",     0, 1, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_MilitaryRadar",  1, 1, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_ReactorCore",    2, 1, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_Airlock",        3, 1, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_CargoManifest",  0, 2, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_Weather",        1, 2, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_Comms",          2, 2, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_SecurityCam",    3, 2, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_PowerGrid",      0, 3, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_Medbay",         1, 3, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_Refinery",       2, 3, (1.0, 1.0, 1.0, 1.0)),
    ("MI_UIScreen_FlightHUD",      3, 3, (1.0, 1.0, 1.0, 1.0)),
]


def build_all_instances(masters: dict[str, Any], imported: dict[str, Any], mi_folder: str = MI_FOLDER) -> list[str]:
    """Creates all canonical PBR instances + specialized & semantic interior MIs + Culture x Climate x Wealth + Pad/Signage/UI/Emissive/Glass.

    Idempotently driven by `Content/Data/material_spec.json` so full rebuilds NEVER wipe out Blender-parity calibrations!
    """
    _require_unreal()
    tables = _load_spec_tables()
    base_specs = tables["base_specs"]
    fg_spec = tables["forged_gunmetal"]
    culture_base = tables["culture_base"]
    culture_overrides = tables["culture_overrides"]
    proc_textures = imported.get("procedural_textures", {})

    created: list[str] = []
    tiered_master = masters["tiered"]
    ap_entry = imported["materials"].get("aerospace_panel")

    # 1. All canonical base scanned PBR Material Instances (Cycles-calibrated from material_spec.json!)
    for mat_id, entry in imported["materials"].items():
        # Route MI_PBR_BrushedTitanium to the clean 2K aerospace panel suite (zero corrosion blotches/Lumen grain!)
        eff_entry = ap_entry if (mat_id == "brushed_titanium" and ap_entry is not None) else entry
        spec = eff_entry["spec"]
        bspec = base_specs.get(mat_id, {})
        dt = spec.get("default_tint", [1.0, 1.0, 1.0])
        cal_tint = bspec.get("tint", (float(dt[0]), float(dt[1]), float(dt[2]), 1.0))
        cal_scale = float(bspec.get("albedo_cal", 0.74))
        default_rmin, default_rmax = spec.get("rough_clamp", [0.35, 0.95])
        rmin = float(bspec.get("rmin", default_rmin))
        rmax = float(bspec.get("rmax", default_rmax))
        rbias = float(bspec.get("rbias", 0.0))
        is_metal = bool(spec.get("is_metal", False))
        default_metal = -1.0 if (is_metal and eff_entry["metal"] is not None) else float(spec.get("default_metallic", 0.0))
        metal_override = float(bspec.get("metallic", default_metal))
        # Hard >= 1,024 px/m floor for every 2K PBR base instance (2048 px / <= 2.0 m)
        phys_m = min(float(bspec.get("physical_size_m", spec.get("physical_size_m", 2.0))), 2.0)
        nor_str = float(bspec.get("normal_str", min(float(spec.get("bump_default", 0.34)), 0.42)))
        wealth = float(bspec.get("wealth", 0.64))
        wear = float(bspec.get("wear", 0.24))
        if mat_id in ("brushed_titanium", "aerospace_panel") and ap_entry is not None:
            phys_m = 2.0

        mi_name = f"MI_PBR_{_pascal(mat_id)}"
        create_material_instance(
            mi_folder,
            mi_name,
            tiered_master,
            scalars={
                "UseTriplanar": 1.0,
                "UVScale": 1.0,
                "AlbedoCalibration": cal_scale,
                "PhysicalSizeM": phys_m,
                "NormalStrength": nor_str,
                "RoughBias": rbias,
                "RoughMin": rmin,
                "RoughMax": rmax,
                "MetallicScale": 1.0,
                "MetallicOverride": metal_override,
                "Wealth": wealth,
                "Wear": wear,
                "SnowAmount": 0.0,
                "DustAmount": 0.08,
                "MossAmount": 0.0,
                "Wetness": 0.0,
                "DisplacementStrength": 0.0,
            },
            vectors={"PrimaryTint": cal_tint},
            textures={
                "ColTex": eff_entry["col"],
                "NorTex": eff_entry["nor"],
                "RoughTex": eff_entry["rough"],
                "AOTex": eff_entry["ao"],
                "MetalTex": eff_entry["metal"],
                "DispTex": eff_entry["disp"],
            },
        )
        created.append(f"{mi_folder}/{mi_name}")

    # 1b. forged_gunmetal sleek dark metallic structural steel (Cycles-calibrated metallic 0.82!)
    bt_entry = imported["materials"].get(fg_spec["source_base_id"]) or imported["materials"].get(
        fg_spec.get("fallback_source_id", "brushed_titanium")
    )
    if bt_entry is not None:
        bt_spec = bt_entry["spec"]
        create_material_instance(
            mi_folder,
            fg_spec["mi_name"],
            tiered_master,
            scalars={
                "UseTriplanar": 1.0,
                "UVScale": 1.0,
                "AlbedoCalibration": float(fg_spec.get("albedo_cal", 0.74)),
                "PhysicalSizeM": float(fg_spec.get("physical_size_m", bt_spec.get("physical_size_m", 2.0))),
                "NormalStrength": float(fg_spec.get("normal_strength", 0.30)),
                "RoughBias": float(fg_spec["rough_bias"]),
                "RoughMin": float(fg_spec["rough_min"]),
                "RoughMax": float(fg_spec["rough_max"]),
                "MetallicScale": 1.0,
                "MetallicOverride": float(fg_spec["metallic_override"]),
                "Wealth": float(fg_spec.get("wealth", 0.78)),
                "Wear": float(fg_spec.get("wear", 0.18)),
                "SnowAmount": 0.0,
                "DustAmount": 0.04,
                "MossAmount": 0.0,
                "Wetness": 0.0,
                "DisplacementStrength": 0.0,
            },
            vectors={"PrimaryTint": fg_spec["tint"]},
            textures={
                "ColTex": bt_entry["col"],
                "NorTex": bt_entry["nor"],
                "RoughTex": bt_entry["rough"],
                "AOTex": bt_entry["ao"],
                "MetalTex": bt_entry["metal"],
                "DispTex": bt_entry["disp"],
            },
        )
        created.append(f"{mi_folder}/{fg_spec['mi_name']}")

    # 1c. Specialized architectural + calm SC ship interior + semantic interior/rug/fabric/leather/wood/stone MIs
    for rec in (*tables["specialized"], *tables["sc_ship_interior"], *tables["semantic_interior"]):
        src_entry = imported["materials"].get(rec["source"]) or imported["materials"].get(rec.get("fallback_source", ""))
        if src_entry is None:
            continue
        src_spec = src_entry["spec"]
        proc_key = rec.get("procedural_col_texture")
        col_tex = proc_textures.get(proc_key) if proc_key else None
        if col_tex is None:
            col_tex = src_entry["col"]
        create_material_instance(
            mi_folder,
            rec["name"],
            tiered_master,
            scalars={
                "UseTriplanar": 1.0,
                "UVScale": 1.0,
                "AlbedoCalibration": float(rec["albedo_cal"]),
                "PhysicalSizeM": float(rec.get("physical_size_m", src_spec.get("physical_size_m", 2.0))),
                "NormalStrength": float(rec["normal_str"]),
                "RoughBias": float(rec["rbias"]),
                "RoughMin": float(rec["rmin"]),
                "RoughMax": float(rec["rmax"]),
                "MetallicScale": 1.0,
                "MetallicOverride": float(rec["metallic"]),
                "Wealth": float(rec["wealth"]),
                "Wear": float(rec["wear"]),
                "SnowAmount": 0.0,
                "DustAmount": float(rec.get("dust", 0.05)),
                "MossAmount": float(rec.get("moss", 0.0)),
                "Wetness": 0.05 if float(rec.get("moss", 0.0)) > 0 else 0.0,
                "DisplacementStrength": 0.0,
            },
            vectors={"PrimaryTint": rec["tint"]},
            textures={
                "ColTex": col_tex,
                "NorTex": src_entry["nor"],
                "RoughTex": src_entry["rough"],
                "AOTex": src_entry["ao"],
                "MetalTex": src_entry["metal"],
                "DispTex": src_entry["disp"],
            },
        )
        created.append(f"{mi_folder}/{rec['name']}")

    # 2. Culture x Climate x Wealth Material Instances (with continuous 5-vector procedural weathering!)
    try:
        import upgrade_master_pbr_weathering as _weather_mod
        _weather_doc = _weather_mod.load_weathering_profiles()
    except Exception:
        _weather_mod = None
        _weather_doc = None

    for culture_name, (base_id, tint) in culture_base.items():
        entry = imported["materials"].get(base_id) or imported["materials"]["brushed_titanium"]
        spec = entry["spec"]
        rmin, rmax = spec.get("rough_clamp", [0.35, 0.95])
        is_metal = bool(spec.get("is_metal", False))
        metal_override = -1.0 if (is_metal and entry["metal"] is not None) else float(spec.get("default_metallic", 0.0))
        c_over = culture_overrides.get(culture_name, {})

        for clim_name, cdata in CLIMATE_PRESETS.items():
            for wealth_name, wdata in WEALTH_PRESETS.items():
                mi_name = f"MI_{culture_name}_{clim_name}_{wealth_name}"
                w_scalars: dict[str, float] = {}
                w_vectors: dict[str, tuple[float, float, float, float]] = {}
                if _weather_mod is not None and _weather_doc is not None:
                    w_scalars, w_vectors = _weather_mod.compute_culture_climate_wealth_scalars(
                        culture_name, clim_name, wealth_name, _weather_doc
                    )
                scalars = {
                    "UseTriplanar": 1.0,
                    "UVScale": 1.0,
                    "AlbedoCalibration": 0.74 if not is_metal else 0.78,
                    "PhysicalSizeM": min(float(spec.get("physical_size_m", 2.0)), 2.0),
                    "NormalStrength": min(float(spec.get("bump_default", 0.34)), 0.38),
                    "RoughBias": 0.0,
                    "RoughMin": float(rmin),
                    "RoughMax": float(rmax),
                    "MetallicScale": 1.0,
                    "MetallicOverride": metal_override,
                    **c_over,
                    **cdata["scalars"],
                    **wdata,
                    **w_scalars,
                }
                vectors = {"PrimaryTint": tint, **cdata["vectors"], **w_vectors}
                create_material_instance(
                    mi_folder,
                    mi_name,
                    tiered_master,
                    scalars=scalars,
                    vectors=vectors,
                    textures={
                        "ColTex": entry["col"],
                        "NorTex": entry["nor"],
                        "RoughTex": entry["rough"],
                        "AOTex": entry["ao"],
                        "MetalTex": entry["metal"],
                        "DispTex": entry["disp"],
                    },
                )
                created.append(f"{mi_folder}/{mi_name}")

    # 2b. Surface-domain PadTarmac (dark asphalt + crisp PAD 01 stencil markings directly on landing pad meshes!)
    pad_master = masters.get("pad_surface")
    if pad_master is not None:
        asphalt = imported["materials"]["asphalt_pad"]
        pad_decal = imported["decals"].get("scifi_pad_markings")
        create_material_instance(
            mi_folder,
            "MI_PBR_PadTarmac",
            pad_master,
            scalars={"AsphaltTile": 16.0, "MarkingStrength": 0.92},
            vectors={
                "AsphaltTint": (0.14, 0.145, 0.155, 1.0),
                "MarkingTint": (0.58, 0.52, 0.36, 1.0),
            },
            textures={
                "AsphaltColTex": asphalt["col"],
                "AsphaltNorTex": asphalt["nor"],
                "AsphaltRoughTex": asphalt["rough"],
                "PadMarkingTex": pad_decal,
            },
        )
        created.append(f"{mi_folder}/MI_PBR_PadTarmac")

    # 2c. Surface-domain SignagePlate & UrbanSignagePlate (illuminated 2K signage atlases directly on StaticMeshes)
    sign_master = masters.get("signage_surface")
    if sign_master is not None:
        sign_tex = imported["decals"].get("scifi_signage_atlas") or imported["decals"].get("decal_stencils")
        create_material_instance(
            mi_folder,
            "MI_PBR_SignagePlate",
            sign_master,
            scalars={"EmissiveBoost": 6.5},
            vectors={"Tint": (0.90, 0.92, 0.95, 1.0)},
            textures={"SignTex": sign_tex} if sign_tex is not None else None,
        )
        created.append(f"{mi_folder}/MI_PBR_SignagePlate")

        urban_sign_tex = imported["decals"].get("urban_storefront_signage") or sign_tex
        create_material_instance(
            mi_folder,
            "MI_PBR_UrbanSignagePlate",
            sign_master,
            scalars={"EmissiveBoost": 7.5},
            vectors={"Tint": (0.96, 0.96, 0.98, 1.0)},
            textures={"SignTex": urban_sign_tex} if urban_sign_tex is not None else None,
        )
        created.append(f"{mi_folder}/MI_PBR_UrbanSignagePlate")

    # 3. Deferred Decal Instances (for placed DecalActors)
    for decal_key, inst_name, rough in [
        ("scifi_pad_markings", "MI_Decal_SciFiPad01", 0.58),
        ("decal_grime_leaks", "MI_Decal_GrimeLeaks", 0.85),
        ("decal_stencils", "MI_Decal_Stencils", 0.65),
        ("scifi_signage_atlas", "MI_Decal_SciFiSignage", 0.52),
    ]:
        tex = imported["decals"].get(decal_key)
        if tex is not None:
            create_material_instance(
                mi_folder,
                inst_name,
                masters["decal"],
                scalars={"OpacityMultiplier": 1.0, "RoughnessOverride": rough},
                vectors={"UVScaleOffset": (1.0, 1.0, 0.0, 0.0), "TintColor": (1.0, 1.0, 1.0, 1.0)},
                textures={"DecalTex": tex},
            )
            created.append(f"{mi_folder}/{inst_name}")

    # 3b. Sci-Fi UI Display Screen Instances (direct UV atlas + 4x4 atlas tiles, daylight-calibrated emissive!)
    ui_master = masters.get("ui_screen")
    ui_tex = imported["decals"].get("ui_screens_atlas")
    if ui_master is not None:
        create_material_instance(
            mi_folder,
            "MI_UIScreen_AtlasDirect",
            ui_master,
            scalars={
                "TileX": 0.0,
                "TileY": 0.0,
                "GridCols": 1.0,
                "GridRows": 1.0,
                "ScanlineIntensity": 0.20,
                "ScanlineDensity": 180.0,
                "EmissiveBoost": 14.0,
                "Roughness": 0.12,
            },
            vectors={"Tint": (1.0, 1.0, 1.0, 1.0)},
            textures={"ScreenAtlasTex": ui_tex} if ui_tex is not None else None,
        )
        created.append(f"{mi_folder}/MI_UIScreen_AtlasDirect")
        for ui_name, tx, ty, tint in UI_SCREEN_PRESETS:
            create_material_instance(
                mi_folder,
                ui_name,
                ui_master,
                scalars={
                    "TileX": float(tx),
                    "TileY": float(ty),
                    "GridCols": 4.0,
                    "GridRows": 4.0,
                    "ScanlineIntensity": 0.22,
                    "ScanlineDensity": 240.0,
                    "EmissiveBoost": 14.0,
                    "Roughness": 0.14,
                },
                vectors={"Tint": tint},
                textures={"ScreenAtlasTex": ui_tex} if ui_tex is not None else None,
            )
            created.append(f"{mi_folder}/{ui_name}")

    # 4. Emissive Instances (loaded directly from material_spec.json, including MI_Emissive_Fluorescent5200K!)
    for ename, rgba, strength, rough, metal, base_scale in tables["emissives"]:
        create_material_instance(
            mi_folder,
            ename,
            masters["emissive"],
            scalars={
                "EmissiveStrength": strength,
                "Roughness": rough,
                "Metallic": metal,
                "BaseColorScale": base_scale,
            },
            vectors={"EmissiveColor": rgba},
        )
        created.append(f"{mi_folder}/{ename}")

    # 5. Translucent Reflective Glass & Water Instances (loaded directly from material_spec.json!)
    for gname, tint, rough, op, ior in tables["glasses"]:
        if gname == "MI_Glass_Clear":
            # Crisp low-glare clear glass for architectural panes & observation decks.
            create_material_instance(
                mi_folder,
                gname,
                masters["glass"],
                scalars={
                    "Roughness": 0.02,
                    "Specular": 0.45,
                    "Metallic": 0.0,
                    "BaseOpacity": 0.05,
                    "FresnelOpacity": 0.16,
                    "RefractionIOR": 1.02,
                },
                vectors={"GlassTint": (0.94, 0.97, 1.0, 1.0)},
            )
        else:
            create_material_instance(
                mi_folder,
                gname,
                masters["glass"],
                scalars={
                    "Roughness": rough,
                    "Specular": 0.85,
                    "Metallic": 0.05,
                    "BaseOpacity": op,
                    "FresnelOpacity": 0.62,
                    "RefractionIOR": ior,
                },
                vectors={"GlassTint": tint},
            )
        created.append(f"{mi_folder}/{gname}")

    # Dedicated crystal-clear aerospace cockpit canopy glass (zero murky tint, zero milky grazing glare,
    # zero lensing distortion in daylight & dusk).
    create_material_instance(
        mi_folder,
        "MI_Glass_CanopyClear",
        masters["glass"],
        scalars={
            "Roughness": 0.02,
            "Specular": 0.35,
            "Metallic": 0.0,
            "BaseOpacity": 0.04,
            "FresnelOpacity": 0.12,
            "RefractionIOR": 1.01,
        },
        vectors={"GlassTint": (0.96, 0.98, 1.0, 1.0)},
    )
    created.append(f"{mi_folder}/MI_Glass_CanopyClear")

    return created


def build_glass_materials(folder: str = ROOT_FOLDER, mi_folder: str = MI_FOLDER) -> list[str]:
    """Fast builder for ONLY M_SpaceGame_Glass and all glass Material Instances (including MI_Glass_CanopyClear)."""
    _require_unreal()
    tables = _load_spec_tables()
    glass_master = build_glass_master(folder)
    created: list[str] = []
    for gname, tint, rough, op, ior in tables["glasses"]:
        if gname == "MI_Glass_Clear":
            create_material_instance(
                mi_folder,
                gname,
                glass_master,
                scalars={
                    "Roughness": 0.02,
                    "Specular": 0.45,
                    "Metallic": 0.0,
                    "BaseOpacity": 0.05,
                    "FresnelOpacity": 0.16,
                    "RefractionIOR": 1.02,
                },
                vectors={"GlassTint": (0.94, 0.97, 1.0, 1.0)},
            )
        else:
            create_material_instance(
                mi_folder,
                gname,
                glass_master,
                scalars={
                    "Roughness": rough,
                    "Specular": 0.85,
                    "Metallic": 0.05,
                    "BaseOpacity": op,
                    "FresnelOpacity": 0.62,
                    "RefractionIOR": ior,
                },
                vectors={"GlassTint": tint},
            )
        created.append(f"{mi_folder}/{gname}")

    create_material_instance(
        mi_folder,
        "MI_Glass_CanopyClear",
        glass_master,
        scalars={
            "Roughness": 0.02,
            "Specular": 0.35,
            "Metallic": 0.0,
            "BaseOpacity": 0.04,
            "FresnelOpacity": 0.12,
            "RefractionIOR": 1.01,
        },
        vectors={"GlassTint": (0.96, 0.98, 1.0, 1.0)},
    )
    created.append(f"{mi_folder}/MI_Glass_CanopyClear")
    return created


def build_sc_ship_interior_instances(mi_folder: str = MI_FOLDER) -> list[str]:
    """Fast (< 2s) builder for ONLY the calm Star-Citizen Ship Interior MI_PBR_SCInt_* instances.

    Reuses the already-compiled M_SpaceGame_TieredMaster and already-imported interior_plaster /
    painted_steel textures (zero master shader recompilation, zero full PBR library re-import).
    """
    _require_unreal()
    master_path = f"{ROOT_FOLDER}/M_SpaceGame_TieredMaster"
    tiered_master = _assets().load_asset(master_path)
    if tiered_master is None:
        raise RuntimeError(f"Missing Tiered Master Material: {master_path}")

    needed_ids = {rec["source"] for rec in SC_SHIP_INTERIOR_RECIPES} | {
        rec["fallback_source"] for rec in SC_SHIP_INTERIOR_RECIPES if rec.get("fallback_source")
    }
    manifest = load_manifest() if MANIFEST_PATH.exists() else {"materials": {}}

    tex_sets: dict[str, dict[str, Any]] = {}
    for mat_id in sorted(needed_ids):
        prefix = f"T_PBR_{_pascal(mat_id)}"
        spec = manifest.get("materials", {}).get(mat_id, {})
        maps = spec.get("maps", {})

        def _load_or_import(suffix: str, map_key: str, kind: str):
            ap = f"{TEX_FOLDER}/{prefix}_{suffix}"
            if _assets().does_asset_exist(ap):
                loaded = _assets().load_asset(ap)
                if loaded is not None:
                    return loaded
            if map_key in maps:
                return import_texture(PBR_LIB_DIR / maps[map_key], TEX_FOLDER, f"{prefix}_{suffix}", kind)
            return None

        col = _load_or_import("Col", "col", "color")
        nor = _load_or_import("Nor", "nor_gl", "normal")
        rough = _load_or_import("Rough", "rough", "linear")
        if col is None or nor is None or rough is None:
            continue
        tex_sets[mat_id] = {
            "spec": spec,
            "col": col,
            "nor": nor,
            "rough": rough,
            "ao": _load_or_import("AO", "ao", "linear"),
            "metal": _load_or_import("Metal", "metal", "linear"),
            "disp": _load_or_import("Disp", "disp", "linear"),
        }

    created: list[str] = []
    for rec in SC_SHIP_INTERIOR_RECIPES:
        src_entry = tex_sets.get(rec["source"]) or tex_sets.get(rec.get("fallback_source", ""))
        if src_entry is None:
            raise RuntimeError(
                f"Missing smooth PBR texture set '{rec['source']}' (or fallback '{rec.get('fallback_source')}') for {rec['name']}"
            )
        create_material_instance(
            mi_folder,
            rec["name"],
            tiered_master,
            scalars={
                "UseTriplanar": 1.0,
                "UVScale": 1.0,
                "AlbedoCalibration": float(rec["albedo_cal"]),
                "PhysicalSizeM": float(rec["physical_size_m"]),
                "NormalStrength": float(rec["normal_str"]),
                "RoughBias": float(rec["rbias"]),
                "RoughMin": float(rec["rmin"]),
                "RoughMax": float(rec["rmax"]),
                "MetallicScale": 1.0,
                "MetallicOverride": float(rec["metallic"]),
                "Wealth": float(rec["wealth"]),
                "Wear": float(rec["wear"]),
                "SnowAmount": 0.0,
                "DustAmount": float(rec.get("dust", 0.0)),
                "MossAmount": float(rec["moss"]),
                "Wetness": 0.0,
                "DisplacementStrength": 0.0,
            },
            vectors={"PrimaryTint": rec["tint"]},
            textures={
                "ColTex": src_entry["col"],
                "NorTex": src_entry["nor"],
                "RoughTex": src_entry["rough"],
                "AOTex": src_entry["ao"],
                "MetalTex": src_entry["metal"],
                "DispTex": src_entry["disp"],
            },
        )
        created.append(f"{mi_folder}/{rec['name']}")
    return created


def build_all(emit_done: bool = True) -> dict[str, Any]:
    """Full UE5 import & Tiered Master Material + Material Instance build pipeline."""
    _require_unreal()
    manifest = load_manifest()
    imported = import_pbr_library(manifest)
    masters = {
        "tiered": build_tiered_master(imported, ROOT_FOLDER),
        "pad_surface": build_pad_surface_master(imported, ROOT_FOLDER),
        "signage_surface": build_signage_surface_master(imported, ROOT_FOLDER),
        "decal": build_decal_master(imported, ROOT_FOLDER),
        "ui_screen": build_ui_screen_master(imported, ROOT_FOLDER),
        "emissive": build_emissive_master(ROOT_FOLDER),
        "glass": build_glass_master(ROOT_FOLDER),
    }
    instances = build_all_instances(masters, imported, MI_FOLDER)
    summary = {
        "materials_imported": len(imported["materials"]),
        "decals_imported": len(imported["decals"]),
        "masters": [
            f"{ROOT_FOLDER}/M_SpaceGame_TieredMaster",
            f"{ROOT_FOLDER}/M_SpaceGame_PadSurface",
            f"{ROOT_FOLDER}/M_SpaceGame_SignageSurface",
            f"{ROOT_FOLDER}/M_SpaceGame_DecalMaster",
            f"{ROOT_FOLDER}/M_SpaceGame_UI_Screen",
            f"{ROOT_FOLDER}/M_SpaceGame_Emissive",
            f"{ROOT_FOLDER}/M_SpaceGame_Glass",
        ],
        "instances_created": len(instances),
    }
    unreal.log(f"[script] [SpaceGame TieredMaterials] Build complete: {json.dumps(summary)}")
    if emit_done:
        unreal.log("[script] done")
    return summary


if __name__ == "__main__":
    if unreal is not None:
        build_all()
    else:
        m = load_manifest()
        extra_decals = sum(
            1 for rel in ("decals/ui_screens_atlas.png", "decals/scifi_signage_atlas.png")
            if (PBR_LIB_DIR / rel).exists()
        )
        print(
            f"[tiered_materials] Dry check outside UE5: {len(m['materials'])} canonical PBR sets + 1 forged_gunmetal alias, "
            f"{len(m['decals'])} manifest decals + {extra_decals} shared UI/signage atlases, "
            f"{len(CULTURE_BASE_RECIPES) * len(CLIMATE_PRESETS) * len(WEALTH_PRESETS)} Culture x Climate x Wealth MIs, "
            f"{len(UI_SCREEN_PRESETS)} UI screen MIs, MaterialQualitySwitch (SM6 Epic / Metal SM5 <=8-sampler Low-Med) ready."
        )
