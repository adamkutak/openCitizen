"""Small native regressions for contact, view focus and the character rig."""
import math
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class TestCharacterStride(unittest.TestCase):
    def test_opposite_leads_and_multi_step_clips(self):
        from Tools.qa.fit_stride_library import measure

        for strides in (1, 2, 3, 4):
            for start in (-.32, .21):
                rows = []
                for i in range(121):
                    row = []
                    for side in (0., .5):
                        angle = (i * strides / 120 - start + side) * math.tau
                        row += [0., 30. * math.cos(angle), 7. * (1. - math.sin(angle))]
                    rows.append(row)
                count, distance, lead, heading = measure(
                    {"bones": ["ball_l","ball_r"], "duration": strides, "track": rows})
                self.assertEqual(count, strides)
                self.assertAlmostEqual(start, lead, places=3)
                self.assertAlmostEqual(heading, 0., places=3)
                self.assertTrue(145. < distance < 194.)

    def test_swing_detector_respects_pose_time_and_rotation(self):
        from Tools.qa.motion_review import swing_interruptions

        # Same low crossover sampled with the timing of live take 86.
        # The second interval slows to a quarter of the entry speed.
        def take(ys):
            return [dict(frame=i, pose_time=t, grounded=1, sequence="walk",
                         root_x=0., root_y=156.*t, root_z=0.,
                         toe_l_x=12., toe_l_y=y, toe_l_z=4.,
                         toe_r_x=-12., toe_r_y=0., toe_r_z=3.)
                    for i,(t,y) in enumerate(zip((.9664,.9957,1.023,1.0494),ys))]
        rows=take([154.15,170.07,173.88,197.86])
        pauses=swing_interruptions(rows)
        self.assertEqual(len(pauses),1)
        self.assertEqual(pauses[0]["frame"],2)
        self.assertGreater(pauses[0]["lost_cm"],10.)
        self.assertFalse(swing_interruptions(take([154.15,170.07,184.88,199.42])))
        self.assertFalse(swing_interruptions(take([154.15,170.07,173.88,157.86])))
        rows[1]["grounded"]=0
        self.assertFalse(swing_interruptions(rows))

    def test_parallel_camera_uses_the_completed_move(self):
        from Tools.qa.motion_review import camera_tracking

        path = [0.,0.,4.,9.,13.,20.,24.,24.]
        def shot(positions):
            return [dict(root_x=10.,root_y=s,eye_x=-313.,eye_y=48.+e)
                    for s,e in zip(path,positions)]
        same = camera_tracking(shot(path))
        self.assertEqual(same["model"],"current")
        self.assertEqual(same["step_cm_max"],0.)
        late = camera_tracking(shot([0.]+path[:-1]))
        self.assertEqual(late["model"],"previous")
        self.assertGreater(late["step_cm_max"],3.)
        self.assertEqual(camera_tracking(shot([0.]*8))["model"],"stationary")
        path = list(range(9))
        self.assertEqual(camera_tracking(shot(path))["model"],"indeterminate")
        self.assertIsNone(camera_tracking([dict(root_x=0.,root_y=0.)]*8))
        self.assertIsNone(camera_tracking([dict(r, first_person=1) for r in shot(path)]))
        frames = shot(path)
        frames[2]["eye_x"] = ""
        frames[3]["eye_x"] = "nan"
        self.assertEqual(camera_tracking(frames)["samples"],6)

    def test_dynamic_foot_release(self):
        self._compile("FootRelease")

    def test_toe_telemetry_over_step(self):
        from Tools.qa.motion_review import foot_contacts

        # A five cm step splits the contacts in the fixed frame. It must
        # not hide movement in the surface-relative channel.
        rows = [dict(time=i*.02, dt=.02, grounded=1, toe_l_x=i, toe_l_y=0,
                     toe_l_z=2.8+(5 if i>=6 else 0), floor_l=str(5 if i>=6 else 0))
                for i in range(15)]
        self.assertEqual(foot_contacts(rows, "toe_l")["slip_cm_max"], 5.)
        result = foot_contacts(rows, "toe_l", relative=True)
        self.assertEqual(result["slip_cm_max"], 14.)
        self.assertEqual(result["low_cm_p01"], 2.8)
        rows[6]["floor_l"] = ""
        self.assertEqual(foot_contacts(rows, "toe_l", True)["stance_intervals"], 2)
        for r in rows:
            del r["floor_l"]
        self.assertFalse(foot_contacts(rows, "toe_l", True))

    def test_runtime(self):
        self._compile("Stride")

    def test_motion_clock(self):
        from Tools.qa.motion_review import describe, height_residual
        rows = []
        t = 0.
        for dt in (.027, .017, .041, .026, .019, .024, .034, .038):
            row = dict(time=t+dt, dt=dt, grounded=1, sequence="run", matched=0)
            for name in ("root","hips","head","hand_l","hand_r","toe_l","toe_r","eye"):
                row.update({name+"_x": t*320., name+"_y": 0., name+"_z": t*64.})
            rows.append(row)
            t += dt
        self.assertEqual(describe(rows)["speed_cm_s_p50"], 320.)
        self.assertEqual(height_residual(rows,"eye_z")["cm_max"], 0.)
        rows[3]["eye_z"] += 16.
        self.assertEqual(height_residual(rows,"eye_z")["cm_max"], 16.)
        for r in rows:
            r["pose_time"] = r["time"]-r["dt"]
            del r["dt"]
        self.assertEqual(describe(rows)["speed_cm_s_p50"], 320.)

    def test_stair_lapses(self):
        from Tools.qa.motion_review import stair_lapses
        poses = [dict(pose_time=t, hips_z=t*90., profile=1, grounded=1, rise_rate=90.)
                 for t in (.00, .03, .07, .10, .15, .19, .24, .28)]
        for index in (1, 3, 4, 6):
            poses[index]["profile"] = 0
        poses[1].update(hips_z=16.7, frame=75)
        poses[7]["rise_rate"] = -90.
        self.assertEqual(stair_lapses(poses), [dict(frame=75, time_s=.03, hip_error_cm=14.)])
        poses[1]["grounded"] = 0
        self.assertFalse(stair_lapses(poses))

    def test_resident_tracker(self):
        from Tools.qa.motion_review import resident_performance, support
        rows = [dict(pose_time=t, fixation_x=2., fixation_z=0., speaking=0, glancing=0, balance=1.3,
                     turn_speed=82., look_yaw=22., face_yaw="")
                for t in (.03, .05, .13, .16, .22, .27, .29, .31)]
        rows[1].update(fixation_x=.25, fixation_z=-5.7, face_yaw=19.)
        rows[2].update(fixation_x=.25, fixation_z=-5.7, face_yaw=-7.)
        for i in (3,4,5,6,7):
            rows[i].update(fixation_x=-1.9, speaking=1)
        for i in (0,1,2,6):
            rows[i]["glancing"]=1
        rec = resident_performance(rows)
        self.assertEqual(rec["observed_frames"], 2)
        self.assertEqual(rec["observed_head_deg_p95"], 18.4)
        self.assertEqual(rec["glances_s"], [[.03, .16], [.29, .31]])
        self.assertEqual(rec["speaking_s"], .15)
        self.assertEqual(rec["eye_fixations"], 2)
        self.assertEqual(rec["listening_mouth_s"], .11)
        for scale in (.94, .97, 1., 1.03):
            row = dict(grounded=1, scale=scale, toe_l_z=2.44*scale, left_z=7.85*scale,
                       floor_l="0", heel_floor_l="0")
            self.assertEqual(support([row])["min_cm"], 0.)

    def test_corner_tracker(self):
        from Tools.qa.motion_review import resident_corner
        self.assertEqual(resident_corner([dict(pose_time=1.)]), {})
        rows = [dict(pose_time=n/20, bank=-n, twist=1+n, preview=21 if n==1 else 0,
                     body_yaw=math.remainder(177+2*n,360), spacing=151.-8*n, passing=n in (1,2),
                     spine_lean=3.*n, torsion=-2.*n) for n in range(5)]
        rec = resident_corner(rows)
        self.assertEqual(rec["nearest_cm"], 119.)
        self.assertEqual(rec["turn_speed_deg_s_p95"], 40.)
        self.assertEqual(rec["peak_lean_deg"], -4.)
        self.assertEqual(rec["observed_twist_deg_p95"], 7.6)
        self.assertEqual(rec["passing_look_s"], .1)
        self.assertEqual(rec["approach_to_lean_s"], .15)
        for row in rows:
            row.update(preview=0, bank=0, spacing="")
        control = resident_corner(rows)
        self.assertIsNone(control["nearest_cm"])
        self.assertIsNone(control["approach_to_lean_s"])

    def test_gaze_tracker(self):
        from Tools.qa.motion_review import gaze_review
        rows = [dict(time=i/20., actor=1, focused=1, solved=1, glance=0., blink=0., reading=0,
                     speaking=1, game=0, service=0, left_deg=1., right_deg=3., left_pitch=-1.,
                     right_pitch=-2., left_camera=14., right_camera=16., left_lid_cm=.7,
                     right_lid_cm=.9, goal_deg=3., vergence_deg=2.4) for i in range(36)]
        rows[4].update(left_deg=9., blink=.6)
        rows[8].update(glance=-.9, right_deg=12.)
        rows[11].update(left_deg="", right_deg="")
        rows[15].update(focused=0, solved=0)
        for i in range(18,36):
            rows[i].update(service=1, actor=2, time=3.+i/20.)
        rows[27].update(game=1)
        result = gaze_review(rows)
        self.assertEqual(result["focused"], 35)
        self.assertEqual(result["missing_pupil"], 1)
        self.assertEqual(set(result["phases"]), {"game","speaking","service"})
        self.assertEqual(result["phases"]["game"]["frames"], 1)
        self.assertEqual(result["settled"]["camera_p50_deg"], 15.)
        self.assertEqual(result["settled"]["target_p95_deg"], 3.)
        self.assertEqual(result["settled"]["pitch_bias_deg"], -1.5)
        self.assertEqual(result["settled"]["vergence_error_deg"], .6)
        self.assertIsNone(gaze_review(rows[:1])["settled"]["target_p50_deg"])
        for i, row in enumerate(rows):
            row.update(left_view_lid_cm=.68, right_view_lid_cm=.8,
                       left_brow_cm=2.+.1*i, right_brow_cm=2.6+.1*i, mouth_cm=4.+row["actor"],
                       turn_gap=i/20.-.5, throw_time=1.48 if i==27 else "")
        expressions = gaze_review(rows)["expression"]
        self.assertEqual(expressions["reveal"]["visible_lid_p50_cm"], .74)
        self.assertEqual(expressions["reveal"]["frames"], 1)
        self.assertGreater(expressions["handoff"]["brow_p90_p10_mm"], 0.)
        self.assertEqual(expressions["handoff"]["mouth_width_p90_p10_mm"], 0.)

    def test_reply_tracker(self):
        from Tools.qa.motion_review import reply_hands
        rows = [dict(time=(i+1)*.03, dt=.03, turn=1 if i<2 else 2, gesture=3, free=1,
                     weight=.81, left_x=.5, left_y=.58, right_x=.12, right_y=.70,
                     left_cm=1.3, right_cm=3.2) for i in range(6)]
        rows[0]["weight"] = .4
        rows[2]["left_x"] = .555
        rows[3]["free"] = 0
        rows[4].update(gesture=2, dt=.2, right_y=.32, left_cm=4.8)
        rows[5].update(gesture=2, right_y=.1, left_y=.8)
        result = reply_hands(rows)
        self.assertEqual((result["hands_free"], result["raised"], result["visible"]), (5, 4, 2))
        self.assertEqual(result["peak_wrist_step_cm"], 4.8)
        self.assertEqual(result["visible_s"], .13)
        self.assertEqual([(s["hand"], s["turn"], s["last_turn"]) for s in result["strokes"]],
                         [("both", 1, 2), ("right", 2, 2)])
        self.assertTrue(reply_hands(rows[1:])["strokes"][0]["already_raised"])
        self.assertEqual(reply_hands([dict(round=1, phase=2)]), {})

    def test_hand_swing_and_input_windows(self):
        from Tools.qa.motion_review import hand_swing, start_stop_contacts
        rows = [dict(pose_time=i*.025, grounded=1, toe_l_x=i, toe_l_y=0., toe_l_z=2.5,
                     toe_r_x=0., toe_r_y=0., toe_r_z=2.5, floor_l="0", floor_r="0")
                for i in range(52)]
        self.assertFalse(hand_swing(rows))
        self.assertFalse(start_stop_contacts(rows))
        for i, row in enumerate(rows):
            row.update(cmd_forward="1" if 2 <= i < 18 else "0", finger_joints="")
        for i in (3, 5):
            rows[i].update(finger_joints="16", extended_joints=str(i-3), min_flex_deg=str(-i))
        self.assertEqual(hand_swing(rows), dict(frames=2, joint_samples=32, extended_samples=2,
                                              extended_fraction=.0625, min_flex_deg=-5.))
        events = start_stop_contacts(rows)
        self.assertEqual(events, [
            dict(command="start", time_s=.05, frames=16, left_cm=15., right_cm=0.),
            dict(command="stop", time_s=.45, frames=26, left_cm=25., right_cm=0.)])
        for row in rows:
            row["floor_r"] = ""
        self.assertIsNone(start_stop_contacts(rows)[0]["right_cm"])

    def test_posture_transfer_detects_airborne_jump(self):
        from Tools.qa.motion_review import posture_transfers
        rows = [dict(frame=55+i, pose_time=.025*i, crouched=int(3 <= i < 16), grounded=1,
                     toe_l_x=-33 if i<3 else 22., toe_l_y=0., toe_l_z=9.9 if i==3 else 2.8,
                     toe_r_x=2. if i==16 else 0., toe_r_y=0., toe_r_z=2.8, floor_l="0", floor_r="")
                for i in range(60)]
        lower, rise = posture_transfers(rows)
        self.assertEqual(lower["frames"], 13)
        self.assertEqual(lower["left"], dict(peak_cm=55., frame=58, peak_cm_s=2200., slip_cm=0.))
        self.assertEqual(rise["right"]["peak_cm"], 2.)
        self.assertIsNone(rise["right"]["slip_cm"])
        self.assertEqual(rise["left"]["peak_cm"], 0.)
        self.assertFalse(posture_transfers([dict(pose_time=.01*i) for i in range(8)]))

    def test_bench_contact_windows(self):
        from Tools.qa.motion_review import bench_contacts
        rows = [dict(time=.025*i, clip="sit" if i<14 else "MH_int_sit_bench_sit_out_stand",
                     toe_l_x=i, toe_l_y=0, toe_l_z=2.4, toe_r_x=0, toe_r_y=0, toe_r_z=2.4)
                for i in range(20)]
        measured = bench_contacts(rows)
        self.assertEqual(measured["entry"]["left"]["slip_cm_max"], 13.)
        self.assertEqual(measured["rise"]["left"]["slip_cm_max"], 5.)
        rows[9].update(rising="1", feet="1", look_pitch="-1.10")
        measured = bench_contacts(rows)
        self.assertEqual(measured["entry"]["left"]["slip_cm_max"], 8.)
        self.assertEqual(measured["rise"]["left"]["slip_cm_max"], 10.)
        self.assertEqual(measured["planted_frames"], 1)
        self.assertEqual(measured["deepest_look_deg"], -63.)

    def test_stopped_contact(self):
        from Tools.qa.motion_review import support
        rows = [dict(pose_time=i*.02, grounded=1, root_x=8., root_y=2., root_z=135.,
                     toe_l_z=57.,toe_r_z=57.,left_z=62.,right_z=62.,
                     floor_l=48.,floor_r=48.,heel_floor_l=48.,heel_floor_r=48.)
                for i in range(11)]
        self.assertEqual(support(rows)["stationary_clear_ms"], 200.)
        rows[5]["left_z"] = 55.85
        self.assertEqual(support(rows)["stationary_clear_ms"], 80.)
        rows[5]["left_z"] = 54.
        self.assertEqual(support(rows)["below_one_cm"], 1)
        rows[5]["heel_floor_l"] = ""
        self.assertEqual(support(rows)["complete_frames"], 10)
        self.assertEqual(support(rows)["stationary_clear_ms"], 80.)

    def test_pilot_suites(self):
        from Tools.qa.auto_qa_runner import evaluate_view, missing_arrival_probes
        self.assertEqual(missing_arrival_probes([],"pilot_stride,pilot_stairs",0), list(range(232,240)))
        self.assertEqual(missing_arrival_probes([],"pilot_bench",0), [250,251])
        self.assertEqual(missing_arrival_probes([], "pilot_scanner", 0), list(range(276, 280)))
        self.assertEqual(missing_arrival_probes([], "replies", 0), list(range(280, 284)))
        self.assertEqual(missing_arrival_probes([], "pilot_touch", 0), [286, 287])
        self.assertEqual(missing_arrival_probes([], "resident_stride,resident_attention", 0), list(range(308, 314)))
        self.assertEqual(missing_arrival_probes([], "resident_corners", 0), [320, 321])
        ok = dict(id=239,interaction=dict(probed=True,passed=True),note="Saffron Steps stride=1",fps=60,p99_frame_ms=19)
        self.assertNotEqual(evaluate_view(ok)[0],"FAIL")
        self.assertEqual(evaluate_view(dict(ok,note="No samples"))[0],"FAIL")

    def test_player_stride(self):
        self._compile("PlayerStride")

    def test_player_crouch(self):
        self._compile("PlayerCrouch")

    def test_contact_sheets_prefer_live_contact(self):
        from Tools.qa.auto_qa_runner import sheet_frame
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "preview").mkdir()
            for stage, name in [(235, "glance_235"), (239, "glance_239"),
                                (250, "bench_seated"), (251, "bench_lap"),
                                (286, "touch_286"), (287, "touch_287"),
                                (308, "resident_308"), (312, "resident_312"), (321, "resident_321"),
                                (322, "pad_322_history"), (323, "pad_323_clerk")]:
                view = dict(id=stage, file="end.png")
                final = root / "end.png"
                final.touch()
                self.assertEqual(sheet_frame(root, view), final)
                jpg = root / "preview" / (name + ".jpg")
                png = root / (name + ".png")
                jpg.touch()
                self.assertEqual(sheet_frame(root, view), jpg)
                png.touch()
                self.assertEqual(sheet_frame(root, view), png)
                self.assertEqual(sheet_frame(root, dict(view, skipped=True)), final)

    def test_scanner_reach_and_operation(self):
        self._compile("Scanner")

    def test_physical_panel_press_and_release(self):
        self._compile("PanelTouch")

    def test_passenger_clearance(self):
        self._compile("PassengerFit")

    def test_footing(self):
        self._compile("Footing")

    def test_resident_footing(self):
        self._compile("ResidentStride")

    def test_resident_attention(self):
        self._compile("ResidentAttention")

    def test_eye_contact(self):
        self._compile("EyeContact")

    def test_clothed_shoulders(self):
        self._compile("Shoulders")

    def test_conversation_controller(self):
        self._compile("Controller")

    def test_resident_corner(self):
        self._compile("ResidentCorner")

    def test_public_bench(self):
        self._compile("Bench")

    def test_walking_routes(self):
        self._compile("WalkNet")

    def test_pedestrian_corner_and_frame_spikes(self):
        self._compile("Pavement")

    def test_fieldwork(self):
        self._compile("survey")

    def test_portraits(self):
        self._compile("Portraits")

    def test_receiver_and_visits(self):
        self._compile("Receiver")

    def test_guide(self):
        self._compile("Guide")

    def test_neighbours(self):
        self._compile("Neighbours")

    def test_local_detours_and_checkout(self):
        self._compile("Street")

    def test_storm_is_the_same_in_flight(self):
        self._compile("RainSpeed")

    def test_lightning_is_safe_to_look_at(self):
        self._compile("FlashLimit")

    def _compile(self, source):
        compiler = os.environ.get("CXX") or shutil.which("clang++") or shutil.which("g++")
        if not compiler:
            self.skipTest("Requires C++20")
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / "stride"
            subprocess.run([
                compiler, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Wshadow",
                "-Wfloat-conversion", "-Werror", "-fno-exceptions", "-fno-rtti",
                "-ISource/SpaceGame/Private", "-ISource/SpaceGame/Public",
                "-ISource/PlanetCore/Public", f"Tests/Characters/{source}.cpp", "-o", str(exe)
            ], check=True, cwd=ROOT)
            subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    unittest.main()
