"""Build and exercise the production flight solver without an Unreal installation."""

import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class TestSpaceFlightModel(unittest.TestCase):
    def _build(self, test_source, *sources):
        root = Path(__file__).resolve().parents[2]
        compiler = os.environ.get("CXX") or shutil.which("clang++") or shutil.which("g++")
        if not compiler:
            self.skipTest("a C++20 compiler is required")
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory) / "flight_handling"
            subprocess.run([
                compiler, "-std=c++20", "-O2", "-Wall", "-Wextra", "-Wshadow",
                "-Wfloat-conversion", "-Werror", "-fno-exceptions", "-fno-rtti",
                "-ISource/PlanetCore/Public", "-ISource/SpaceGame/Public", "-ISource/SpaceGame/Private",
                "Source/SpaceGame/Private/SpaceFlightModel.cpp",
                *sources, "Tests/Flight/" + test_source, "-o", str(exe),
            ], cwd=root, check=True)
            subprocess.run([str(exe)], check=True)

    def test_handling(self):
        self._build("FlightHandling.cpp")

    def test_wyvern_chase_camera(self):
        self._build("WyvernView.cpp")

    def test_pilot_flight(self):
        self._build("PilotFlight.cpp", "Source/SpaceGame/Private/SpacePilotFlight.cpp")

    def test_pilot_head(self):
        self._build("PilotHead.cpp")

    def test_sea_legs(self):
        self._build("sea_legs_test.cpp")

    def test_seated_life(self):
        self._build("SeatedLife.cpp")

    def test_downed_pose(self):
        self._build("DownedPose.cpp")

    def test_crew_calls(self):
        self._build("CrewCalls.cpp")

    def test_dogfight(self):
        self._build("Dogfight.cpp", "Source/SpaceGame/Private/SpacePilotFlight.cpp",
                    "Source/SpaceGame/Private/SpaceDogfight.cpp")

    def test_flight_course(self):
        self._build("FlightCourse.cpp", "Source/SpaceGame/Private/SpacePilotFlight.cpp",
                    "Source/SpaceGame/Private/SpaceFlightCourse.cpp", "Source/SpaceGame/Private/SpaceFlightReplay.cpp")

    def test_flight_replay(self):
        self._build("FlightReplay.cpp", "Source/SpaceGame/Private/SpacePilotFlight.cpp",
                    "Source/SpaceGame/Private/SpaceFlightCourse.cpp", "Source/SpaceGame/Private/SpaceFlightReplay.cpp",
                    "Source/SpaceGame/Private/SpaceCourseShapes.cpp")

    def test_landing_guidance(self):
        self._build("LandingGuidance.cpp", "Source/SpaceGame/Private/SpaceLandingGuidance.cpp")

    def test_articulated_landing(self):
        self._build("LandingLeg.cpp")

    def test_wyvern_transfer(self):
        self._build("WyvernTransfer.cpp")

    def test_pilot_chair(self):
        self._build("PilotChair.cpp")

    def test_navigator_chair(self):
        self._build("NavigatorChair.cpp")

    def test_ground_profile(self):
        self._build("TerrainAwareness.cpp")

    def test_canopy_light(self):
        self._build("CanopyLight.cpp")

    def test_atmospheric_entry(self):
        self._build("AtmosphericEntry.cpp")

    def test_pad_to_vacuum_and_back(self):
        self._build("TransitPilot.cpp", "-ISource/SpaceGame/Private",
                    "Source/SpaceGame/Private/SpaceReturnDirector.cpp")

    def test_manual_return_director(self):
        self._build("ReturnDirector.cpp", "Source/SpaceGame/Private/SpaceReturnDirector.cpp")

    def test_attitude_indicator(self):
        self._build("AttitudeIndicator.cpp")

    def test_field_survey(self):
        self._build("FieldSurvey.cpp")

    def test_slope_landing(self):
        self._build("SlopeLanding.cpp")

    def test_courier_transfer(self):
        self._build("Courier.cpp")

    def test_wyvern_cabin(self):
        self._build("WyvernFreight.cpp")

    def test_preflight(self):
        self._build("WyvernPreflight.cpp")

    def test_drive_sound(self):
        self._build("FlightSound.cpp", "Source/SpaceGame/Private/SpaceFlightSound.cpp")

    def test_lift_drives(self):
        self._build("LiftWake.cpp", "Source/SpaceGame/Private/SpaceLiftWake.cpp")

    def test_drive_vanes(self):
        self._build("DriveVane.cpp")

    def test_wyvern_pressure(self):
        self._build("WyvernPressure.cpp")

    def test_glass(self):
        self._build("CanopyWeather.cpp", "Source/SpaceGame/Private/SpaceCanopyWeather.cpp")


if __name__ == "__main__":
    unittest.main()
