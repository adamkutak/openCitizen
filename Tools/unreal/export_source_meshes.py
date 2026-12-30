"""Writes the full models of meshes in the game as .glb files, for those whose source file is gone (paints as names alone, no textures).

  export_source_meshes.py LIST FOLDER        LIST: one /Game/... mesh a line
"""
from __future__ import annotations

import sys
from pathlib import Path

import unreal


def main() -> None:
    names, folder = Path(sys.argv[1]).read_text(encoding="utf-8").split(), Path(sys.argv[2])
    folder.mkdir(parents=True, exist_ok=True)
    look = unreal.GLTFExportOptions()
    look.set_editor_property("export_source_model", True)
    look.set_editor_property("export_uniform_scale", .01)
    look.set_editor_property("export_proxy_materials", False)
    look.set_editor_property("bake_material_inputs", unreal.GLTFMaterialBakeMode.DISABLED)
    look.set_editor_property("texture_image_format", unreal.GLTFTextureImageFormat.NONE)
    lost = []
    for name in names:
        mesh = unreal.EditorAssetLibrary.load_asset(name)
        file = folder/(name.rsplit("/", 1)[1]+".glb")
        done = isinstance(mesh, unreal.StaticMesh) and unreal.GLTFExporter.export_to_gltf(mesh, str(file), look, set())
        if not (done and file.exists()):
            lost.append(name)
            continue
        slots = [str(s.get_editor_property("material_slot_name")) for s in mesh.get_editor_property("static_materials")]
        file.with_suffix(".slots.txt").write_text("\n".join(slots)+"\n", encoding="utf-8")       # (the file carries the names of the paints, not of the slots)
        unreal.log(f"[export] {name}: {file.stat().st_size/1e6:.1f} MB")
    if lost:
        raise RuntimeError(f"not written: {lost}")


if __name__ == "__main__":
    main()
