"""Import orbital workwear, make a single layered material, validate all bindings.

This is an offline Unreal editor operation. Source FBXs remain on the art volume.
SPACEGAME_ORBITAL_ROLES can restrict the import to a comma separated list.
"""
from __future__ import annotations

import json
import os
from pathlib import Path
import sys

HERE = Path(__file__).resolve()
ROOT = HERE.parents[2]
sys.path[:0] = [str(ROOT / "Tools"), str(HERE.parent)]
from orbital_fabrics import CIVILIAN, PROFILES, SWATCHES, form_name, linear, palette, local_wear, finish_profile

SRC = ROOT / "SourceAssets/generated/orbital_workwear"
TARGET = "/Game/MetaHumans/CustomOutfits/Orbital"
FABRIC = "/Game/Materials/Megascans/Cloth/UniformFabrics/Textures/"
PARAMETERS = ("Drill", "Second", "Shell", "Accent", "Signal", "Trouser", "Hide", "Piping")


def colour_name(name):
    return "Fabric" + name


def source_plan():
    requested = os.environ.get("SPACEGAME_ORBITAL_ROLES", "")
    roles = requested.split(",") if requested else sorted(p.stem for p in SRC.glob("*.json"))
    if not roles:
        raise RuntimeError(f"No orbital FBXs in {SRC}")
    for role in roles:
        if role not in PROFILES:
            raise ValueError(role)
        spec = json.loads((SRC / (role + ".json")).read_text(encoding="utf8"))
        if spec["bones"] != 341 or spec["role"] != role or max(spec["surfaces"]) >= 16:
            raise ValueError(f"Incompatible rig or surface key for {role}")
        name = "SKM_Orbital_" + role
        path = SRC / (name + ".fbx")
        if not path.is_file():
            raise FileNotFoundError(str(path))
        if local_wear(role) and spec.get("uv_sets") != 3:
            raise ValueError("Missing local wear field on tailored garment")
        if PROFILES[role][0] in CIVILIAN and spec.get("hand_triangles", 0) < 500:
            raise ValueError(f"Missing fitted hands for {role}")
        yield role, name, path


def suit_shader(flight=False):
    # Packed keys allow the sealed garment, knitted gussets, straps and ceramic
    # hardware to share a section. No per-buckle render components are needed.
    shader = [
        "int SurfaceID = clamp((int)floor(Key.x * 16.), 0, 15);",
        "float3 Pigment = FabricDrill;",
        "float4 Response = float4(.6,0.,1.,0.);",
    ]
    for index, (name, col, rough, metal, weave, light) in enumerate(SWATCHES):
        base = colour_name(name) if name in PARAMETERS else "float3(%.6f, %.6f, %.6f)" % linear(col)
        shader.append(f"if (SurfaceID == {index}) {{ Pigment = {base}; Response = float4({rough}, {metal}, {weave}, {light}); }}")
    shader.append("""
float grain = saturate(Response.z);
float cavity = smoothstep(.022, .76, abs(Key.y - .5) * 2.);
float edge = saturate((frac(Key.x * 16.) - .5) / .36);
// (Both leathers, 11 and 15. The second was taken for moulded hardware: mantles, belts and boots were smooth plastic.)
float hide = 1. - step(.45, min(abs(SurfaceID - 11.), abs(SurfaceID - 15.)));
float3 detail = lerp(TwillNormal, LeatherNormal, hide);
float3 mask = lerp(TwillMask.rgb, LeatherMask.rgb, hide);
// Plates, bottles, buckles and cuffs are moulded, not woven. They keep a
// faint orange peel and none of the thread, its shadow or its gloss.
float hard = 1. - smoothstep(.24, .48, grain + hide);
detail = lerp(detail, float3(LeatherNormal.xy*.075, 1.), hard);
mask = lerp(mask, float3(1., .52, 0.), hard);
// The same texel supplies thread or pore height and its finish. Mip-filter
// the height with the colour so the grain fades together at a distance.
float fibreRelief = lerp(TwillHeight,LeatherHeight,hide);
float reliefVisible = 1.-smoothstep(.003,.022,max(length(ddx(CutUV)),length(ddy(CutUV))));
float raised = clamp((fibreRelief-.5)*1.75,-.58,.58) * reliefVisible * saturate(grain+hide);
// The weave projects onto bind-space panels at 18 cm per repeat. A
// raised diagonal warp and flatter filling fade before the Nyquist limit.
// (18 cm by 84 is a 2 mm rib, as on real twill. At 5 to 7 mm a collar showed a grid from across a table.)
float2 threadRate = float2(84., 112.) * lerp(.8, 1., step(Response.z, 1.1));
float2 cycle = float2(dot(CutUV,float2(1.,.167)),dot(CutUV,float2(-.29,1.))) * threadRate;
float2 freqWidth = fwidth(cycle);
float2 visible = 1. - smoothstep(.155, .48, freqWidth);
float2 sine = sin(6.283185 * cycle) * visible;
float2 ridge = cos(6.283185 * cycle) * visible;
float rib = (.53 + .47 * sine.y) * sine.x;
float2 bump = detail.xy * lerp(lerp(.27, 1.53, saturate(Response.z + .61 * hide)), 1., hard);
bump += grain * (1.-hard) * float2(.15*ridge.x*(.63+.37*sine.y), .091*ridge.y*sine.x);
NormalTS = normalize(float3(bump, 1.));
float lift = dot(TwillColour.rgb, float3(.25, .65, .10));
// Preserve mid-frequency dye variation in direct sun. At distance the
// fabric normal and dye maps fall back to their filtered averages.
float fibre = clamp((lift - .19)*2.68 + .067*rib, -.39, .43) * (1.-hard);
float variation = .95 + fibre + .31*detail.y + .13*(mask.g-.6);
float3 surfaceTint = Pigment * lerp(1., variation, grain) * (1.+.205*raised);
surfaceTint *= lerp(1., .87 + .21*detail.y, hide);
float recession = saturate(cavity + (1.-mask.r)*.55 + .17*max(0.,-raised));
// (The renderer shades the hollows of cloth itself. All of it here again drew every hem and seam in ink.)
surfaceTint *= (1. - lerp(.27,.58,hard) * recession);
float sheen = saturate(mask.g - .22*raised);
float scuff = lerp(smoothstep(.09, .43, fibre + .37 * detail.x),
    smoothstep(.40, .74, LeatherMask.g + .55*abs(LeatherNormal.x)), hard);
float rub = saturate((.32 + Wear) * edge * (.22+.78*scuff));
float dust = saturate(Wear * (.46*recession + .19*scuff + .19*abs(detail.y)));
float metal = saturate(Response.y);
float hardware = (1.-grain) * (1.-hide);
float emissive = saturate(Response.w);
Metal = saturate(metal + .22 * hardware * rub);
Rough = clamp(Response.x + (sheen - .52)*(.31 + grain*.29)
    + grain * (.11*fibre + .064*rib) - .18 * rub + dust*.16, .14, .96);
Occlusion = saturate((.35 + .65*mask.r) * (1. - lerp(.52,.89,hard)*cavity) * (1.+.32*min(0.,raised)));
Lamps = Pigment * Response.w;
float3 abraded = lerp(surfaceTint * 1.34 + .028, float3(.33,.301,.261), hardware);
float3 albedo = lerp(surfaceTint, abraded, (1.-emissive)*.82 * rub);
albedo = lerp(albedo, float3(.16,.122,.082), (1.-emissive)*.34*dust);
""")
    if flight:
        shader.append("""
float2 garment = saturate(float2(Fatigue.x,abs(Fatigue.y-.5)*2.));
float ground = garment.x;
float handling = garment.y;
// The tighter square stop yarns catch glancing light. Filter the ridge
// and the tangent independently at two, four and eight pixels per cell.
float2 stitch = CutUV*float2(27.,32.);
float2 fadeGrid = 1.-smoothstep(.105,.43,fwidth(stitch));
float2 cycleGrid = stitch*6.283185;
float2 stopYarn = pow(saturate(cos(cycleGrid)),float2(7.,7.))*fadeGrid;
float shell = 1.-step(.5,min(abs(SurfaceID-3.),abs(SurfaceID-4.)));
float synthetic = 1.-step(.5,min(abs(SurfaceID-0.),abs(SurfaceID-13.)));
// (Ripstop is for the flight suit. Loom.x of 3 is the drill of civilian clothes.)
synthetic *= saturate(abs(Loom.x-3.));
float contrast = dot(stopYarn,float2(.053,.035))*synthetic;
albedo *= 1.-contrast;
bump += synthetic*sin(cycleGrid)*stopYarn*.23;
// Short buff marks come from leather grain at a different frequency.
// The same edge can show through the lacquer and change roughness,
// but no material dirt or scratch adds light to the indicator windows.
float speck = .46*LeatherMask.g + .26*mask.r + .28*sheen;
float dents = smoothstep(.074,.34,abs(LeatherNormal.y)*.72 + .55*abs(detail.x));
float patina = saturate(.37*ground + .63*handling);
float painted = saturate(shell + (1.-grain) * (1.-hide) * metal);
float inlay = painted*(1.-emissive);
float exposed = inlay*saturate(edge*.83 + handling*.33);
float chip = smoothstep(.275,.87,exposed*(.26 + dents*.92 + .46*fibre)) * Wear;
float grit = saturate(Wear*(ground*(.36+speck*.51) + .24*recession))*(1.-emissive);
albedo = lerp(albedo,float3(.226,.202,.155),grit*.47);
albedo = lerp(albedo,float3(.28,.265,.222),chip);
float polish = exposed * Wear * (.46 + .37*dents);
Metal = saturate(Metal*(1.-.46*grit)+chip*.89);
Rough = clamp(Rough + .22*grit + .06*contrast + .08*inlay*(speck-.54)
              - .11*polish - .095*chip,.14,.97);
float scuffed = inlay*(.05 + patina*.12);
NormalTS = normalize(float3(bump + scuffed*LeatherNormal.xy,1.));
""")
    shader.append("""
// Work at the scale of the pattern pieces. After the fine thread has
// disappeared into a mip the large yarn groups and changes in nap remain.
// All keys are in bind space, including on an animated sleeve.
float dress = saturate(1.-abs(Loom.x-1.));
float sash = saturate(1.-abs(Loom.x-2.));
float drill = saturate(1.-abs(Loom.x-3.));
float facing = 1.-step(.5,abs(SurfaceID-13.));
float webbing = 1.-step(.5,abs(SurfaceID-5.));
float knit = 1.-step(.5,abs(SurfaceID-1.));
float woven = smoothstep(.41,.89,grain);
// One 18 cm swatch contains about 12 herringbone reversals and
// 22 rows. Broad 3-6 cm bars read as printed arrows on the jacket.
// Filter the diagonal and its higher harmonics before sharpening it.
float2 tile = CutUV*float2(19.,22.);
float2 tileRate = fwidth(tile);
float2 resolved = 1.-smoothstep(.11,.43,tileRate);
float2 crossbar = cos(tile*6.283185);
float ribbing = (crossbar.x*.76+cos(12.56637*tile.x)*.24*resolved.x)*resolved.x;
// Only the dress cloth reverses its diagonal. Everything else is a plain twill, whose rib is a third as wide:
// with the same chevrons on work trousers and a white coat every garment looked cut from one tweed.
float yarnScale = lerp(2.7, 1., dress);
float warp = (tile.y+lerp(tile.x*.64, abs(frac(tile.x*.64)-.5)*1.63, dress))*yarnScale*6.283185;
float yarnRate = (tileRate.y + 1.0432*tileRate.x)*yarnScale;
float yarnFade = 1.-smoothstep(.155,.525,yarnRate);
float wool = cos(warp);
float arrow = (pow(saturate(.5+.5*wool),4.)-.2734375)*(1.-smoothstep(.052,.243,yarnRate));
// A drill's cross threads are 1.4 mm apart. On the 8 mm rows of the dress cloth a white coat showed ruled lines from
// across a room. What is left at a distance is the slub: long thick places in the yarn, at no fixed spacing.
float2 thread = CutUV*float2(131.,127.);
float2 threadSeen = 1.-smoothstep(.11,.43,fwidth(thread));
float2 threads = cos(thread*6.283185)*threadSeen;
float slub = sin(CutUV.y*61.+2.7*sin(CutUV.x*7.3))*sin(CutUV.y*37.7-3.1*sin(CutUV.x*4.1+1.3));
float shot = threads.y + .36*threads.x + .22*slub*(1.-smoothstep(.11,.43,fwidth(CutUV.y)*9.7));
float selvedge = sin(6.283185*CutUV.y*1.65);
float binding = (1.-smoothstep(.024,.074,abs(frac(CutUV.y*1.65)-.5)))*
    (1.-smoothstep(.006,.042,fwidth(CutUV.y*1.65)));
float fleck = lerp(.067*wool*yarnFade,.043*shot,drill);
float stripe = sash*(.066*selvedge+.21*binding)*facing;
float structure = (knit+webbing)*(.083*ribbing) + (1.-knit-webbing)*
    (fleck*(.62+.38*facing)+.093*arrow*dress+.028*shot*drill+stripe);
float mottled = clamp((lift-.19)*1.63 + .41*detail.x - .25*detail.y,-.28,.29);
float nap = .76*mottled + structure;
float crease = saturate(1.64*recession);
float wearThrough = saturate(edge*edge*(Wear+Loom.z)*(.6+.8*scuff));
float3 saturatedDye = pow(max(albedo,.0007),Loom.y*(1.045+.018*knit));
float3 textiles = saturatedDye*(.87 + .21*wearThrough + nap)*(1.-.10*crease);
// Sun and washing: soft patches a hand to half a metre wide, no two pattern pieces alike. Without them a coat back was one flat tone.
float2 cut = CutUV + float2(.37*sin(CutUV.y*.83), .41*sin(CutUV.x*.71+1.3));
float patches = .64*sin(cut.x*2.1+1.7*sin(cut.y*1.3+.6))*sin(cut.y*1.7-1.4*sin(cut.x*.9))
    + .36*sin(cut.x*5.3-1.1*sin(cut.y*3.1))*sin(cut.y*4.7+1.9*sin(cut.x*2.3+.8));
float aged = saturate((Loom.y-1.1)*20.)*(.45+saturate(Wear))*(1.-.6*knit);
textiles *= 1.+.15*aged*patches;
textiles = lerp(textiles, dot(textiles,float3(.2126,.7152,.0722))*float3(1.08,1.,.88), .20*aged*saturate(patches));
textiles += (.075*wearThrough+.035*binding*sash*facing)*float3(.76,.61,.46);
albedo = lerp(albedo,max(.0006,textiles),woven);
// Leather takes the light and the hand unevenly too: broad soft patches, darker in the pores.
albedo *= 1.+hide*(.13*patches+.24*raised);
float2 napNormal = float2((.22*knit+.21*webbing+.045*dress)*sin(tile.x*6.283185)*resolved.x,
    (.069+.042*dress)*sin(warp)*yarnFade);
NormalTS = normalize(float3(NormalTS.xy + woven*(.32*detail.xy+napNormal),max(.32,NormalTS.z)));
Rough = clamp(Rough + woven*(.037-.24*structure-.098*wearThrough)+hide*(.04+.05*patches),.115,.94);
// Keep the narrow highlights of brass and enamel. Broad cloth and rubber
// should absorb considerably more than polished hardware in the same light.
Spec = lerp(.46,.184+.061*saturate(fibre+wearThrough),woven);
Spec = lerp(Spec,.30,hide);
Occlusion *= 1.-.17*crease;
return saturate(albedo);
""")
    return "\n".join(shader)


def master(flight=False):
    from build_content import material_asset, expr, custom_node, connect_property, finish
    m, path = material_asset(TARGET, "M_Orbital_Flight" if flight else "M_Orbital_Workwear")
    EDIT.set_base_material_usage(m, unreal.MaterialUsage.MATUSAGE_SKELETAL_MESH, True)
    m.set_editor_property("two_sided", False)
    key = expr(m, unreal.MaterialExpressionTextureCoordinate, -810, -730)
    key.set_editor_property("coordinate_index", 1)
    fabric_uv = expr(m, unreal.MaterialExpressionTextureCoordinate, -810, -855)
    fabric_uv.set_editor_property("coordinate_index", 0)
    sources = [("Key", key, ""), ("CutUV", fabric_uv, "")]
    if flight:
        fatigue = expr(m, unreal.MaterialExpressionTextureCoordinate, -810, -975)
        fatigue.set_editor_property("coordinate_index", 2)
        sources.append(("Fatigue", fatigue, ""))
    twill = "T_FabricClothesCottonTwillWeaveGrayXgbcediqx_"
    leather = "T_FabricGenericLeatherFullGrainBlackXjghdaf_"
    for idx, (name, ref) in enumerate((
        ("TwillNormal", twill+"N"), ("TwillMask", twill+"ORM"), ("TwillColour", twill+"BC"),
        ("LeatherNormal", leather+"N"), ("LeatherMask", leather+"ORM")
    )):
        tex = ASSETS.load_asset(FABRIC + ref)
        if not tex:
            raise ValueError(ref)
        sampler = unreal.MaterialSamplerType
        if str(tex.get_editor_property("compression_settings")).find("NORMALMAP") != -1:
            sample = sampler.SAMPLERTYPE_NORMAL
        elif str(tex.get_editor_property("compression_settings")).find("MASKS") != -1:
            sample = sampler.SAMPLERTYPE_MASKS
        else:
            sample = sampler.SAMPLERTYPE_COLOR if tex.get_editor_property("srgb") else sampler.SAMPLERTYPE_LINEAR_COLOR
        if tex.get_editor_property("virtual_texture_streaming"):
            sample = {sampler.SAMPLERTYPE_COLOR: sampler.SAMPLERTYPE_VIRTUAL_COLOR,
                      sampler.SAMPLERTYPE_LINEAR_COLOR: sampler.SAMPLERTYPE_VIRTUAL_LINEAR_COLOR,
                      sampler.SAMPLERTYPE_MASKS: sampler.SAMPLERTYPE_VIRTUAL_MASKS,
                      sampler.SAMPLERTYPE_NORMAL: sampler.SAMPLERTYPE_VIRTUAL_NORMAL}[sample]
        node = expr(m, unreal.MaterialExpressionTextureSample, -860, -520 + idx*248)
        node.set_editor_property("texture", tex)
        node.set_editor_property("sampler_type", sample)
        sources.append((name, node, "RGB"))
        if name.endswith("Mask"):
            sources.append((name[:-4] + "Height", node, "A"))
    shades = palette("pilot")
    for idx, name in enumerate(PARAMETERS):
        p = expr(m, unreal.MaterialExpressionVectorParameter, -550, 480+idx*172)
        p.set_editor_property("parameter_name", colour_name(name))
        p.set_editor_property("default_value", unreal.LinearColor(*linear(shades[name][0]), 1.))
        sources.append((colour_name(name), p, ""))
    loom = expr(m, unreal.MaterialExpressionVectorParameter, -550, -925)
    loom.set_editor_property("parameter_name", "YarnFinish")
    loom.set_editor_property("default_value", unreal.LinearColor(*finish_profile("pilot"), 1.))
    sources.append(("Loom", loom, ""))
    wear = expr(m, unreal.MaterialExpressionScalarParameter, -550, -685)
    wear.set_editor_property("parameter_name", "WearAmount")
    wear.set_editor_property("default_value", .24)
    sources.append(("Wear", wear, ""))
    typ = unreal.CustomMaterialOutputType
    prop = unreal.MaterialProperty
    outputs = (("NormalTS",typ.CMOT_FLOAT3,prop.MP_NORMAL),("Rough",typ.CMOT_FLOAT1,prop.MP_ROUGHNESS),
               ("Metal",typ.CMOT_FLOAT1,prop.MP_METALLIC),("Lamps",typ.CMOT_FLOAT3,prop.MP_EMISSIVE_COLOR),
               ("Occlusion",typ.CMOT_FLOAT1,prop.MP_AMBIENT_OCCLUSION),("Spec",typ.CMOT_FLOAT1,prop.MP_SPECULAR))
    node = custom_node(m, suit_shader(flight), typ.CMOT_FLOAT3, sources, -225, -260,
                       extra_outputs=[(name, kind) for name, kind, _ in outputs])
    connect_property(node, "", prop.MP_BASE_COLOR)
    for name, _, usage in outputs:
        connect_property(node, name, usage)
    return finish(m, path)


def instance(parent, role):
    name = "MI_Orbital_" + role
    asset_path = f"{TARGET}/{name}"
    mi = ASSETS.load_asset(asset_path) if ASSETS.does_asset_exist(asset_path) else TOOLS.create_asset(
        name, TARGET, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    EDIT.set_material_instance_parent(mi, parent)
    colours = palette(role)
    for key in PARAMETERS:
        EDIT.set_material_instance_vector_parameter_value(mi, colour_name(key), unreal.LinearColor(*linear(colours[key][0]), 1.))
    EDIT.set_material_instance_vector_parameter_value(mi, "YarnFinish", unreal.LinearColor(*finish_profile(role), 1.))
    EDIT.set_material_instance_scalar_parameter_value(mi, "WearAmount", .68 if role.startswith("shop_") else .61 if role in ("mechanic","engineer") else .43 if role == "flight_pilot" else .52 if PROFILES[role][0] == "frontier" else .24)
    EDIT.update_material_instance(mi)
    if not ASSETS.save_loaded_asset(mi, only_if_is_dirty=False):
        raise RuntimeError(asset_path)
    return mi


def import_mesh(name, path):
    from import_skeletal_source import import_skeletal_source
    return import_skeletal_source(name, path, TARGET)


def main():
    plan = list(source_plan())
    ASSETS.make_directory(TARGET)
    parents = {}
    cloth_only = os.environ.get("SPACEGAME_FABRIC_ONLY") == "1"
    if cloth_only:
        for role, name, _ in plan:
            if not all(ASSETS.does_asset_exist(f"{TARGET}/{item}") for item in (name, "MI_Orbital_"+role)):
                raise RuntimeError(f"Missing original clothing assets for {role}")
    for role, name, path in plan:
        flight = local_wear(role)
        if flight not in parents:
            parents[flight] = master(flight)
        mi = instance(parents[flight], role)
        if cloth_only:
            continue
        # The UE export carries the full hierarchy. Keep the original MetaHuman
        # skeleton immutable even if an FBX exporter adds a root transform.
        mesh = import_mesh(name, path)
        if not mesh or not isinstance(mesh, unreal.SkeletalMesh):
            raise RuntimeError(f"{name} did not import as a skeletal mesh")
        slots = list(mesh.get_editor_property("materials"))
        civil = PROFILES[role][0] in CIVILIAN
        if len(slots) != (1 if PROFILES[role][0] == "deck" else 2):
            raise ValueError(f"Unexpected surface count in {name}, got {len(slots)} materials")
        # Use a valid skin by default. Runtime copies the assembled person's
        # actual material onto the hands, including their own complexion.
        if civil:
            forms = json.loads((ROOT / "SourceAssets/reference/tailoring/forms.json").read_text(encoding="utf8"))
            meshes = forms[form_name(role)]["Body"]
            body = ASSETS.load_asset(meshes["package"])
            skin = body.get_editor_property("materials")[0].get_editor_property("material_interface")
            if not skin or not str(slots[1].get_editor_property("material_slot_name")).startswith("CivilianHands"):
                raise RuntimeError(f"Missing skin or invalid slot order in {name}")
            slots[1].set_editor_property("material_interface", skin)
        elif len(slots) == 2:
            if not str(slots[1].get_editor_property("material_slot_name")).startswith("OrbitalPack"):
                raise RuntimeError(f"Missing pack or invalid slot order in {name}")
            slots[1].set_editor_property("material_interface", mi)
        slots[0].set_editor_property("material_interface", mi)
        mesh.set_editor_property("materials", slots)
        if hasattr(mesh, "get_bounds"):
            bound = mesh.get_bounds().box_extent.z
            if not 52. < bound < 108.:
                raise ValueError(f"Bad imported height for {role}, extent {bound}")
            unreal.log(f"[Orbital] {role} height {bound*2.:.1f} cm")
        skeleton = mesh.get_editor_property("skeleton")
        if not skeleton or not ASSETS.save_loaded_asset(skeleton, only_if_is_dirty=False):
            raise RuntimeError(f"Missing skeleton for {name}")
        if not ASSETS.save_loaded_asset(mesh, only_if_is_dirty=False):
            raise RuntimeError(f"Could not save {name}")
        unreal.log(f"[Orbital] Imported {name}, {mi.get_name()}, {mesh.get_editor_property('skeleton').get_path_name()}")
        unreal.SystemLibrary.collect_garbage()
    unreal.log(f"[Orbital] Finished {len(plan)} wardrobe imports (fabric only {cloth_only})")


if __name__ == "__main__":
    import unreal
    ASSETS = unreal.EditorAssetLibrary
    EDIT = unreal.MaterialEditingLibrary
    TOOLS = unreal.AssetToolsHelpers.get_asset_tools()
    main()

