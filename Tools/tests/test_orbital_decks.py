"""Shipping layouts, waypoints, furniture and physical envelopes for both orbit stations."""
from __future__ import annotations

import json
import math
from pathlib import Path
import re
import unittest

import numpy as np

from Tools.unreal import import_orbital_decks as importer
from Tools.world.orbital_decks import build, carriage, clearance, fittings
from Tools.world.orbital_decks.deck_survey import CALIBRATION, FLOOR, ROOT, MeshDirectory, Section
from Tools.world.orbital_decks.kit import KIT, MANIFEST
from Tools.world.orbital_decks.parts import BAR, FOLDER, package
from Tools.world.orbital_decks.station import FRESH, PLACES, SOURCES

SOURCE = ROOT/"Source/SpaceGame/Private"


def load(name):
    return json.loads((PLACES/(name+".json")).read_text())


def length(a,b):
    return math.dist(a,b)


class OrbitalDeckReports(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.ports = [load(name) for name in FRESH]

    def test_preserved_pad_and_approach_and_fallback(self):
        mode=(SOURCE/"SpaceGameMode.cpp").read_text()
        driver=(SOURCE/"SpaceOrbitalShuttle.cpp").read_text()
        for name,origin,s in zip(FRESH,SOURCES,self.ports):
            v6=load(origin)
            self.assertNotEqual(name,origin)
            self.assertEqual(s["built_from"],v6["name"])
            self.assertEqual(s["approach"],v6["approach"])
            self.assertEqual(s["pads"][0]["centre"],v6["pads"][0]["centre"])
            for p,old in zip(s["pads"],v6["pads"]):
                self.assertEqual(p["size_m"],old["size_m"])
                self.assertEqual(p["clear_height_m"],old["clear_height_m"])
            self.assertIn(f'TEXT("{name}"), TEXT("{origin}")',mode)
            self.assertTrue(s["in_orbit"])
            self.assertFalse(s["auto_support_pylons"])
            self.assertEqual(s["orbital_schema_version"],importer.SCHEMA)
        self.assertIn('TEXT("LegacyOrbitalDecks")',driver)
        self.assertIn('Kit(Report, TEXT("orbital_kit"))',driver)
        self.assertIn('Kit(Report, TEXT("blocks"))',driver)
        self.assertEqual(importer.FOLDER,FOLDER)

    def test_every_module_resolves_and_has_a_room_or_an_instanced_use(self):
        used = set()
        for site in self.ports:
            self.assertEqual(len(site["blocks"]),len(set(site["block_part_ids"])))
            self.assertEqual(len(site["blocks"]),len(site["block_part_ids"]))
            self.assertEqual(set(range(len(site["blocks"]))),{p[0] for p in site["instances"]})
            for i,pid in enumerate(site["block_part_ids"]):
                path=site["blocks"][i]
                self.assertTrue(path.endswith(f"/SM_{pid}.SM_{pid}"),path)
                if path.startswith(FOLDER):
                    used.add(package(pid).split(".")[0])
            for key in ("car","glass","leaf","leaf_glass"):
                used.add(site["rim_shuttle"][key].split(".")[0])
            used.add(site["dispatch"]["tender"].split(".")[0])
            for room in site["room_directory"].values():
                row=site["instances"][room["instance"]]
                self.assertEqual(room["center_xyz"],row[2:5])
                self.assertEqual(room["mesh_id"],site["block_part_ids"][row[0]])
        self.assertGreaterEqual(len(used),40)
        self.assertEqual(used,set(self.ports[0]["orbital_kit"]))
        self.assertEqual(used,set(self.ports[1]["orbital_kit"]))
        common={"capital_hangar","galleria_concourse","observation_lounge","tactical_ops","crew_quarters",
                "medbay","cantina","sundial","boarding_lounge","drydock","transfer","outer_berth"}
        for site,diff in zip(self.ports,({"crew_mess","operations"},{"assay_lab","workshop"})):
            self.assertTrue((common|diff)<=set(site["room_directory"]))
            self.assertTrue((common|diff)<=set(site["player_spots"]))

    def test_first_shift_has_room_for_the_two_seed_parities(self):
        for site in self.ports:
            walks=site["walk_paths"]
            self.assertGreaterEqual(len(walks),14)
            self.assertGreaterEqual(len(walks),35)
            self.assertEqual(site["seeded_staff_count"],32)
            self.assertIn("!OrbitalShuttle && Paths.Num()", (SOURCE/"SpaceSite.cpp").read_text())
            self.assertEqual(len(set(q["name"] for q in walks)),len(walks))
            roster=site["npc_spots"]
            self.assertEqual(len({q["id"] for q in roster}),len(roster))
            self.assertGreaterEqual(len(roster),30)
            self.assertTrue({"dock_master","mechanic","bartender","trader","guard","medbay_medic"}
                            <= {q["role"] for q in roster})
            for q in roster:
                self.assertAlmostEqual(math.hypot(*q["facing"]),1.,places=5)
            for seed in (0,1):
                pts=[q["point"] for q in roster]
                for path in walks[:14]:
                    points=path["points"]
                    for i in range(2):
                        n=(i*(len(points)//2)+(site["seeded_staff_count"]+i+1+seed)%2)%len(points)
                        pts.append(points[n])
                self.assertGreater(min(length(p,q) for i,p in enumerate(pts) for q in pts[:i]),.75)
            for path in walks:
                self.assertGreaterEqual(len(path["points"]),3)
                for point in path["points"]:
                    # Dispatch sits behind the far platform. No walking
                    # path can cut across the moving tram's footprint.
                    x=point[0]
                    ends=site["rim_shuttle"]["stops_x_m"]
                    if ends[0]-4.72<x<ends[1]+4.72:
                        self.assertTrue(point[1]<site["rim_shuttle"]["gate_y_m"]-.7
                                        or point[1]>84.,(path["name"],point))

    def test_each_counter_has_real_stools_and_a_staff_member_on_the_other_side(self):
        for site in self.ports:
            staff={q["id"]:q for q in site["npc_spots"]}
            placements=list(fittings.placements(site))
            counts=site["orbital_validation"]["interaction_entries"]
            self.assertEqual(counts["disabled"],0)
            self.assertEqual(counts["authored"],len(placements))
            self.assertEqual(counts["seats"],sum(bool(q[2]["seat_hip_local_m"]) for q in placements))
            self.assertGreaterEqual(counts["seats"],120)
            self.assertEqual({q["id"] for q in site["drink_service"]},{"galleria","panorama"})
            for service in site["drink_service"]:
                marker=site["player_spots"][service["id"]+"_drinks"]
                worker=staff[service["worker"]]
                self.assertEqual(worker["role"],"bartender")
                entries={slot["slot_name"]:p for i,pid,slot,p in placements if i==service["instance"] and pid==BAR}
                self.assertEqual(set(entries),{"bartender_station","bar_stool_0","bar_stool_1","bar_stool_2"})
                self.assertLess(length(entries["bartender_station"],worker["point"]),.27)
                self.assertLess(length(entries["bar_stool_1"],marker["point"]),.03)
                self.assertLess(float(np.dot(worker["facing"],marker["facing"])),-.98)
                self.assertLess(length(worker["point"],marker["point"]),2.48)

    def test_customers_queue_on_the_open_side_of_each_assigned_counter(self):
        for site in self.ports:
            waits=[]
            for marker,p in site["player_spots"].items():
                if not marker.startswith("orbit_queue_"):
                    continue
                _,_,worker,lane=marker.split("_")
                self.assertIn(lane,("0","1"))
                person=site["npc_spots"][int(worker)]
                delta=np.subtract(p["point"],person["point"])
                self.assertGreater(float(delta@person["facing"]),1.45,person)
                self.assertLess(np.linalg.norm(delta),5.5)
                self.assertLess(float(delta@p["facing"])/np.linalg.norm(delta),-.995)
                self.assertGreater(min(length(p["point"],q) for q in waits) if waits else 10.,.91)
                waits.append(p["point"])
            self.assertEqual(len(waits),28)
            for person in site["npc_spots"][32:]:
                self.assertGreater(min(length(person["point"],q) for q in waits),.91)
            for service in site["drink_service"]:
                point=site["player_spots"][service["id"]+"_drinks"]["point"]
                self.assertGreater(min(length(point,q) for q in waits),1.17)

    def test_full_deck_field_and_step_limits(self):
        for site in self.ports:
            v=site["orbital_validation"]
            self.assertEqual(set(v["envelopes"]),{"hangar_01","outer_berth_02","approach","car","doors"})
            self.assertEqual(set(v["stairs"]),{s.name for s in clearance.steps()})
            for k in ("render","collision"):
                self.assertGreaterEqual(v[k]["min_stand_m"],.37)
                self.assertGreaterEqual(v[k]["min_path_m"],.48)
                self.assertGreaterEqual(v[k]["samples"],28_000)
            for q in v["stairs"].values():
                self.assertLess(q["max_step_m"],.27)
                self.assertGreater(q["confirmed_head_m"],2.2)
                self.assertGreater(q["width_m"],1.4)
            points=[p["point"] for p in site["npc_spots"]+list(site["player_spots"].values())]
            for box in v["envelopes"].values():
                points.extend([box["min_xyz"],box["max_xyz"]])
            self.assertLess(max(math.hypot(*q[:2]) for q in points),750.)
            self.assertLess(max(abs(q[2]) for q in points),115.)

    def test_stops_line_up_with_every_gate_and_guide_rails_have_no_gap(self):
        for site in self.ports:
            guide=site["rim_shuttle"]
            stops=guide["stops_x_m"]
            groups={k:[r for r in site["instances"] if site["block_part_ids"][r[0]]==k]
                    for k in ("od01_stop","od01_shutter","od01_gallery","od01_transfer")}
            self.assertEqual([r[2] for r in groups["od01_stop"]],stops)
            self.assertGreater(stops[1]-stops[0],460.)
            track=[r[2] for r in groups["od01_gallery"]]
            # (Neighbours stand a few millimetres apart so that their faces do not flicker: apart.json.)
            self.assertTrue(np.all(np.abs(np.diff(track)-12.)<.005))
            self.assertEqual({round(r[2],1) for r in groups["od01_shutter"]},{round(x,1) for x in track}-{round(x,1) for x in stops})
            self.assertEqual({r[3] for r in groups["od01_stop"]},{guide["gate_y_m"]})
            self.assertAlmostEqual(track[-1]+14.,groups["od01_transfer"][0][2],delta=.005)
            self.assertAlmostEqual(guide["car_floor_m"],carriage.CAR_DECK_Z)

    def test_runtime_prop_scaling_parity(self):
        text=(SOURCE/"SpaceSite.cpp").read_text()
        scales={k:tuple(map(float,scale.split(","))) for k,scale in
                re.findall(r'TEXT\("([^"]+)"\),\s+FVector\(([0-9. ,]+)\)',text)}
        used={pid for site in self.ports for pid in site["block_part_ids"]}
        self.assertEqual(CALIBRATION,{k:v for k,v in scales.items() if k in used and v!=(1.,1.,1.)})


@unittest.skipUnless((KIT/MANIFEST).is_file(),"Compile the OrbitalDecks geometry for the physical checks")
class OrbitalDeckPhysical(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.source=MeshDirectory(KIT)

    def test_editor_import_contract_and_glass(self):
        groups=importer.validate(KIT)
        self.assertEqual(len(groups),53)
        self.assertEqual(sum(bool(g.get("collision_triangles")) for g in groups),37)
        for q in groups:
            self.assertLess(len(q["materials"]),64)
            if q["glass"]:
                self.assertEqual(q["materials"],[importer.GLASS])
                self.assertNotIn("collision_triangles",q)

    def test_balcony_insert_allows_view_and_prevents_falling(self):
        site=load("orbit_highport")
        # Inserts span the level two railing. Keep the visual metal out of
        # the sight line down through the central bay.
        for y in (6.35,-6.35):
            lo=(-194.22,y-.139,FLOOR+5.43)
            hi=(-193.71,y+.139,FLOOR+5.93)
            def hits(collision):
                for i,t in self.source.query(site,lo,hi,collision):
                    pid=site["block_part_ids"][site["instances"][i][0]]
                    t=t[((t.min(axis=1)<hi)&(t.max(axis=1)>lo)).all(axis=1)]
                    for tri in t:
                        if np.ptp(tri[:,0])>=2.:
                            yield pid
            self.assertIn("od01_galleria_glass",set(hits(False)))
            self.assertNotIn("od01_galleria",set(hits(False)))
            self.assertIn("od01_galleria",set(hits(True)))

    def test_staff_face_is_clear_of_overhead_menu(self):
        site=load("orbit_anchorage")
        cook=next(q for q in site["npc_spots"] if q["id"]=="ramen_cook")
        position=np.array(cook["point"])
        for c in (False,True):
            lo=position+[-.193,-2.83,1.37]
            hi=position+[.185,.131,1.818]
            for i,t in self.source.query(site,lo,hi,c):
                pid=site["block_part_ids"][site["instances"][i][0]]
                self.assertFalse(np.any(((t.min(axis=1)<hi)&(t.max(axis=1)>lo)).all(axis=1)),pid)
        part=site["blocks"][site["block_part_ids"].index(importer.NOODLES)]
        self.assertTrue(part.startswith(FOLDER+"/"))

    def test_route_from_public_floor_to_each_counter(self):
        site=load("orbit_highport")
        for start,end,h in (((-197.726,9.974),(-201.447,7.562),5.07),
                            ((-206.93,3.589),(-206.367,7.216),0.),
                            ((120.,65.7),(120.193,61.277),.16)):
            lo=np.minimum(start,end)-1.
            hi=np.maximum(start,end)+1.
            for c in (True,False):
                plan=self.source.project(site,Section((*lo,*hi),FLOOR+h,res=44),c)
                samples=tuple(np.array([plan.grid(x,y) for x,y in np.linspace(start,end,161)]).T)
                self.assertGreater(plan.clear[samples].min(),.55)
                self.assertLess(np.max(np.abs(np.diff(plan.elevation[samples]))),.20)

    def test_regenerate_and_compare_both_complete_layouts(self):
        for i,name in enumerate(FRESH):
            m=build.assemble(bool(i))
            site=build.audit(m,self.source)
            self.assertEqual(build.serialise(site),(PLACES/(name+".json")).read_text(),name)

    def test_rider_can_cross_only_at_an_open_docked_door(self):
        for industrial in (False,True):
            for dock in (0,1):
                for opened in (False,True):
                    m=build.assemble(industrial)
                    s=m.site
                    cfg=s["rim_shuttle"]
                    x=cfg["stops_x_m"][dock]
                    m.floor("od01_car",x,cfg["guide_y_m"])
                    for sign in (-1,1):
                        for y in (cfg["gate_y_m"],cfg["guide_y_m"]+cfg["door_y_m"]):
                            dx=cfg["leaf_x_m"]+(cfg["travel_m"] if opened else 0.)
                            m.floor("od01_leaf",x+sign*dx,y,180. if sign>0 else .0)
                    plan=self.source.project(s,Section((x-3.,69.,x+3.,80.),res=60))
                    for side in (-.34,.0,.34):
                        idx=np.array([plan.grid(x+side,y) for y in np.arange(71.15,77.16,.025)]).T
                        step=plan.elevation[tuple(idx)]
                        radius=plan.clear[tuple(idx)]
                        self.assertLess(np.max(np.abs(np.diff(step))),.22)
                        if opened:
                            self.assertGreater(radius.min(),.85)
                        else:
                            self.assertEqual(radius.min(),0.)
                            for y in (cfg["gate_y_m"],cfg["guide_y_m"]+cfg["door_y_m"]):
                                hit=plan.solid[plan.grid(x+side,y)]
                                self.assertGreater(hit,0)
                                self.assertEqual(s["block_part_ids"][s["instances"][hit-1][0]],"od01_leaf")


if __name__=="__main__":
    unittest.main()

