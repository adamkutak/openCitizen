"""Builds /Game/Planet/M_Cloudscape, the cloud material that reads a planet's weather map (SpaceCloudscape.cpp makes the map and
the noise volumes at start-up, so there are no textures to import). The shader text is in Tools/sky, shared with the offline renderer.
M_CloudForm is the same with the newer detail and march (cloudform_*.hlsl); M_CloudLight, M_NightAir and M_StarsNight come with it.
One run makes all five (--form: all but the first); M_Cloudscape stays for comparison (-PriorCloudForm).
M_Circulation stays as it is, for comparison (-PriorSky).
"""

from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from build_content import EDIT, expr, material_asset, connect_property, connect, custom_node, finish, GIANT_CODE  # noqa: E402

FRAME = r"""
#define SKY_VOLUME(T, uv, lod) Texture3DSampleLevel(T, T##Sampler, uv, lod)
#define SKY_CUBE(T, uv, lod) TextureCubeSampleLevel(T, T##Sampler, uv, lod)
// The translated frame of the view, or of the cloud shadow: absolute positions lose their low bits on distant planets.
float3 Centre = ResolvedView.SkyPlanetTranslatedWorldCenterAndViewHeight.xyz;
bool bSky = ResolvedView.SkyPlanetTranslatedWorldCenterAndViewHeight.w > 0.;
float3 PlaceM = (bSky ? Parameters.WorldPosition_CamRelative - Centre : RelativeCm) * float3(.01, -.01, .01);
float3 EyeM = (bSky ? ResolvedView.TranslatedWorldCameraOrigin - Centre : CameraRelativeCm) * float3(.01, -.01, .01);
float LightM = max(0., MaterialExpressionVolumeSampleShadowSampleDistance(Parameters) * .01);
#if SHADER_SHADOW_PS
// For the shade on the land the engine counts from the top of the whole layer: taken as a light ray's length, that blurred every low cloud away.
if (LandShade > .5) LightM = 300.;
#endif
float2 MapTurn;
sincos(AirTime * WindMps / max(1000., SeaM), MapTurn.y, MapTurn.x);
"""
SUN = r"""
float3 SunDir = ResolvedView.AtmosphereLightDirection[0].xyz * float3(1., -1., 1.);
float Extinction;
"""

# The light volume of the great storm (SpaceCloudscape.cpp, Kindle): how much cloud the sunlight has passed on its way to each place round the
# storm, drawn into the tiles of one picture, a few heights a frame. A light sample at a negative distance asks for it (patch_cloud_steps.py).
# Fixed to the storm, not to the view, so nothing swims when the viewer flies. exp(-.1 depth) is kept: it blends well at the edges of clouds.
PLACE = r"""
float3 LightC = LightMid.xyz, LightE = normalize(cross(float3(0., 0., 1.), LightC)), LightN = cross(LightC, LightE);
"""
ASK = r"""
float Ask = MaterialExpressionVolumeSampleShadowSampleDistance(Parameters);
if (Ask < 0.)
{
    float4 None = float4(0., 0., 0., 0.);
    if (LightGrid.w < .5) return None;
    float Far = length(PlaceM);
    float3 Way = PlaceM / Far;
    Way = float3(Way.x * MapTurn.x + Way.y * MapTurn.y, Way.y * MapTurn.x - Way.x * MapTurn.y, Way.z);
""" + PLACE + r"""
    float3 In = float3(float2(dot(Way, LightE), dot(Way, LightN)) * SeaM / LightSpanM * .5 + .5, (Far - SeaM) / LightTopM);
    if (dot(Way, LightC) < .5 || any(abs(In.xy - .5) > .49)) return None;
    if (In.z >= 1.) return float4(8., 0., 0., 0.);
    float Level = clamp(In.z * LightGrid.y - .5, 0., LightGrid.y - 1.001), Under = floor(Level);
    float2 Spot = clamp(In.xy * LightGrid.x, .5, LightGrid.x - .5);
    float2 Whole = LightGrid.x * float2(LightGrid.z, ceil(LightGrid.y / LightGrid.z));
    float2 T0 = float2(fmod(Under, LightGrid.z), floor(Under / LightGrid.z)), T1 = float2(fmod(Under + 1., LightGrid.z), floor((Under + 1.) / LightGrid.z));
    float Kept = lerp(Texture2DSampleLevel(LightMap, LightMapSampler, (T0 * LightGrid.x + Spot) / Whole, 0.).r,
        Texture2DSampleLevel(LightMap, LightMapSampler, (T1 * LightGrid.x + Spot) / Whole, 0.).r, Level - Under);
    return float4(8. - 10. * log(clamp(Kept, 1.e-6, 1.)), 0., 0., 0.);
}
"""

# The sky light is gathered over many frames: a flash caught in it would go on lighting the land for seconds, without a shadow.
# The sun behind thin cloud is a blaze in the sky's picture, and that light has no direction left: it falls through every crown (GlareInSky: 1 all of it, 0 no more than 35 degrees off).
STILL = """
Glow *= 1. - ResolvedView.RealTimeReflectionCapture * (1. - FlashInSky);
float Blaze = .4375 / (12.566 * pow(max(1.e-4, 1.5625 - 1.5 * dot(normalize(PlaceM - EyeM), SunDir)), 1.5));
CloudAlbedo *= lerp(1., min(1., .18 / Blaze), ResolvedView.RealTimeReflectionCapture * (1. - GlareInSky));"""

SCALARS = {
    "SeaM": 1000000., "WindMps": 13., "CloudBaseM": 1700., "CloudFairM": 1150., "CloudTowerM": 7600., "CloudTopM": 11500., "IceM": 8900.,
    "ShaftOn": 1., "StormOverride": 0., "CoverScale": 1., "PixelRad": .0013, "CloudErode": .42, "CloudEdge": 4.5, "CloudThick": .035,
    "CloudIce": .0011, "RainThick": .0008, "SkyFoot": .45, "StrideM": 6.75, "StrideRad": .0027, "ShaftTopM": 2200., "ShaftFootM": 0., "DustOn": 0.,
    "MistTopM": 0., "MistThick": 0., "SkyWide": 0.,
    # 1 if this engine has Tools/engine/patch_cloud_steps.py: the game then marches with steps that grow with distance.
    "SpacedMarch": 0.,
    # Clear air is told in metres per missing part of cover; 0 tells nothing (cloudform_weather.hlsl).
    "ClearM": 400.,
    # Above 0 while a finer weather map takes over from a rough one, in steps of its size.
    "MapSoft": 0.,
    # 1: clouds shade the land under them.
    "LandShade": 1.,
    # The ice sheet that spreads out over storm towers, per metre.
    "AnvilThick": .003,
    "AirAhead": 0.,
    "FlashInSky": 0.,
    "GlareInSky": 1., "PaleMist": 0.,
    # 1: small clouds under the ice of the great storm lie in its shade (cloudform_density.hlsl, at the end).
    "ShieldShade": 1.,
    "WhirlForm": 0.,
    # 1: on the rim of the globe the ice sheet is spread over two pixels in height, where it broke into dashes.
    "RimSoft": 0.,
    # 1: the great tower and its shelf are heaped up of heads, where they were a flat dark slab.
    "TowerForm": 0.,
}
VECTORS = {"PlanetCenter": (0., 0., 0.), "PlanetCenterLow": (0., 0., 0.), "ShowerCentre": (0., 0., 0.), "FlashA": (0., 0., 0.), "FlashB": (0., 0., 0.), "FlashDeep": (0., 0., 0.), "Hero": (0., 0., 0.), "Cyclone": (0., 0., 0.),
           "CloudTint": (1., 1., 1.), "ShaftTint": (.90, .92, .94)}


def light_material(code):
    """M_CloudLight draws the volume: the same weather and density as the clouds, summed along the way to the sun."""
    material, path = material_asset("/Game/Planet", "M_CloudLight", fresh=True)
    material.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    material.set_editor_property("disable_depth_test", True)
    sources = []
    uv = expr(material, unreal.MaterialExpressionTextureCoordinate, -900, -300)
    sources.append(("UV", uv, "", "float2"))
    for i, (name, value) in enumerate({**SCALARS, "AirTime": 0., "LightSpanM": 40000., "LightTopM": 17000., "LightReachM": 4500., "Opacity": 1.}.items()):
        node = expr(material, unreal.MaterialExpressionScalarParameter, -1200, i * 80)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", value)
        sources.append((name, node, "", "float"))
    for i, (name, value) in enumerate({**VECTORS, "EyeAt": (0., 0., 1000000.), "SunAt": (0., 0., 1.), "LightMid": (1., 0., 0.), "LightGrid": (384., 96., 12.)}.items()):
        if name.startswith("PlanetCenter"):
            continue
        node = expr(material, unreal.MaterialExpressionVectorParameter, -1500, i * 180)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", unreal.LinearColor(*value, 0.))
        sources.append((name, node, "RGBA" if name == "LightGrid" else "", "float4" if name == "LightGrid" else "float3"))
    for i, (name, default) in enumerate((("WeatherMap", "/Engine/EngineResources/DefaultTextureCube"), ("ShapeMap", "/Game/Planet/Weather/T_Cloud_Billow"),
                                         ("DetailMap", "/Game/Planet/Weather/T_Cloud_Erosion"), ("PlainMap", "/Game/Planet/Weather/T_Cloud_Erosion"))):
        node = expr(material, unreal.MaterialExpressionTextureObjectParameter, -900, -1200 + i * 220)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("texture", unreal.load_asset(default))
        node.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if name == "WeatherMap" else unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
        sources.append((name, node, "", "TextureCube" if name == "WeatherMap" else "Texture3D"))
    kinds = unreal.CustomMaterialOutputType
    drawn = custom_node(material, light_code(code, [(n, k) for n, _, _, k in sources]), kinds.CMOT_FLOAT1, [s[:3] for s in sources], -300, 0)
    connect_property(drawn, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    connect_property(next(s[1] for s in sources if s[0] == "Opacity"), "", unreal.MaterialProperty.MP_OPACITY)
    finish(material, path)
    unreal.log(f"[Weather] Saved {path}")


def night_material():
    """M_NightAir: airglow and aurora over the night side, seen from high up (SpaceNightAir.cpp hangs it before the eye). M_StarsNight: the
    dome of stars with the same light in it, for the view from below, where clouds must hide it. M_Stars itself stays as it is."""
    material, path = material_asset("/Game/Planet", "M_NightAir", fresh=True)
    material.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
    material.set_editor_property("two_sided", True)
    material.set_editor_property("disable_depth_test", True)
    material.set_editor_property("use_translucency_vertex_fog", False)
    connect_property(night_light(material, True), "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    finish(material, path)
    unreal.log(f"[Weather] Saved {path}")

    dome = "/Game/Planet/M_StarsNight"
    if unreal.EditorAssetLibrary.does_asset_exist(dome):
        unreal.EditorAssetLibrary.delete_asset(dome)
    stars = unreal.EditorAssetLibrary.duplicate_asset("/Game/Space/M_Stars", dome)
    if not isinstance(stars, unreal.Material):
        raise RuntimeError("the star dome could not be copied")
    drawn = EDIT.get_material_property_input_node(stars, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    out = EDIT.get_material_property_input_node_output_name(stars, unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    if not drawn:
        raise RuntimeError("the star dome has no light of its own")
    both = expr(stars, unreal.MaterialExpressionAdd, 400, 0)
    connect(drawn, "" if out in ("None", "return") else out, both, "A")
    connect(night_light(stars, False), "", both, "B")
    connect_property(both, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    finish(stars, dome)
    unreal.log(f"[Weather] Saved {dome}")


def giant_material():
    """M_GiantNight: the giant with rings as M_Giant has it, but carrying its own sunlight times Dim (SpaceSky.cpp). By night the sun's lamp is
    all but out for the eye on the ground: only the haze round the giant's edge was left, a thousand times too bright, and it burned white."""
    material, path = material_asset("/Game/Planet", "M_GiantNight", fresh=True)
    material.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    middle = expr(material, unreal.MaterialExpressionSubtract, -900, 700)
    connect(expr(material, unreal.MaterialExpressionWorldPosition, -1200, 650), "", middle, "A")
    connect(expr(material, unreal.MaterialExpressionObjectPositionWS, -1200, 780), "", middle, "B")
    sources = [("UV", expr(material, unreal.MaterialExpressionTextureCoordinate, -900, 0), ""), ("Rel", middle, ""),
               ("N", expr(material, unreal.MaterialExpressionVertexNormalWS, -900, 850), ""), ("V", expr(material, unreal.MaterialExpressionCameraVectorWS, -900, 950), "")]
    for i, (name, asset) in enumerate((("TGiant", "/Game/Space/T_Giant"), ("TRing", "/Game/Space/T_Ring"))):
        node = expr(material, unreal.MaterialExpressionTextureObject, -900, 150 + 100 * i)
        node.set_editor_property("texture", unreal.load_asset(asset))
        node.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if node.get_editor_property("texture").get_editor_property("srgb")
                                 else unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        sources.append((name, node, ""))
    for i, (name, value) in enumerate((("Radius", 6.4e8), ("Dim", 1.), ("SunLux", 100000.))):
        node = expr(material, unreal.MaterialExpressionScalarParameter, -900, 350 + 80 * i)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", value)
        sources.append((name, node, ""))
    for i, (name, value) in enumerate((("Sun", (1., 0., 0., 0.)), ("Axis", (0., 0., 1., 0.)))):
        node = expr(material, unreal.MaterialExpressionVectorParameter, -1200, 350 + 180 * i)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", unreal.LinearColor(*value))
        sources.append((name, node, ""))
    code = GIANT_CODE.rstrip()
    last = "return c * (1.0 - 0.35 * edge);"
    if not code.endswith(last) or "Haze = " not in code:
        raise RuntimeError("the giant's shader in build_content.py has changed: look at giant_material")
    code = code[:-len(last)].replace("Haze = ", "float3 Haze = ").replace("Brightness", "1.0")
    code += "return (c * (1.0 - 0.35 * edge) * saturate(dot(normalize(N), s)) * SunLux / 3.14159 + Haze) * Dim;"
    connect_property(custom_node(material, code, unreal.CustomMaterialOutputType.CMOT_FLOAT3, sources, -300, 100), "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    finish(material, path)
    unreal.log(f"[Weather] Saved {path}")


def night_light(material, before):
    """The node that draws the light; before: in front of the scene, so it asks how far off that is."""
    toward = expr(material, unreal.MaterialExpressionCameraVectorWS, -900, 1200)
    sources = [("Toward", toward, "")]
    if before:
        sources.append(("Depth", expr(material, unreal.MaterialExpressionSceneDepth, -900, 1300), ""))
    for i, (name, value, out) in enumerate((("EyeKm", (0., 0., 1000., 640.), "RGBA"), ("SunDir", (0., 0., 1., 0.), ""), ("Pole", (0., 0., 1., 0.), ""), ("Lights", (0., 0., 0., .5), "RGBA"),
                                            ("Layer", (62., 2.6, 70., 26.), "RGBA"), ("GlowTint", (.42, .90, .36, 0.), ""), ("FireTint", (.17, 1., .43, 0.), ""), ("CrownTint", (.62, .12, .38, 0.), ""))):
        node = expr(material, unreal.MaterialExpressionVectorParameter, -1200, 1200 + i * 180)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", unreal.LinearColor(*value))
        sources.append(({"EyeKm": "Eye"}.get(name, name), node, out))
    noise = expr(material, unreal.MaterialExpressionTextureObjectParameter, -900, 1000)
    noise.set_editor_property("parameter_name", "ShapeMap")
    noise.set_editor_property("texture", unreal.load_asset("/Game/Planet/Weather/T_Cloud_Billow"))
    noise.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
    sources.append(("ShapeMap", noise, ""))
    code = NIGHT.replace("FAR", "Depth / max(dot(Ray, ResolvedView.ViewForward), .05) * 1.e-5" if before else "1.e9") + (HERE.parent / "sky" / "night_air.hlsl").read_text()
    # (From below it shines through the whole depth of the air, which near the horizon lets little of it by.)
    code += "\nreturn Glow;" if before else "\nreturn Glow * exp(-.16 / (max(dot(Ray, normalize(EyeKm)), 0.) + .05));"
    return custom_node(material, code, unreal.CustomMaterialOutputType.CMOT_FLOAT3, sources, -300, 1200)


NIGHT = r"""
#define SKY_VOLUME(T, uv, lod) Texture3DSampleLevel(T, T##Sampler, uv, lod)
float3 Ray = -normalize(Toward), EyeKm = Eye.xyz;
float SeaKm = Eye.w, DepthKm = FAR;
float Jitter = InterleavedGradientNoise(Parameters.SvPosition.xy, ResolvedView.StateFrameIndexMod8);
"""


def light_code(code, given):
    """The shared text wants names, not a frame: they come in as arguments of two functions."""
    def both(word):
        return ", ".join(f"{k} {n}, SamplerState {n}Sampler" if k.startswith("Texture") else f"{k} {n}" for n, k in given) if word else \
            ", ".join(f"{n}, {n}Sampler" if k.startswith("Texture") else n for n, k in given)
    maps = "#define SKY_VOLUME(T, uv, lod) Texture3DSampleLevel(T, T##Sampler, uv, lod)\n#define SKY_CUBE(T, uv, lod) TextureCubeSampleLevel(T, T##Sampler, uv, lod)\n"
    frame = "float3 PlaceM, float3 EyeM, float LightM, float2 MapTurn, float3 SunDir, "
    return (maps + "struct FLit\n{\nfloat4 Weather(" + frame + both(True) + ")\n{\nfloat4 Found;\n" + code["weather"] + "\nreturn Found;\n}\n"
            + "float Density(" + frame + "float4 Found, " + both(True) + ")\n{\nfloat Extinction; float3 CloudAlbedo; float SkyOpen; float3 Glow;\n" + code["density"] + "\nreturn Extinction;\n}\n};\n"
            + LIGHT.replace("GIVEN", both(False)))


LIGHT = PLACE + r"""
FLit Lit;
float2 Pixel = UV * LightGrid.x * float2(LightGrid.z, ceil(LightGrid.y / LightGrid.z)), Tile = floor(Pixel / LightGrid.x);
float3 In = float3(frac(Pixel / LightGrid.x) * 2. - 1., (Tile.x + Tile.y * LightGrid.z + .5) / LightGrid.y);
float2 Off = In.xy * LightSpanM / SeaM;
float3 Way = normalize(LightC * sqrt(max(0., 1. - dot(Off, Off))) + LightE * Off.x + LightN * Off.y);
float2 MapTurn;
sincos(AirTime * WindMps / max(1000., SeaM), MapTurn.y, MapTurn.x);
Way = float3(Way.x * MapTurn.x - Way.y * MapTurn.y, Way.y * MapTurn.x + Way.x * MapTurn.y, Way.z);
float3 From = Way * (SeaM + In.z * LightTopM);
float Depth = 0.;
for (int i = 0; i < 12; ++i)
{
    float A = i / 12., B = (i + 1) / 12.;
    A *= A; B *= B;
    // (No finer detail than a cell of the volume can hold.)
    float Along = LightReachM * .5 * (A + B), LightM = max(Along, 1.);
    float3 At = From + SunAt * Along;
    float4 Found = Lit.Weather(At, EyeAt, LightM, MapTurn, SunAt, GIVEN);
    if (Found.x > 0.) Depth += Lit.Density(At, EyeAt, LightM, MapTurn, SunAt, Found, GIVEN) * (B - A) * LightReachM;
}
return exp(-.1 * Depth);
"""


KEPT = {}


def keep_all(root):
    """Engine shaders and cloud materials belong together: when this job fails half way, all of them go back to what they were."""
    content = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_content_dir())) / "Planet"
    files = [root / "Engine/Shaders" / f for f in ("Private/VolumetricCloud.usf", "Private/VolumetricRenderTarget.usf", "Private/SkyAtmosphere.usf", "Shared/SpaceGameClouds.h")]
    KEPT.update({f: f.read_bytes() for f in files + sorted(content.glob("M_Cloud*.u*")) + sorted(content.glob("M_StarsNight.u*")) + sorted(content.glob("M_NightAir.u*")) if f.exists()})


def main():
    try:
        work()
    except BaseException:
        for f, was in KEPT.items():
            if not f.exists() or f.read_bytes() != was:
                f.write_bytes(was)
                unreal.log_warning(f"[Weather] put back {f}")
        raise


def work():
    if "--patch-engine" in sys.argv:
        # Our own change to one shader of this engine (kept beside it as .orig, --undo takes it back). The cook that follows compiles it.
        import subprocess
        root = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.engine_dir())).parent
        keep_all(root)
        done = subprocess.run(["python3", str(HERE.parent / "engine" / "patch_cloud_steps.py"), str(root), "--again"], capture_output=True, text=True)
        unreal.log(f"[Weather] {done.stdout.strip()} {done.stderr.strip()}")
        if done.returncode:
            raise RuntimeError("the cloud march could not be patched")
    shader = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.engine_dir())) / "Shaders/Private/VolumetricCloud.usf"
    SCALARS["SpacedMarch"] = 1. if "SpacedMarch" in shader.read_text() else 0.
    unreal.log(f"[Weather] spaced march {SCALARS['SpacedMarch']:.0f}")
    # The whole sky is one job: the plain clouds, then the storm form with its light, the night air and the stars. (--form: only the second part.)
    if "--form" not in sys.argv:
        build(False)
    build(True)


def build(form):
    if form:
        SCALARS.update(StrideM=2., StrideRad=.0009)  # its march steps finely enough to show finer noise
    code = {name: (HERE.parent / "sky" / f"{'cloudform' if form else 'cloud'}_{name}.hlsl").read_text() for name in ("weather", "density")}
    material, path = material_asset("/Game/Planet", "M_CloudForm" if form else "M_Cloudscape", fresh=True)
    material.set_editor_property("material_domain", unreal.MaterialDomain.MD_VOLUME)
    material.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)

    nodes = {}
    for i, (name, value) in enumerate(SCALARS.items()):
        node = expr(material, unreal.MaterialExpressionScalarParameter, -1000, i * 90)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", value)
        nodes[name] = node
    for i, (name, value) in enumerate(VECTORS.items()):
        node = expr(material, unreal.MaterialExpressionVectorParameter, -1300, i * 200)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("default_value", unreal.LinearColor(*value, 1.))
        nodes[name] = node
    # Stand-ins of the right kind, replaced at start-up.
    for i, (name, default, kind) in enumerate((
            ("WeatherMap", "/Engine/EngineResources/DefaultTextureCube", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR),
            ("ShapeMap", "/Game/Planet/Weather/T_Cloud_Billow", unreal.MaterialSamplerType.SAMPLERTYPE_MASKS),
            ("DetailMap", "/Game/Planet/Weather/T_Cloud_Erosion", unreal.MaterialSamplerType.SAMPLERTYPE_MASKS),
            *([("PlainMap", "/Game/Planet/Weather/T_Cloud_Erosion", unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)] if form else []))):
        texture = unreal.load_asset(default)
        if texture is None:
            raise RuntimeError(f"missing {default}")
        node = expr(material, unreal.MaterialExpressionTextureObjectParameter, -700, -900 + i * 220)
        node.set_editor_property("parameter_name", name)
        node.set_editor_property("texture", texture)
        node.set_editor_property("sampler_type", kind)
        nodes[name] = node
    if form:
        light_material(code)
        night_material()
        giant_material()
        for i, (name, value) in enumerate((("LightSpanM", 40000.), ("LightTopM", 17000.))):
            nodes[name] = expr(material, unreal.MaterialExpressionScalarParameter, -1000, -1500 + i * 90)
            nodes[name].set_editor_property("parameter_name", name)
            nodes[name].set_editor_property("default_value", value)
        # LightGrid: cells across, levels, tiles in a row, and whether the volume is there.
        for i, (name, value) in enumerate((("LightMid", (1., 0., 0., 0.)), ("LightGrid", (384., 96., 12., 0.)))):
            nodes[name] = expr(material, unreal.MaterialExpressionVectorParameter, -1300, -1500 + i * 200)
            nodes[name].set_editor_property("parameter_name", name)
            nodes[name].set_editor_property("default_value", unreal.LinearColor(*value))
        nodes["LightMap"] = expr(material, unreal.MaterialExpressionTextureObjectParameter, -700, -1500)
        nodes["LightMap"].set_editor_property("parameter_name", "LightMap")
        white = unreal.load_asset("/Engine/EngineResources/WhiteSquareTexture")
        nodes["LightMap"].set_editor_property("texture", white)
        nodes["LightMap"].set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_COLOR if white.get_editor_property("srgb") else unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
    # The clock of the weather: the time of the game, and in a take somewhat ahead of it (SpaceCloudscape::RunAhead).
    now = expr(material, unreal.MaterialExpressionTime, -1200, -200)
    nodes["AirTime"] = expr(material, unreal.MaterialExpressionAdd, -1000, -200)
    connect(now, "", nodes["AirTime"], "A")
    connect(nodes["AirAhead"], "", nodes["AirTime"], "B")

    # Subtract in the graph, which keeps large-world precision; the shader sees centimetres from the planet's centre.
    for name, source in (("RelativeCm", unreal.MaterialExpressionWorldPosition), ("CameraRelativeCm", unreal.MaterialExpressionCameraPositionWS)):
        y = -700 if name == "RelativeCm" else -400
        local = expr(material, source, -1700, y)
        for step, centre in enumerate(("PlanetCenter", "PlanetCenterLow")):
            less = expr(material, unreal.MaterialExpressionSubtract, -1500 + 180 * step, y)
            connect(local, "", less, "A")
            connect(nodes[centre], "", less, "B")
            local = less
        nodes[name] = local

    def inputs(names):
        return [(n, nodes[n], "RGBA" if n == "LightGrid" else "") for n in names]

    frame = ["RelativeCm", "CameraRelativeCm", "AirTime", "WindMps", "SeaM", "ShapeMap", "PixelRad", "CloudBaseM", "CloudFairM", "CloudTowerM",
             "CloudTopM", "IceM", "ShaftOn", "ShaftTopM", "MistTopM", "MistThick", "MapSoft", "LandShade"]
    kinds = unreal.CustomMaterialOutputType
    weather = custom_node(material, FRAME + (ASK if form else "") + "float4 Found;\n" + code["weather"] + "\nreturn Found;", kinds.CMOT_FLOAT4,
                          inputs(frame + ["WeatherMap", "StormOverride", "ShowerCentre", "CoverScale"] + (["TowerForm", "DetailMap", "RimSoft", "StrideM", "StrideRad", "ClearM", "DustOn", "Hero", "Cyclone", "LightMap", "LightMid", "LightGrid", "LightSpanM", "LightTopM"] if form else [])), -350, -600)
    found = expr(material, unreal.MaterialExpressionVolumetricAdvancedMaterialInput, -600, 0)
    density = custom_node(material, FRAME + SUN + code["density"] + STILL + "\nreturn Extinction;", kinds.CMOT_FLOAT1,
                          inputs(frame + ["DetailMap", "CloudErode", "CloudEdge", "CloudThick", "CloudIce", "RainThick", "SkyFoot", "StrideM", "StrideRad",
                                          "CloudTint",
                                          "ShaftTint", "DustOn", "ShaftFootM", "SkyWide", "FlashA", "FlashB", "FlashInSky", "GlareInSky", "PaleMist"] + (["WeatherMap", "AnvilThick", "Hero", "Cyclone", "PlainMap", "ShieldShade", "WhirlForm", "TowerForm", "RimSoft", "FlashDeep"] if form else [])) + [("Found", found, "ConservativeDensity as Float4")], -300, 0,
                          extra_outputs=[("CloudAlbedo", kinds.CMOT_FLOAT3), ("SkyOpen", kinds.CMOT_FLOAT1), ("Glow", kinds.CMOT_FLOAT3)])
    connect_property(density, "", unreal.MaterialProperty.MP_SUBSURFACE_COLOR)
    connect_property(density, "CloudAlbedo", unreal.MaterialProperty.MP_BASE_COLOR)
    connect_property(density, "SkyOpen", unreal.MaterialProperty.MP_AMBIENT_OCCLUSION)
    connect_property(density, "Glow", unreal.MaterialProperty.MP_EMISSIVE_COLOR)

    output = expr(material, unreal.MaterialExpressionVolumetricAdvancedMaterialOutput, 100, 300)
    connect(weather, "", output, "ConservativeDensity")
    # A thick cloud throws back some two thirds of the sunlight and more. (.77 and .45 made it .45: storms looked grey from orbit.)
    for prop, value in (("const_phase_g", .75), ("const_phase_g2", -.20), ("const_phase_blend", .30),
                        ("multi_scattering_approximation_octave_count", 2), ("const_multi_scattering_contribution", 1.),
                        ("const_multi_scattering_occlusion", .50), ("const_multi_scattering_eccentricity", .50),
                        ("ground_contribution", False)):
        output.set_editor_property(prop, value)
    EDIT.set_base_material_usage(material, unreal.MaterialUsage.MATUSAGE_VOLUMETRIC_CLOUD, True)
    finish(material, path)
    unreal.log(f"[Weather] Saved {path}")


if __name__ == "__main__":
    main()
