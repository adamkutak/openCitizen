"""Writes the two sea shaders of build_country_sea.py as whole pixel shaders, near.hlsl and orbit.hlsl, and the waves' vertex shader shape.hlsl, into a folder.

The builder needs no engine for its texts, so the engine's Python module is replaced by one that answers anything.
"""
import os
import sys
from pathlib import Path

sys.dont_write_bytecode = True


class Any:
    __path__, __spec__ = [], None
    def __getattr__(self, name): return Any()
    def __call__(self, *args, **kw): return Any()
    def __fspath__(self): return "/tmp"


sys.modules["unreal"] = Any()
_join = os.path.join
os.path.join = lambda *parts: _join(*[os.fspath(p) for p in parts])
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "unreal"))
import build_country_sea as sea

AXES = "float2 AxisEast, AxisNorth, AxisPole; float Sounding, BasinDepth, SeaRadiusKm, IceLine, Dist, Fresh, BedStep; float3 VN; float4 BasinColor, ShelfColor;"
NEAR = "float3 CamVec, SeaScattering, SeaAbsorption, DeepColor, ShallowColor, WindSea; float2 Drift; float Time, WaterDepth, LavaOcean, SlopeFilter, ShelfBlend;"

WAVES = "float3 P1, SeaShare, SeaSwallow, " + ", ".join(sea.WAVES) + "; float4 SeaCloudy, SeaTall, SurfaceWater, SurfaceState;"
PICTURES = "".join(f"Texture3D {n}; SamplerState {n}Sampler;\n" for n in sea.LOOPS) + "Texture2D Lace; SamplerState LaceSampler;\n"


def whole(code, inputs, outs):
    head = "#define GRASS_TARGET .1,.1,.05\nstruct FDFVector3 { float3 High, Low; };\nstruct FMaterialPixelParameters { float4 SvPosition; FDFVector3 AbsoluteWorldPosition; };\nstruct FSun { float4 AtmosphereLightDirection[2]; }; cbuffer SunNow { FSun ResolvedView; };\n"
    head += f"#define TILE_CM {sea.content.TILE_CM}\nstatic FMaterialPixelParameters Parameters;\nfloat3 GetPositionPrimitiveSpace(FMaterialPixelParameters p) {{ return p.SvPosition.xyz; }}\n"
    head += f"cbuffer C {{ {AXES} {inputs} }};\n" + (PICTURES if "P1" in inputs else "")
    head += "float3 Water(" + ", ".join(f"out {kind} {name}" for name, kind in outs) + ")\n{\n"
    names = [name for name, _ in outs]
    tail = "\n}\nfloat4 main(float4 at : SV_Position) : SV_Target\n{\n" + "".join(f"{kind} {name};\n" for name, kind in outs)
    return head + code + tail + f"float3 c = Water({', '.join(names)});\nreturn float4(c," + "+".join(f"dot({n},1.)" for n in names) + ");\n}\n"


to = Path(sys.argv[1])
(to / "near.hlsl").write_text(whole(sea.sea_code(), NEAR + WAVES, [("BaseCol", "float3"), ("Rough", "float"), ("Opacity", "float"), ("Emissive", "float3"),
                                                          ("Scatter", "float3"), ("Absorb", "float3"), ("Reflectivity", "float"), ("BodyPhase", "float"), ("BedLight", "float3")]))
(to / "orbit.hlsl").write_text(whole(sea.orbit_code(), "", [("Rough", "float"), ("SurfaceNormal", "float3")]))
shape = whole(sea.shape_code(), "float3 WindSea; float2 Drift; float Time, LavaOcean;" + WAVES, [])
shape = shape.replace("return float4(c,);", "return float4(c,1.);")     # (as a pixel shader too: the same language)
(to / "shape.hlsl").write_text(shape)
