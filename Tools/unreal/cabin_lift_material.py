"""Gives M_SpaceGame_Emissive the parameters "CabinLift" (one as it stands), "CabinFrom" and "CabinTo": SpaceSeatLevel.cpp runs up the light lines
and lamp glasses that lie in this box of the piece's own space.

The Wyvern's lines from hull to dash are one mesh with one paint, and only those behind the cockpit door go up by day (SpaceOneEye.h). The box is empty
as it stands, so nothing else changes. tiered_materials.py builds the same graph afresh. Safe to run twice.
"""
from __future__ import annotations

import unreal

PATH = "/Game/Materials/PBR/M_SpaceGame_Emissive"
CODE = """float3 inside = step(CabinFrom.xyz, Place) * step(Place, CabinTo.xyz);
return Light * lerp(1., CabinLift, inside.x * inside.y * inside.z);"""


def add(material, before, pin: str):
    """Puts the box behind this light; gives the node whose output is the new light."""
    edit = unreal.MaterialEditingLibrary
    place = edit.create_material_expression(material, unreal.MaterialExpressionLocalPosition, 200, 260)
    lift = edit.create_material_expression(material, unreal.MaterialExpressionScalarParameter, 200, 360)
    lift.set_editor_property("parameter_name", "CabinLift")
    lift.set_editor_property("default_value", 1.)
    ends = []
    for k, (name, at) in enumerate((("CabinFrom", 1.), ("CabinTo", 0.))):
        end = edit.create_material_expression(material, unreal.MaterialExpressionVectorParameter, 200, 460 + 160 * k)
        end.set_editor_property("parameter_name", name)
        end.set_editor_property("default_value", unreal.LinearColor(at, at, at, 0.))
        ends.append(end)
    box = edit.create_material_expression(material, unreal.MaterialExpressionCustom, 460, 60)
    box.set_editor_property("code", CODE)
    box.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    names, inputs = ("Light", "Place", "CabinLift", "CabinFrom", "CabinTo"), []
    for name in names:
        pin_in = unreal.CustomInput()
        pin_in.set_editor_property("input_name", name)
        inputs.append(pin_in)
    box.set_editor_property("inputs", inputs)
    for name, node, out in zip(names, (before, place, lift, *ends), (pin, "", "", "", "")):
        if not edit.connect_material_expressions(node, out, box, name):
            raise RuntimeError(f"{name} could not be connected")
    return box


def run():
    edit, out = unreal.MaterialEditingLibrary, unreal.MaterialProperty.MP_EMISSIVE_COLOR
    material = unreal.load_asset(PATH)
    if material is None:
        raise RuntimeError(f"missing {PATH}")
    if "CabinLift" in [str(name) for name in edit.get_scalar_parameter_names(material)]:
        unreal.log("[cabin lift] is in the material already")
        return
    before, pin = edit.get_material_property_input_node(material, out), str(edit.get_material_property_input_node_output_name(material, out))
    if before is None:
        raise RuntimeError("the light paint has no light")
    if not edit.connect_material_property(add(material, before, pin), "", out):
        raise RuntimeError("the box could not be connected")
    edit.recompile_material(material)
    if not unreal.EditorAssetLibrary.save_asset(PATH, only_if_is_dirty=False):
        raise RuntimeError(f"could not save {PATH}")
    unreal.log(f"[cabin lift] saved {PATH}")


if __name__ == "__main__":
    run()
