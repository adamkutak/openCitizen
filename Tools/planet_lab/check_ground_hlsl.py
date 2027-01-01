"""Compiles Tools/planet/country_ground.hlsl on its own with the engine's dxc, so that a slip costs seconds and not a turn.

On the Mac: python3 Tools/planet_lab/check_ground_hlsl.py > /tmp/x.hlsl writes the text as a whole pixel shader.
On the server: python3 check_ground_hlsl.py x.hlsl compiles such a text (no Unreal involved).
"""
import ctypes as C, os, re, sys
from pathlib import Path


def whole():
    root = Path(__file__).resolve().parents[2]
    builder = (root / "Tools/unreal/build_country_ground.py").read_text()
    content = (root / "Tools/unreal/build_content.py").read_text()
    scope = {}
    tile = re.search(r"^TILE_CM = .*$", content, re.M).group(0); exec(tile, scope)
    texts = {}
    for name in ("TONE_STRUCT_HLSL", "GROUND_CODE"):
        i = content.index(name + " = "); q = content.index('"""', i); e = content.index('"""', q + 3)
        texts[name] = content[q + 3:e]
        tail = content[i:q]
        if "f" in tail.split("=")[1]: texts[name] = texts[name].replace("{{", "{").replace("}}", "}")
    old = texts["GROUND_CODE"]
    way = old[old.index("float3 pathGrain=1.;"):old.index("// Beyond the last dunes")]
    way = "float upDot = level, isDesertWorld = Arid;\n" + way.replace("TGrassDSampler", "TRockDSampler") + "\ncolor = lerp(color,wayTone,wayWeight);\nlean = lean*(1.-.6*wayWeight)-rutSlope;\nrough = lerp(rough,.76,tracks);\n"
    text = texts["TONE_STRUCT_HLSL"] + (root / "Tools/planet/country_ground.hlsl").read_text().replace("#include_way", way).replace("#include_running", (root / "Tools/planet/running_water.hlsl").read_text()).replace("#include_crowns", (root / "Tools/planet/far_crowns.hlsl").read_text()).replace("#include_stood", (root / "Tools/planet/stood_crowns.hlsl").read_text()).replace("#include_tufts", (root / "Tools/planet/far_tufts.hlsl").read_text()).replace("#include_grain", (root / "Tools/planet/field_grain.hlsl").read_text())
    text = re.sub(r"\bTILE_CM\b", str(scope["TILE_CM"]), text)
    pictures = re.findall(r'picture\("(T\w+)"', builder) + ["T%s%s" % (k, t) for k in ("Rock", "Stones", "Sand", "Plants", "Litter", "Soil", "Snow") for t in "DNA"] + ["TDetailOld", "TCountryOld", "TLayersOld", "TWayfield", "TTrackBed"]
    head = "#define GRASS_TARGET .1,.1,.05\nstatic const struct { float GameTime; } View = { 1. };\nstatic const struct { float4 ViewSizeAndInvSize; float4x4 ViewToClip; float4 AtmosphereLightDirection[2]; } ResolvedView = { float4(1920.,1080.,0.,0.), (float4x4)1., { float4(0.,0.,1.,0.), float4(0.,0.,1.,0.) } };\nstruct FDFVector3 { float3 High, Low; };\nstruct FMaterialPixelParameters { float4 SvPosition; float3 CameraVector; };\nfloat3 GetTranslatedWorldPosition(FMaterialPixelParameters p) { return p.CameraVector*100.; }\nfloat3 GetPositionPrimitiveSpace(FMaterialPixelParameters p) { return p.SvPosition.xyz; }\n"
    head += "float4 Texture2DSample(Texture2D t, SamplerState s, float2 u) { return t.Sample(s,u); }\nfloat4 Texture2DSampleLevel(Texture2D t, SamplerState s, float2 u, float l) { return t.SampleLevel(s,u,l); }\n"
    head += "float4 Texture2DSampleGrad(Texture2D t, SamplerState s, float2 u, float2 x, float2 y) { return t.SampleGrad(s,u,x,y); }\n"
    for p in dict.fromkeys(pictures): head += f"Texture2D {p}; SamplerState {p}Sampler;\n"
    head += "cbuffer C { float2 UV0, UV1, UV2, UV3; float3 VN; float4 W; float WA, ClosedWoods, NearRound, Texels, CountryTexels, Probe, Running, Humus, FarGrain, FloorGrain, StandOn, Blend, TexelsOld, CountryTexelsOld, Arid, TileM, GridW, Dist; float4 East, North, Up, AxisU, AxisV, Grid, Reach, FieldTone, FarTone, FarFlat, NearTone, FarShape, CrownLight, FarMix, FarTuft, FieldGrain, GrainHue, FieldLight, Cures, TuftLow, TuftHigh, OldWindow, StandGrid, FieldGrid, PatchOffsetM, WayLocal, WayForward, WayAcross, WP, SurfaceWater, SurfaceState; };\n"
    head += "float3 Ground(FMaterialPixelParameters Parameters, out float3 Normal, out float Rough, out float3 Emissive, out float AO, out float SpecularLevel)\n{\n"
    return head + text + "\n}\nfloat4 main(float4 at : SV_Position) : SV_Target { FMaterialPixelParameters p; p.SvPosition = at; p.CameraVector = at.xyz; float3 n, e; float r, a, s; float3 c = Ground(p,n,r,e,a,s); return float4(c+n+e,r+a+s); }\n"


def compile_text(path):
    lib = C.CDLL(os.path.expanduser("~/UnrealEngine/Engine/Binaries/ThirdParty/ShaderConductor/Linux/x86_64-unknown-linux-gnu/libdxcompiler.so"))
    import uuid
    guid = lambda t: (C.c_ubyte * 16).from_buffer_copy(uuid.UUID(t).bytes_le)
    made = C.c_void_p()
    rc = lib.DxcCreateInstance(guid("73e22d93-e6ce-47f3-b5bf-f0664f39c1b0"), guid("228B4687-5A6A-4730-900C-9702B2203F54"), C.byref(made))
    assert rc == 0 and made.value, hex(rc & 0xffffffff)
    def call(thing, slot, *args):
        table = C.cast(C.cast(thing, C.POINTER(C.c_void_p))[0], C.POINTER(C.c_void_p))
        return C.CFUNCTYPE(C.c_int32, C.c_void_p, *[type(a) for a in args])(table[slot])(thing, *args)
    text = open(path, "rb").read()
    class Buffer(C.Structure): _fields_ = [("p", C.c_char_p), ("n", C.c_size_t), ("code", C.c_uint32)]
    words = ["-spirv", "-fspv-target-env=vulkan1.3", "-T", "ps_6_6", "-E", "main", "-HV", "2021", "-Wno-conversion"]
    wide = (C.c_wchar_p * len(words))(*words)
    result, buffer = C.c_void_p(), Buffer(text, len(text), 65001)
    rc = call(made, 3, C.cast(C.pointer(buffer), C.c_void_p), C.cast(wide, C.c_void_p), C.c_uint32(len(words)), C.c_void_p(), C.cast(guid("58346CDA-DDE7-4497-9461-6F87AF5E0659"), C.c_void_p), C.cast(C.pointer(result), C.c_void_p))
    status, blob = C.c_int32(), C.c_void_p()
    call(result, 3, C.cast(C.pointer(status), C.c_void_p)); call(result, 5, C.cast(C.pointer(blob), C.c_void_p))
    table = C.cast(C.cast(blob, C.POINTER(C.c_void_p))[0], C.POINTER(C.c_void_p))
    said = C.string_at(C.CFUNCTYPE(C.c_void_p, C.c_void_p)(table[3])(blob), C.CFUNCTYPE(C.c_size_t, C.c_void_p)(table[4])(blob)).decode(errors="replace")
    print(said[:4000]); print("OK" if rc == 0 and status.value >= 0 else "FAILED")


if len(sys.argv) > 1: compile_text(sys.argv[1])
else: sys.stdout.write(whole())
