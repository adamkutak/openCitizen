"""The window of the player's own guns, drawn after the picture has been smoothed over time.
The pane they had (M_gun_glass, which others' guns keep) got into what the smoothing remembers, and a pale square stood in the grass
wherever the sight had just been. M_gun_glass_late is the same pane, drawn once the smoothing is done. SpaceCharacter.cpp puts it on.
"""
import os
import sys
import unreal

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)
import build_content as B

FOLDER = "/Game/Weapons/Space"


def was():
    """Colour and roughness as the present pane has them (from the weapons' own table)."""
    glass = B.ASSETS.load_asset(f"{FOLDER}/M_gun_glass")
    if glass is None:
        raise RuntimeError("M_gun_glass is not there")
    color = B.EDIT.get_material_property_input_node(glass, unreal.MaterialProperty.MP_BASE_COLOR)
    rough = B.EDIT.get_material_property_input_node(glass, unreal.MaterialProperty.MP_ROUGHNESS)
    c = color.get_editor_property("constant")
    return (c.r, c.g, c.b), rough.get_editor_property("r")


def pane(name, color, rough):
    m, path = B.material_asset(FOLDER, name)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("translucency_lighting_mode", unreal.TranslucencyLightingMode.TLM_SURFACE)
    B.connect_property(B.color_node(m, color, 0), "", unreal.MaterialProperty.MP_BASE_COLOR)
    # What is drawn that late is not held against the depth of the picture (BasePassRendering.cpp, CreateTranslucencyAfterMotionBlurProcessor): the window would show
    # through the frame, the hand and every wall. So the pane asks for itself: gone wherever something stands nearer.
    scene = B.expr(m, unreal.MaterialExpressionSceneDepth, -1000, 150)
    own = B.expr(m, unreal.MaterialExpressionPixelDepth, -1000, 250)
    gap = B.expr(m, unreal.MaterialExpressionSubtract, -800, 150)
    B.EDIT.connect_material_expressions(scene, "", gap, "A")
    B.EDIT.connect_material_expressions(own, "", gap, "B")
    steep = B.expr(m, unreal.MaterialExpressionMultiply, -650, 150)
    steep.set_editor_property("const_b", 4.0)
    B.EDIT.connect_material_expressions(gap, "", steep, "A")
    near = B.expr(m, unreal.MaterialExpressionAdd, -520, 150)
    near.set_editor_property("const_b", 1.0)
    B.EDIT.connect_material_expressions(steep, "", near, "A")
    kept = B.expr(m, unreal.MaterialExpressionSaturate, -400, 150)
    B.EDIT.connect_material_expressions(near, "", kept, "")
    seen = B.expr(m, unreal.MaterialExpressionMultiply, -250, 150)
    seen.set_editor_property("const_b", 0.22)
    B.EDIT.connect_material_expressions(kept, "", seen, "A")
    B.connect_property(seen, "", unreal.MaterialProperty.MP_OPACITY)
    B.connect_property(B.constant(m, rough, 250), "", unreal.MaterialProperty.MP_ROUGHNESS)
    B.connect_property(B.constant(m, 0.6, 350), "", unreal.MaterialProperty.MP_SPECULAR)
    return m, path


def told(m, key, value):
    m.set_editor_property(key, value)
    got = m.get_editor_property(key)
    if got != value:
        raise RuntimeError(f"{m.get_name()}: {key} is {got}, not {value}")
    unreal.log(f"[gun glass] {m.get_name()}: {key} = {got}")


def main():
    color, rough = was()
    unreal.log(f"[gun glass] the present pane: colour {color}, roughness {rough}")
    m, path = pane("M_gun_glass_late", color, rough)
    told(m, "translucency_pass", unreal.MaterialTranslucencyPass.MTP_AFTER_MOTION_BLUR)
    B.finish(m, path)
    unreal.log("[script] done")


if __name__ == "__main__":
    main()
