"""Builds M_Sea_Country and M_OrbitalOcean_Country: the sea of the natural worlds (import job `sea`; pictures from SourceAssets/generated/sea).

The open sea is Tools/planet/country_sea.hlsl and country_sea_look.hlsl: waves out of loops worked out by Tools/planet/bake_sea.py,
surf by the depth of the ground, colour by what the water swallows and scatters. Rivers, lakes and lava are still those of
build_content.build_sea, but lakes take the new waves. Pack ice towards the poles lies over both.
New assets; M_Sea and M_OrbitalOcean stay as they are (the game goes back to them with -PriorSea).
"""
from pathlib import Path
import re
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import build_content as content

# Drift ice, drawn from the direction on the globe alone, so that both waters and every distance agree.
ICE = r"""
struct FPackIce
{
    float3 Spread(float3 p)
    {
        p = frac(p*float3(.1031,.1030,.0973));
        p += dot(p,p.yxz+33.33);
        return frac((p.xxy+p.yxx)*p.zyx);
    }
    // x: how far inside a floe, y: the floe's own number.
    float2 Floe(float3 x)
    {
        float3 i = floor(x-.5), f = x-i;
        float a = 9., b = 9., who = 0.;
        [unroll] for (int k=0;k<8;++k)
        {
            float3 c = float3(k&1,(k>>1)&1,(k>>2)&1);
            float3 h = Spread(i+c);
            float3 d = c+.18+.64*h-f;
            float q = dot(d,d);
            if (q < a) { b = a; a = q; who = h.x; } else { b = min(b,q); }
        }
        return float2(sqrt(b)-sqrt(a),who);
    }
    // rgb and share of the water that ice covers. n: unit direction, line: sine of the latitude of its edge.
    float4 At(float3 n, float radiusKm, float edgeLine, float pixelKm, out float lift)
    {
        FPlanetTone Tide;
        lift = 0.;
        float edge = abs(n.z)-edgeLine;
        if (edge < -.09) { return 0.; }
        float3 p = n*radiusKm;
        float wide = Tide.Noise(p*.013+5.), mid = Tide.Noise(p*.047+wide*2.4+19.), low = Tide.Noise(p*.19+mid*2.+31.);
        edge += .085*(wide-.5)+.046*(mid-.5)+.018*(low-.5);
        float pack = smoothstep(-.010,.045,edge);
        if (pack < .004) { return 0.; }
        // Open leads run through the pack for tens of kilometres.
        float lead = abs(Tide.Noise(p*.071+3.*low+47.)-.5)+.5*abs(Tide.Noise(p*.31+2.*mid+71.)-.5);
        float open = (1.-smoothstep(.016,.030+.05*(1.-pack),lead));
        float share = pack*(1.-.92*open);
        float thick = .5, inside = 1.;
        // Floes some hundreds of metres across, and between them the small ones that broke off.
        float3 bend = float3(low,Tide.Noise(p*3.1+7.),Tide.Noise(p*2.7+23.))-.5;
        float big = 1.-smoothstep(.05,.16,pixelKm), small = 1.-smoothstep(.008,.026,pixelKm);
        [branch] if (big > .003)
        {
            float2 v = Floe(p*2.9+bend*1.3);
            float gap = lerp(.34,.035,pack);
            float held = smoothstep(gap,gap+.05+pixelKm*3.,v.x)*step(v.y,.25+pack);
            [branch] if (small > .003)
            {
                float2 s = Floe(p*19.+bend*7.);
                float chips = smoothstep(.10,.17+pixelKm*20.,s.x)*step(s.y,.15+.75*pack);
                held = max(held,chips*small);
                inside = lerp(1.,smoothstep(.0,.45,max(v.x-gap,.8*chips*s.x)),small);
            }
            thick = lerp(.5,v.y,big);
            share = lerp(share,held*(1.-.96*open)*smoothstep(.0,.12,pack),big);
        }
        lift = inside;
        float3 old = lerp(float3(.54,.60,.64),float3(.78,.81,.83),smoothstep(.12,.55,thick+.3*(mid-.5)));
        return float4(lerp(float3(.30,.46,.52),old,.35+.65*inside),share);
    }
};
FPackIce Ice;
"""

PLANET = HERE.parent / "planet"

# In front of everything: which water this is, and the open sea (country_sea.hlsl). The old text then draws rivers, and lava.
OPEN_SEA = r"""
float3 outN = up;
float streamed = 0.;
float2 Current = Drift*step(.02,Fresh);
float3 seenAt = -V*(Dist*.01);
float3 seenX = ddx(seenAt), seenY = ddy(seenAt);
float shoreM = lerp(Drift.x,60.,step(.02,Fresh)), bedNow = lerp((BedStep*255.-128.)*.01, Sounding*306.-51., smoothstep(.85,1.22,(BedStep*255.-128.)*.01));
float depthX = ddx(Drift.x)*oceanWeight, depthY = ddy(Drift.x)*oceanWeight;
"""

LOOK = r"""
[branch] if (LavaOcean < .5)
{
    Sea.P1 = P1; Sea.Up = up; Sea.T = Time; Sea.Share = SeaShare.xyz;
    // A lake has no swell, and its waves have had less room to grow.
    Sea.Open = lerp(1.-saturate(Drift.y),1.,step(.02,Fresh));
    Sea.Tall = SeaTall.xyz*lerp(float3(1.,1.,1.),float3(0.,.34,.80),max(isFresh,1.-Sea.Open));
    Sea.Sea = SeaTall.w*lerp(.15,1.,Sea.Open); Sea.WindMps = length(WindSea)*lerp(1.,.8,isFresh);
    Sea.DepthM = lerp(shoreM,60.,isFresh);
    Sea.Along = Tone.At(P,21000.,61.); Sea.Torn = Tone.At(P,9500.,62.); Sea.Uneven = Tone.At(P,7000.,63.);
    // (Laid over a triangle from the land into deep water the fine byte, which ends 1.27 m off the waterline, says shallow all the way. There the coarse one is right.)
    float bedCoarse = Sounding*306.-51.;
    bedNow = lerp(bedNow,bedCoarse,SeaCloudy.w*smoothstep(1.,2.,abs(bedCoarse-(BedStep*255.-128.)*.01)));
    float BedM = lerp(bedNow,2.,isFresh), Rain = saturate(SurfaceWater.w), Storm = saturate(SurfaceState.z), Gloom = max(Storm,saturate(SurfaceState.w));
    float3 Swallow = SeaSwallow.xyz, Cloudy = SeaCloudy.xyz;
    float3 seaN, seaBase, seaScatter, seaAbsorb;
    float seaCover, seaRough;
    LOOK_TEXT
    float seaSpec = .25;
    // On a flat of mud the plane of the water cuts the ground's triangles, some metres wide, and pools had corners. There it ends where the mud's own
    // small relief comes through, a hand high; what it leaves bare is the wet ground below.
    float flatMud = Silt.x*(1.-smoothstep(.15,.55,Sea.Open))*(1.-smoothstep(.5,1.6,BedM))*(1.-smoothstep(400.,1500.,Dist*.01));
    [branch] if (flatMud > .01)
    {
        float humps = .15*Tone.At(P,2600.,171.)+.10*Tone.At(P,640.,172.)+.05*Tone.At(P,150.,173.);
        float stays = lerp(1.,smoothstep(-.012,.018,BedM-humps),flatMud);
        seaSpec *= stays; seaAbsorb *= stays; seaScatter *= stays; seaCover *= stays;
    }
    [branch] if (ShelfBlend > .0001)
    {
        float roughOffshore = 0.;
        float3 farResponse = Coast.Albedo(up,Sounding,BasinDepth,Fresh,SeaRadiusKm,BasinColor.rgb,ShelfColor.rgb,roughOffshore);
        seaBase = lerp(seaBase,farResponse,ShelfBlend); seaCover = lerp(seaCover,1.,ShelfBlend);
        seaRough = lerp(seaRough,roughOffshore,ShelfBlend); seaN = normalize(lerp(seaN,up,ShelfBlend));
    }
    // A river keeps its own look; a lake takes the waves, and with them how far they blur the sky in it; the sea takes everything.
    float calm = isFresh*(1.-streamed);
    outN = normalize(lerp(outN,seaN,saturate(oceanWeight+calm)));
    Rough = lerp(Rough,seaRough,saturate(oceanWeight+calm));
    BaseCol = lerp(BaseCol,seaBase,oceanWeight);
    Opacity = lerp(Opacity,seaCover,oceanWeight);
    // The engine lights the water's body with the sun as it stands above the air, by night too: shallow bays glowed turquoise in the dark.
    // So the water scatters by the sun's height over this very place, reddish when it is low, and swallows what it no longer scatters.
    float sunUp = dot(up,ResolvedView.AtmosphereLightDirection[0].xyz);
    float3 byDay = lerp(float3(.62,.34,.16),1.,smoothstep(.02,.34,sunUp))*smoothstep(-.09,.10,sunUp)*(1.-.62*Gloom);
    // (Under a thick deck the light is grey as well as weak, and so is what comes back out of the water.)
    byDay *= lerp(1.,float3(1.,.80,.58),Gloom);
    seaAbsorb += seaScatter*(1.-byDay); seaScatter *= byDay;
    // Lakes and rivers keep their own body, and it has to go dark as well: at dusk they shone turquoise in black country, seen from 20 km. (The deck of cloud is left out: they are approved under it.)
    float3 freshDay = lerp(float3(.62,.34,.16),1.,smoothstep(.02,.34,sunUp))*smoothstep(-.09,.10,sunUp);
    Absorb += Scatter*(1.-freshDay); Scatter *= freshDay;
    Scatter = lerp(Scatter,seaScatter*.01,oceanWeight);
    Absorb = lerp(Absorb,seaAbsorb*.01,oceanWeight);
    Reflectivity = lerp(Reflectivity,seaSpec,oceanWeight);
    [branch] if (harbour > .001)
    {
        // In cloudy water light has been turned many times before it comes out: the same from every side, and the sun counts little more than the sky. So the engine's
        // one shadow on the surface no longer cuts the water's body into bright and dark. (G such that its phase function gives .018 at every angle between sun and view.)
        float3 down = refract(-V,outN,.75);
        float turned = dot(-ResolvedView.AtmosphereLightDirection[0].xyz,down);
        BodyPhase = lerp(BodyPhase,(turned < 0. ? -1. : 1.)*(.675-.245*abs(turned)),harbour);
        // The engine takes the sunlight's way down to the bed along the world's Z axis. Here that is not down, and the bed shone as if no water lay on it.
        float wayCm = max(WaterDepth,0.), missing = clamp(wayCm*saturate(dot(up,V))/.8-max(0.,wayCm*V.z),0.,4000.);
        BedLight = lerp(1.,exp(-(Scatter+Absorb)*missing),harbour);
    }
}
"""

SHAPE = r"""
float3 globe = float3(AxisEast.x,AxisNorth.x,AxisPole.x)+float3(AxisEast.y,AxisNorth.y,AxisPole.y);
float3 up = normalize(globe + float3(0.,0.,1.e-5));
float3 move = 0.;
[branch] if (Fresh > .02 || LavaOcean > .5)
{
    move = up*SeaSwell.Lapping(AxisEast,AxisNorth,AxisPole,up,SeaRadiusKm,Dist,BedStep,Fresh,LavaOcean,Time).w;
}
else
{
    FPlanetTone Tone;
    float3 P = P1*TILE_CM;
    Sea.P1 = P1; Sea.Up = up; Sea.T = Time; Sea.Share = SeaShare.xyz;
    Sea.Open = 1.-saturate(Drift.y); Sea.Tall = SeaTall.xyz*lerp(float3(0.,.34,.80),float3(1.,1.,1.),Sea.Open); Sea.Sea = SeaTall.w*lerp(.15,1.,Sea.Open);
    Sea.WindMps = length(WindSea); Sea.DepthM = Drift.x;
    Sea.Along = Tone.At(P,21000.,61.); Sea.Torn = Tone.At(P,9500.,62.); Sea.Uneven = Tone.At(P,7000.,63.);
    move = Sea.Shape(MoveA,MoveB,MoveASampler,A1,A2,A3,A4,B1,B2,B3,B4,max(.9,Dist*.01/45.))*(1.-smoothstep(0.,.02,Fresh));
}
return move*100.;
"""

PACK = r"""
[branch] if (IceLine < 1.)
{
    float lift = 0.;
    float grazing = max(.10,abs(dot(up,V)));
    float4 floes = Ice.At(up,SeaRadiusKm,IceLine,Dist*1.e-5*.0008/sqrt(grazing),lift);
    BaseCol = lerp(BaseCol,floes.rgb,floes.a);
    Opacity = lerp(Opacity,1.,floes.a);
    Rough = lerp(Rough,.68,floes.a);
    Reflectivity = lerp(Reflectivity,.3,floes.a);
    outN = normalize(lerp(outN,up,.93*floes.a));
}
return outN;
"""


def once(text, old, new):
    if text.count(old) != 1:
        raise RuntimeError(f"build_content's sea has changed near: {old[:60]!r} ({text.count(old)})")
    return text.replace(old, new)


def wind_glint(text):
    """Waves too small for a pixel must dull the mirror instead: the slopes of a sea under a wind of U m/s spread by
    .003 + .00512 U (Cox and Munk 1954), and the fourth root of that is the engine's roughness. Seen from orbit the
    sun then lies on the sea as a wide dim patch, brighter where the wind is weak, and not as a disc."""
    return once(text, "rough = lerp(.215+.141*wind, .31, fresh);",
                "rough = lerp(pow(.003+.00512*lerp(2.2,11.8,smoothstep(.22,.78,wind)),.25), .33, fresh);")


def far_waves(text):
    """Rivers: the slopes that a pixel no longer sees dull the mirror, so that clouds in it lose their shapes."""
    text = once(text, "waterRough = max(waterRough, meanRoughness*softRipples+.059*softSwell);",
                "waterRough = max(waterRough, meanRoughness*softRipples+.059*softSwell);\n"
                "float unseen = (.003+.0036*clamp(length(WindSea),1.,20.))*smoothstep(.02,1.2,projectedM);\n"
                "waterRough = max(waterRough, pow(max(unseen,1.e-7),.25));")
    return once(text, "clamp(waterRough,.024,.42)", "clamp(waterRough,.024,.58)")


def part(name): return (PLANET / name).read_text()


def sea_code():
    text = far_waves(wind_glint(content.SEA_CODE))
    text = once(text, "float3 P = Tone.Tile(Parameters.AbsoluteWorldPosition);", "float3 P = P1*TILE_CM;")
    text = once(text, "FSeaSwell SeaSwell;\n", "FSeaSwell SeaSwell;\n" + part("country_sea_tables.hlsl") + part("country_sea.hlsl") + ICE)
    # What follows the first few names goes into a branch of its own: only rivers, lakes and lava are drawn by it.
    mark = "// Analytical 3D gradient wave normals"
    if text.count(mark) != 1: raise RuntimeError("build_content's sea has changed near its first waves")
    head, old = text.split(mark)
    old = old[:old.rindex("return outN;")]
    old = once(old, "float3 outN = normalize(surface", "outN = normalize(surface").replace("Drift.", "Current.").replace("length(Drift)", "length(Current)")
    old = once(old, "float riffle = 0., riffleCrest = 0.;", "float riffle = 0., riffleCrest = 0.;\nstreamed = stream;")
    old = ("BodyPhase = .24; BedLight = 1.; BaseCol = 0.; Rough = .1; Opacity = 0.; Emissive = 0.; Scatter = 0.; Absorb = 0.; Reflectivity = .25;\n"
           "[branch] if (isFresh > .001 || LavaOcean > .5)\n{\n" + mark + old + "\n}\n")
    look = LOOK.replace("LOOK_TEXT", part("country_sea_look.hlsl"))
    for name in ("LaceSmp", "Smp"): look = re.sub(rf"\b{name}\b", "LaceSampler" if name == "LaceSmp" else "LeanASampler", look)
    return head + OPEN_SEA + old + look + PACK


def shape_code():
    return content.TONE_STRUCT_HLSL + content.SWELL_CODE + part("country_sea_tables.hlsl") + part("country_sea.hlsl") + SHAPE


def orbit_code():
    text = wind_glint(content.ORBIT_SEA_CODE)
    text = once(text, "FSeaShelf Coast;\n", "FSeaShelf Coast;\n" + ICE)
    at = text.rindex("return Coast.Albedo")
    call = text[at:].strip()
    return text[:at] + "float3 water = " + call[len("return "):] + """
if (IceLine < 1.)
{
    float lift = 0.;
    float4 floes = Ice.At(n,SeaRadiusKm,IceLine,Dist*1.e-5*.0008,lift);
    water = lerp(water,floes.rgb,floes.a);
    Rough = lerp(Rough,.7,floes.a);
}
return water;
"""


PICTURES = HERE.parents[1] / "SourceAssets/generated/sea"
SHEETS = "/Game/Megaplant_Library/SeaSheets"      # (a folder that is never cooked: only the volumes made of them go into the game)
LOOPS = {"MoveA": "A_move", "MoveB": "B_move", "LeanA": "A_lean", "LeanB": "B_lean", "LeanC": "C_lean"}
WAVES = [f"{size}{k}" for size in "ABC" for k in range(1, 5)] + ["Silt"]  # (Silt.x: how brown a sheltered shallow is; no wave, but handed over with them)
# (the game sets these by wind and place: PlanetActor.cpp, SteerSea)
WAVE_DEFAULTS = {"A1": (6, 0, 0), "A2": (0, 6, 0), "A3": (6, 4, 0), "A4": (-4, 6, 0), "B1": (32, 4, 0), "B2": (-4, 32, 0), "B3": (36, -20, 0), "B4": (20, 36, 0),
                 "C1": (191, 19, 0), "C2": (-19, 191, 0), "C3": (178, -150, 0), "C4": (150, 178, 0), "Silt": (0, 0, 0)}


def named(kind, name):
    """The member of an engine enum by its C++ name, however Python spells it."""
    plain = lambda s: s.lower().replace("_", "")
    return next(getattr(kind, key) for key in dir(kind) if plain(key) == plain(name))


def loops():
    """The waves' pictures: atlases of 8 x 8, laid as the 64 layers of a volume each."""
    kinds, folder, made = unreal.TextureCompressionSettings, content.ROOT + "/Sea", {}
    for key, name in LOOPS.items():
        sheet = content.import_texture(str(PICTURES / f"T_Sea{name}.png"), SHEETS, f"T_Sea{name}", "vector")
        sheet.set_editor_property("mip_gen_settings", named(unreal.TextureMipGenSettings, "TMGS_NoMipmaps"))
        content.ASSETS.save_asset(f"{SHEETS}/T_Sea{name}", only_if_is_dirty=False)
        path = f"{folder}/VT_Sea{name}"
        volume = content.ASSETS.load_asset(path) if content.ASSETS.does_asset_exist(path) else content.TOOLS.create_asset(
            f"VT_Sea{name}", folder, unreal.VolumeTexture, unreal.VolumeTextureFactory())
        side = sheet.blueprint_get_size_x() // 8
        volume.set_editor_property("srgb", False)
        volume.set_editor_property("compression_settings", sheet.get_editor_property("compression_settings"))
        volume.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)
        volume.set_editor_property("Source2DTexture", sheet)
        volume.set_editor_property("Source2DTileSizeX", side)
        volume.set_editor_property("Source2DTileSizeY", side)
        volume.set_editor_property("never_stream", True)
        if not content.ASSETS.save_asset(path, only_if_is_dirty=False): raise RuntimeError(f"could not save {path}")
        got = (volume.get_editor_property("Source2DTileSizeX"), volume.get_editor_property("Source2DTileSizeY"))
        if got != (side, side): raise RuntimeError(f"{path}: layers of {got}, not {side}")
        made[key] = volume
    lace = content.import_texture(str(PICTURES / "T_SeaLace.png"), folder, "T_SeaLace", "vector")
    lace.set_editor_property("compression_settings", named(kinds, "TC_BC7"))
    lace.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_SIMPLE_AVERAGE)
    lace.set_editor_property("never_stream", True)
    content.ASSETS.save_asset(f"{folder}/T_SeaLace", only_if_is_dirty=False)
    made["Lace"] = lace
    return made


def open_sea_inputs(material, pictures, wanted, y):
    """The inputs that the open sea needs beside those of the old one."""
    from build_precipitation import collection
    rows = []
    def add(name, kind, pin="", **settings):
        node = content.expr(material, kind, -1900, y + 90 * len(rows))
        for key, value in settings.items(): node.set_editor_property(key, value)
        rows.append((name, node, pin))
        return node
    for name in wanted:
        if name in pictures:
            add(name, unreal.MaterialExpressionTextureObject, texture=pictures[name], sampler_type=unreal.MaterialSamplerType.SAMPLERTYPE_LINEAR_COLOR)
        elif name in WAVES:
            add(name, unreal.MaterialExpressionVectorParameter, parameter_name="SeaWave" + name, default_value=unreal.LinearColor(*WAVE_DEFAULTS[name], 0.))
        elif name in ("SurfaceWater", "SurfaceState"):
            add(name, unreal.MaterialExpressionCollectionParameter, collection=collection(), parameter_name=name)
        elif name == "P1":
            # The world's position in squares of 3072 m, the whole ones taken off while it is still in double precision.
            place = content.expr(material, unreal.MaterialExpressionWorldPosition, -2500, y)
            place.set_editor_property("world_position_shader_offset", named(unreal.WorldPositionIncludedOffsets, "WPT_ExcludeAllShaderOffsets"))
            square = content.expr(material, unreal.MaterialExpressionDivide, -2300, y)
            square.set_editor_property("const_b", content.TILE_CM)
            content.connect(place, "", square, "A")
            part_of = add(name, unreal.MaterialExpressionFrac)
            content.connect(square, "", part_of, "")
        else:
            default = {"SeaTall": (.55, .84, .86, 2.4), "SeaShare": (.5, .5, .5, 0.), "SeaSwallow": (.45, .11, .055, 0.), "SeaCloudy": (.008, .0105, .015, 0.)}[name]
            add(name, unreal.MaterialExpressionVectorParameter, "RGBA" if name in ("SeaTall", "SeaCloudy") else "", parameter_name=name, default_value=unreal.LinearColor(*default))
    return rows


def build():
    """Runs the builders of the old sea with the new code and names; what they save is a new asset each."""
    keep = {k: getattr(content, k) for k in ("SEA_CODE", "SEA_DISPLACEMENT", "ORBIT_SEA_CODE", "material_asset", "custom_node", "connect")}

    def renamed(root, name, *args, **kw):
        kw["fresh"] = True
        return keep["material_asset"](root, name + "_Country", *args, **kw)

    pictures = loops()
    sea_node = []

    def with_ice(material, code, kind, inputs, *args, **kw):
        if "Sea.P1 = P1" in code:
            if "seaScatter" not in code:
                drift = content.expr(material, unreal.MaterialExpressionTextureCoordinate, -1700, 3000)
                drift.set_editor_property("coordinate_index", 3)
                inputs = list(inputs) + [("Drift", drift, "")] + open_sea_inputs(material, pictures, ["P1", "MoveA", "MoveB", "SeaTall", "SeaShare"] + WAVES[:8], 3600)
            else:
                kw["extra_outputs"] = tuple(kw["extra_outputs"]) + (("BodyPhase", unreal.CustomMaterialOutputType.CMOT_FLOAT1), ("BedLight", unreal.CustomMaterialOutputType.CMOT_FLOAT3))
                inputs = list(inputs) + open_sea_inputs(material, pictures, ["P1", "LeanA", "LeanB", "LeanC", "Lace", "SeaTall", "SeaShare", "SeaSwallow", "SeaCloudy",
                                                                             "SurfaceWater", "SurfaceState"] + WAVES, 5200)
        if "Ice.At(" in code:
            line = content.expr(material, unreal.MaterialExpressionScalarParameter, -1500, 3200)
            line.set_editor_property("parameter_name", "IceLine")
            line.set_editor_property("default_value", 2.)
            inputs = list(inputs) + [("IceLine", line, "")]
            if not any(item[0] == "Dist" for item in inputs):
                world = content.expr(material, unreal.MaterialExpressionWorldPosition, -1700, 3300)
                camera = content.expr(material, unreal.MaterialExpressionCameraPositionWS, -1700, 3400)
                distance = content.expr(material, unreal.MaterialExpressionDistance, -1500, 3350)
                content.connect(world, "", distance, "A")
                content.connect(camera, "", distance, "B")
                inputs.append(("Dist", distance, ""))
        node = keep["custom_node"](material, code, kind, inputs, *args, **kw)
        if any(name == "BodyPhase" for name, _ in kw.get("extra_outputs", ())): sea_node.append(node)
        return node

    def joined(source, out, node, pin):
        # The old sea has one constant for how its body scatters; this one says it for each pixel, and how much light reaches the bed.
        if pin != "PhaseG": return keep["connect"](source, out, node, pin)
        keep["connect"](sea_node[-1], "BodyPhase", node, "PhaseG")
        return keep["connect"](sea_node[-1], "BedLight", node, "ColorScaleBehindWater")

    try:
        content.SEA_CODE, content.ORBIT_SEA_CODE = sea_code(), orbit_code()
        content.SEA_DISPLACEMENT = shape_code()
        content.material_asset, content.custom_node, content.connect = renamed, with_ice, joined
        content.build_sea()
        content.build_orbital_ocean()
    finally:
        for key, value in keep.items():
            setattr(content, key, value)


if __name__ == "__main__":
    build()
