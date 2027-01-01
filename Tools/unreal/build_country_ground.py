"""Builds M_PlanetGround_Country from Tools/planet/country_ground.hlsl: one ground for every natural world.

A new asset; the older ground materials stay as they are. The scans are defaults, the game sets each
world's own (PlanetCountryGround.inl). Import job `ground`; needs no source pictures.
"""
import os
from pathlib import Path
import sys

import unreal

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import build_content as content
from build_precipitation import water_node

NAME = "M_PlanetGround_Country"
SCANS = {"Rock": "Rock", "Stones": "Pebble", "Sand": "Sand", "Plants": "Grass", "Litter": "Forest", "Soil": "Bare", "Snow": "Snow"}


def code():
    text = (HERE.parent / "planet/country_ground.hlsl").read_text()
    old = content.GROUND_CODE
    # The caravan's tracks around Karris are drawn as before, over the new ground.
    way = old[old.index("float3 pathGrain=1.;"):old.index("// Beyond the last dunes")]
    way = "float upDot = level, isDesertWorld = Arid;\n" + way.replace("TGrassDSampler", "TRockDSampler") + """
color = lerp(color,wayTone,wayWeight);
lean = lean*(1.-.6*wayWeight)-rutSlope;
rough = lerp(rough,.76,tracks);
"""
    assert text.count("#include_way") == 1 and text.count("#include_running") == 1 and text.count("#include_crowns") == 1 and text.count("#include_tufts") == 1 and text.count("#include_grain") == 1 and text.count("#include_stood") == 1
    return content.TONE_STRUCT_HLSL + text.replace("#include_grain", (HERE.parent / "planet/field_grain.hlsl").read_text()).replace("#include_way", way).replace("#include_running", (HERE.parent / "planet/running_water.hlsl").read_text()).replace("#include_crowns", (HERE.parent / "planet/far_crowns.hlsl").read_text()).replace("#include_stood", (HERE.parent / "planet/stood_crowns.hlsl").read_text()).replace("#include_tufts", (HERE.parent / "planet/far_tufts.hlsl").read_text())


def build():
    kinds = unreal.MaterialSamplerType
    material, path = content.material_asset(content.ROOT, NAME, fresh=True)
    material.set_editor_property("tangent_space_normal", False)
    sources, y = [], 0

    def node(kind, key, name=None, **values):
        nonlocal y
        y += 130
        item = content.expr(material, kind, -1200, y)
        if name:
            item.set_editor_property("parameter_name", name)
        for prop, value in values.items():
            item.set_editor_property(prop, value)
        sources.append((key, item, ""))
        return item

    def picture(key, name, asset, kind):
        texture = content.ASSETS.load_asset(asset)
        if not texture:
            raise RuntimeError("Missing " + asset)
        node(unreal.MaterialExpressionTextureObjectParameter, key, name, texture=texture, sampler_type=kind)

    ground = content.ROOT + "/Ground/"
    picture("TDetail", "Detail", ground + "T_FlatDetail", kinds.SAMPLERTYPE_MASKS)
    picture("TCountry", "Country", ground + "T_FlatErosion", kinds.SAMPLERTYPE_MASKS)
    picture("TLayers", "Layers", ground + "T_FlatErosion", kinds.SAMPLERTYPE_MASKS)
    for name, flat in (("Detail", "T_FlatDetail"), ("Country", "T_FlatErosion"), ("Layers", "T_FlatErosion")):  # (what finer ones are taking the place of)
        picture("T" + name + "Old", name + "Old", ground + flat, kinds.SAMPLERTYPE_MASKS)
    picture("TStanding", "Standing", ground + "T_FlatErosion", kinds.SAMPLERTYPE_MASKS)  # (where trees stand; set while the game runs)
    picture("TBlades", "Blades", ground + "T_FlatErosion", kinds.SAMPLERTYPE_MASKS)  # (which pages of real grass stand; likewise)
    for layer, scan in SCANS.items():
        for tag, kind in (("D", kinds.SAMPLERTYPE_COLOR), ("N", kinds.SAMPLERTYPE_NORMAL), ("A", kinds.SAMPLERTYPE_MASKS)):
            picture("T" + layer + tag, layer + tag, ground + f"T_{scan}_{tag}", kind)
    for key, asset, kind in (("TWayfield", content.wayfield(), kinds.SAMPLERTYPE_MASKS), ("TTrackBed", content.track_bed(), kinds.SAMPLERTYPE_LINEAR_COLOR)):
        node(unreal.MaterialExpressionTextureObject, key, texture=asset, sampler_type=kind)
    node(unreal.MaterialExpressionVertexNormalWS, "VN")
    for index in (0, 1, 2, 3):
        node(unreal.MaterialExpressionTextureCoordinate, f"UV{index}", coordinate_index=index)
    colour = node(unreal.MaterialExpressionVertexColor, "W")
    sources.append(("WA", colour, "A"))
    for name, value in (("ClosedWoods", 0.), ("NearRound", 1.), ("Texels", 4.), ("CountryTexels", 4.), ("Arid", 0.), ("TileM", 1.9), ("GridW", 0.), ("Probe", 0.), ("Running", 0.), ("Humus", 0.), ("FarGrain", 0.), ("FloorGrain", 0.), ("StandOn", 0.), ("Blend", 1.), ("TexelsOld", 4.), ("CountryTexelsOld", 4.)):
        node(unreal.MaterialExpressionScalarParameter, name, name, default_value=value)
    for name, value in (("East", (1., 0., 0.)), ("North", (0., 1., 0.)), ("Up", (0., 0., 1.)), ("AxisU", (1., 0., 0.)), ("AxisV", (0., 1., 0.)),
                        ("Grid", (0., 0., 8.)), ("Reach", (158., 4500., 0.)), ("FieldTone", (0., 0., 0.)), ("FarTone", (1., 1., 1.)), ("FarFlat", (1., 1., 1.)), ("NearTone", (0., 0., 0.)), ("FarShape", (0., 0., 0.)), ("CrownLight", (0., 0., 0.)), ("FarMix", (1., 1., 1.)), ("FarTuft", (0., 0., 0.)), ("FieldGrain", (0., .75, 480.)), ("GrainHue", (.885, 1.02, 0.)), ("FieldLight", (0., 0., 0.)), ("Cures", (0., 0., 0.)), ("TuftLow", (1., 1., 1.)), ("TuftHigh", (1., 1., 1.)), ("StandGrid", (0., 0., 0.)), ("FieldGrid", (0., 0., 0.)), ("OldWindow", (0., 0., 1.)), ("PatchOffsetM", (0., 0., 0.)),
                        ("WayLocal", (0., 0., 0.)), ("WayForward", (0., 0., 0.)), ("WayAcross", (0., 0., 0.))):
        node(unreal.MaterialExpressionVectorParameter, name, name, default_value=unreal.LinearColor(*value, 1.))
    node(unreal.MaterialExpressionVectorParameter, "WP", "TextureOriginM", default_value=unreal.LinearColor(0., 0., 0., 1.))
    sources.append(("SurfaceWater", water_node(material, y + 130), ""))
    state = water_node(material, y + 260)  # (puddles and dust, from the same collection)
    state.set_editor_property("parameter_name", "SurfaceState")
    sources.append(("SurfaceState", state, ""))
    world = content.expr(material, unreal.MaterialExpressionWorldPosition, -1500, 0)
    camera = content.expr(material, unreal.MaterialExpressionCameraPositionWS, -1500, 100)
    distance = content.expr(material, unreal.MaterialExpressionDistance, -1300, 50)
    content.connect(world, "", distance, "A")
    content.connect(camera, "", distance, "B")
    sources.append(("Dist", distance, ""))

    out = unreal.CustomMaterialOutputType
    shader = content.custom_node(material, code(), out.CMOT_FLOAT3, sources, -300, 300, extra_outputs=(
        ("Normal", out.CMOT_FLOAT3), ("Rough", out.CMOT_FLOAT1), ("Emissive", out.CMOT_FLOAT3), ("AO", out.CMOT_FLOAT1), ("SpecularLevel", out.CMOT_FLOAT1)))
    prop = unreal.MaterialProperty
    for pin, channel in (("", prop.MP_BASE_COLOR), ("Normal", prop.MP_NORMAL), ("Rough", prop.MP_ROUGHNESS), ("Emissive", prop.MP_EMISSIVE_COLOR),
                         ("AO", prop.MP_AMBIENT_OCCLUSION), ("SpecularLevel", prop.MP_SPECULAR)):
        content.connect_property(shader, pin, channel)
    content.finish(material, path)
    unreal.log(f"[country] built {path}")


if __name__ == "__main__":
    build()
