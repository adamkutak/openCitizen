"""Compile the two orbital destinations and audit their physical routes."""
from __future__ import annotations

import argparse
from hashlib import sha256
import json
from pathlib import Path

from . import clearance, fittings, lighting, routes
from .deck_survey import MeshDirectory
from .kit import KIT, MANIFEST
from .station import PLACES, Station

APART=Path(__file__).with_name("apart.json")


def validate_kit(folder):
    manifest=json.loads((folder/MANIFEST).read_text())
    for q in manifest["parts"]:
        sig=sha256((folder/(q["id"]+".glb")).read_bytes())
        if "collision_triangles" in q:
            sig.update((folder/(q["id"]+"_c.glb")).read_bytes())
        if sig.hexdigest()!=q["signature"]:
            raise ValueError(f"Run orbital_decks.kit to regenerate {q['id']}")


def assemble(industrial=False,kit=KIT):
    m=Station(industrial,kit)
    m.external()
    m.interior()
    m.furnishings()
    # The vending machines have their screens on the side of local -Y.
    ids=m.site["block_part_ids"]
    for row in m.site["instances"]:
        if ids[row[0]]=="mkl_vending_dispenser_unit":
            row[5]=(row[5]+180.)%360.
    part_planes(m.site)
    lighting.illuminate(m)
    routes.anchors(m)
    routes.walks(m)
    m.site["room_directory"]=m.rooms
    stand_apart(m)
    return m


def stand_apart(m,table=APART):
    """A few millimetres for whole pieces whose surfaces lie in one plane with a neighbour's: they flickered. Found by Tools/qa/keep_apart.py from the
    game's own models. Furniture comes up out of the floor, a piece with a floor of its own goes down behind the other."""
    if not table.exists():
        return
    ids,left=m.site["block_part_ids"],{}
    for part,rows in json.loads(table.read_text()).get(m.slug,{}).items():
        for x,y,z,*by in rows:
            left.setdefault((part,round(x,3),round(y,3),round(z,3)),[]).append(by)
    for row in m.site["instances"]:
        by=left.get((ids[row[0]],*(round(v,3) for v in row[2:5])))
        if by:
            row[2:5]=[round(a+b,4) for a,b in zip(row[2:5],by.pop(0))]
    for room in m.rooms.values():
        room["center_xyz"]=m.site["instances"][room["instance"]][2:5]
    left=[k for k,by in left.items() if by]
    if left:
        raise ValueError(f"{m.slug}: {len(left)} pieces of {table.name} are not where they were, run Tools/qa/keep_apart.py again: {left[:3]}")


def part_planes(site):
    """Pieces that share a plane flicker. The seals between hangar and galleria stand on each other, each with a floor and a ceiling, and
    the upper row reaches 2 m down over them: every row a little behind the one under it, the lowest under the decks."""
    ids=site["block_part_ids"]
    for row in site["instances"]:
        part=ids[row[0]]
        if part=="oim_interior_wall_bulkhead_cap_8m" and row[2]==-215.9:
            if row[4]==5.36:
                row[2]=-215.93
            elif row[4] in (-4.64,3.36):
                row[2]=-215.915
                row[3]+=.012 if row[3]>0. else -.012
                row[4]=3.366 if row[4]>0. else -4.646
            elif row[4]==-8.64:
                row[4]=-8.652
        elif part=="orb4_armored_observatory_dome_48m" and row[4]==44.5:
            row[4]=44.52        # its floor lay in the ring of the hub


def audit(m,src):
    # Any package, door or deck failure aborts before either file is written.
    s=m.site
    s["orbital_validation"]={
        "instances_by_group":dict(m.layers),
        "envelopes":clearance.envelopes(src,s),
        "freight_envelopes":clearance.freight_envelopes(src,s),
        "stairs":clearance.stair_checks(src,s),
        "interaction_entries":fittings.survey(src,m),
        "collision":routes.audit(src,m),
        "render":routes.audit(src,m,collision=False)}
    return s


def serialise(site):
    return json.dumps(site,ensure_ascii=False,allow_nan=False,separators=(",",":"))+"\n"


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kit-dir",type=Path,default=KIT)
    parser.add_argument("--out-dir",type=Path,default=PLACES)
    args=parser.parse_args()
    validate_kit(args.kit_dir)
    source=MeshDirectory(args.kit_dir)
    files={}
    for industrial in (False,True):
        station=assemble(industrial,args.kit_dir)
        site=audit(station,source)
        files[station.slug+".json"]=serialise(site)
        report=site["orbital_validation"]
        print(station.slug,len(site["instances"]),"parts",len(station.rooms),"spaces",
              len(site["npc_spots"]),"staff",report["interaction_entries"]["seats"],"seats",
              "checks",report["collision"],report["render"],flush=True)
    args.out_dir.mkdir(parents=True,exist_ok=True)
    for name,body in files.items():
        (args.out_dir/name).write_text(body,encoding="utf-8")


if __name__=="__main__":
    main()

