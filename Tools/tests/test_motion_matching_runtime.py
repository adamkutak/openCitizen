#!/usr/bin/env python3
"""Offline regression test suite for UE 5.8.4 Native Runtime Motion Matching.

Verifies:
  1. Tools/unreal/configure_motion_matching_schemas.py compiles, passes --offline-validate
     and --dry-run, validates all 4 canonical schemas + 11 canonical databases on disk,
     and emits the canonical `[script] done` sentinel.
  2. Source/SpaceGame/{Public,Private}/SpaceAnimEditorTools.{h,cpp} exposes and implements
     ConfigurePoseSearchSchemaForMetaHuman, GetPoseSearchDatabaseIndexedPoseCount, and
     EnsureDatabaseSchemaAndIndex using verified UE 5.8.4 PoseSearch APIs.
  3. Source/SpaceGame/{Public,Private}/SpaceAnimInstance.{h,cpp} implements TRUE UE 5.8.4
     runtime Motion Matching (FPoseHistory, FComponentSpacePoseProvider, FTransformTrajectory,
     UPoseSearchLibrary::MotionMatch, BuildTangentTrajectory, SelectMotionMatchingDatabasePath,
     0.18s cross-fade, 5 BlueprintReadOnly telemetry properties) while strictly preserving
     root-bone Identity lock, StraightenSpine/SitAstride retirement guards, and GetOuter() guards.
  4. Source/SpaceGame/Private/Tests/SpaceAnimPipelineTest.cpp covers BuildTangentTrajectory,
     SelectMotionMatchingDatabasePath, and live UPoseSearchLibrary::MotionMatch verification.
"""

from __future__ import annotations

import json
import py_compile
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path


REPO_ROOT = Path(__file__).resolve().parents[2]
SCHEMA_SCRIPT = REPO_ROOT / "Tools" / "unreal" / "configure_motion_matching_schemas.py"
EDITOR_TOOLS_H = REPO_ROOT / "Source" / "SpaceGame" / "Public" / "SpaceAnimEditorTools.h"
EDITOR_TOOLS_CPP = REPO_ROOT / "Source" / "SpaceGame" / "Private" / "SpaceAnimEditorTools.cpp"
ANIM_INSTANCE_H = REPO_ROOT / "Source" / "SpaceGame" / "Public" / "SpaceAnimInstance.h"
ANIM_INSTANCE_CPP = REPO_ROOT / "Source" / "SpaceGame" / "Private" / "SpaceAnimInstance.cpp"
PIPELINE_TEST_CPP = REPO_ROOT / "Source" / "SpaceGame" / "Private" / "Tests" / "SpaceAnimPipelineTest.cpp"
NPC_LIVING_SHOWCASE_CPP = REPO_ROOT / "Source" / "SpaceGame" / "Private" / "SpaceNpcLivingShowcase.cpp"
NPC_SHOWCASE_CONTRACT_TEST_CPP = REPO_ROOT / "Source" / "SpaceGame" / "Private" / "Tests" / "SpaceNpcShowcaseContractTest.cpp"
COMBAT_SHOWCASE_CPP = REPO_ROOT / "Source" / "SpaceGame" / "Private" / "SpaceCombatShowcase.cpp"


class TestMotionMatchingSchemaScript(unittest.TestCase):
    """Validates Tools/unreal/configure_motion_matching_schemas.py offline."""

    def test_01_py_compile_clean(self) -> None:
        self.assertTrue(SCHEMA_SCRIPT.is_file(), f"Missing {SCHEMA_SCRIPT}")
        py_compile.compile(str(SCHEMA_SCRIPT), doraise=True)

    def test_02_offline_validate_cli_and_sentinel(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(SCHEMA_SCRIPT), "--offline-validate", "--no-write-report"],
            cwd=str(REPO_ROOT),
            capture_output=True,
            text=True,
            check=False,
        )
        self.assertEqual(proc.returncode, 0, f"STDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}")
        self.assertIn("passed=True", proc.stdout)
        self.assertIn("schemas=4", proc.stdout)
        self.assertIn("databases=11", proc.stdout)
        self.assertIn("[script] done", proc.stdout)

    def test_03_dry_run_report_json_contract(self) -> None:
        with tempfile.TemporaryDirectory() as tmpdir:
            report_path = Path(tmpdir) / "motion_matching_schema_report.json"
            proc = subprocess.run(
                [sys.executable, str(SCHEMA_SCRIPT), "--dry-run", "--out", str(report_path)],
                cwd=str(REPO_ROOT),
                capture_output=True,
                text=True,
                check=False,
            )
            self.assertEqual(proc.returncode, 0, f"STDOUT:\n{proc.stdout}\nSTDERR:\n{proc.stderr}")
            self.assertIn("[script] done", proc.stdout)
            self.assertTrue(report_path.is_file(), "Dry-run must write JSON report")

            doc = json.loads(report_path.read_text(encoding="utf-8"))
            self.assertTrue(doc["passed"])
            self.assertEqual(doc["sample_rate"], 30)
            self.assertEqual(doc["trajectory_offsets_sec"], [-0.4, -0.2, 0.0, 0.2, 0.4, 0.6])
            self.assertEqual(
                doc["sampled_bones"],
                ["foot_l", "foot_r", "thigh_l", "thigh_r", "pelvis", "spine_03", "hand_l", "hand_r"],
            )
            val = doc["validation"]
            self.assertTrue(val["passed"])
            self.assertTrue(val["manifest_checked"])
            self.assertEqual(val["schema_count"], 4)
            self.assertEqual(val["database_count"], 11)
            self.assertEqual(val["errors"], [])

            expected_schemas = {
                "/Game/Animation/GASP/MotionMatching/PSS_SpaceMetaHuman_Locomotion",
                "/Game/Animation/GASP/MotionMatching/PSS_SpaceMetaHuman_Carry",
                "/Game/Animation/GASP/MotionMatching/PSS_SpaceMetaHuman_Combat",
                "/Game/Animation/GASP/MotionMatching/PSS_SpaceMetaHuman_Seated",
            }
            self.assertEqual(set(val["schemas"].keys()), expected_schemas)
            for sp, sinfo in val["schemas"].items():
                self.assertTrue(sinfo["uasset_exists"], f"Schema uasset missing on disk: {sp}")

            expected_dbs = {
                "PSD_Unarmed_WalkRelaxed",
                "PSD_Unarmed_WalkBrisk",
                "PSD_Unarmed_JogSprint",
                "PSD_Carry_CargoCrate",
                "PSD_Seated_CivilianSocial",
                "PSD_Seated_ShipCrew",
                "PSD_Armed_Rifle_LowReady",
                "PSD_Armed_Rifle_ADS",
                "PSD_Combat_CoverLow",
                "PSD_Combat_CoverHigh",
                "PSD_Combat_UnarmedCQC",
            }
            self.assertEqual(set(val["databases"].keys()), expected_dbs)
            for db_name, dinfo in val["databases"].items():
                self.assertTrue(dinfo["uasset_exists"], f"DB uasset missing on disk: {db_name}")


class TestMotionMatchingCppContracts(unittest.TestCase):
    """Validates C++ UE 5.8.4 PoseSearch contracts across EditorTools, AnimInstance, and Automation Tests."""

    def test_01_editor_tools_schema_and_index_apis(self) -> None:
        hdr = EDITOR_TOOLS_H.read_text(encoding="utf-8")
        cpp = EDITOR_TOOLS_CPP.read_text(encoding="utf-8")

        for sym in (
            "ConfigurePoseSearchSchemaForMetaHuman",
            "GetPoseSearchDatabaseIndexedPoseCount",
            "EnsureDatabaseSchemaAndIndex",
            "class UPoseSearchSchema;",
            "class USkeleton;",
        ):
            self.assertIn(sym, hdr, f"SpaceAnimEditorTools.h missing {sym}")

        for token in (
            '#include "PoseSearch/PoseSearchDatabase.h"',
            '#include "PoseSearch/PoseSearchSchema.h"',
            '#include "PoseSearch/PoseSearchFeatureChannel_Trajectory.h"',
            '#include "PoseSearch/PoseSearchFeatureChannel_Pose.h"',
            "AddSkeleton(",
            "AddChannel(",
            "SampleRate = 30;",
            "EPoseSearchTrajectoryFlags::Position",
            "EPoseSearchTrajectoryFlags::FacingDirection",
            "EPoseSearchBoneFlags::Position",
            "EPoseSearchBoneFlags::Velocity",
            "GetSearchIndex().GetNumPoses()",
            "PostEditChange()",
            "MarkPackageDirty()",
            "#if WITH_EDITOR",
        ):
            self.assertIn(token, cpp, f"SpaceAnimEditorTools.cpp missing {token}")

        for bone in ("foot_l", "foot_r", "thigh_l", "thigh_r", "pelvis", "spine_03", "hand_l", "hand_r"):
            self.assertIn(f'TEXT("{bone}")', cpp, f"SpaceAnimEditorTools.cpp missing MetaHuman bone {bone}")

        for offset in ("-0.4f", "-0.2f", "0.0f", "0.2f", "0.4f", "0.6f"):
            self.assertIn(offset, cpp, f"SpaceAnimEditorTools.cpp missing trajectory offset {offset}")

    def test_02_anim_instance_runtime_motion_matching_and_guards(self) -> None:
        hdr = ANIM_INSTANCE_H.read_text(encoding="utf-8")
        cpp = ANIM_INSTANCE_CPP.read_text(encoding="utf-8")

        for sym in (
            '#include "Animation/TrajectoryTypes.h"',
            "class UPoseSearchDatabase;",
            "static FTransformTrajectory BuildTangentTrajectory(",
            "static FString SelectMotionMatchingDatabasePath(",
            "static TArray<FString> GetAllCanonicalMotionMatchingDatabasePaths();",
            "bool bBpMotionMatchingActive = false;",
            "FName BpMotionMatchedDatabaseName = NAME_None;",
            "FName BpMotionMatchedClipName = NAME_None;",
            "float BpMotionMatchPoseCost = 0.f;",
            "int32 BpMotionMatchSearchCount = 0;",
            "TMap<FName, TObjectPtr<UPoseSearchDatabase>> PoseSearchDatabases;",
        ):
            self.assertIn(sym, hdr, f"SpaceAnimInstance.h missing {sym}")

        for token in (
            '#include "BonePose.h"',
            '#include "PoseSearch/PoseSearchDatabase.h"',
            '#include "PoseSearch/PoseSearchHistory.h"',
            '#include "PoseSearch/PoseSearchLibrary.h"',
            "UE::PoseSearch::FPoseHistory",
            "Initialize_AnyThread(8, 0.05f)",
            "EvaluateComponentSpace_AnyThread(",
            "UE::PoseSearch::FComponentSpacePoseProvider",
            "PoseHistory.SetTrajectory(",
            "UPoseSearchLibrary::MotionMatch(",
            "FPoseSearchContinuingProperties",
            "EPoseSearchInterruptMode::InterruptOnDatabaseChange",
            "EPoseSearchInterruptMode::DoNotInterrupt",
            "PRAGMA_DISABLE_DEPRECATION_WARNINGS",
            "PRAGMA_ENABLE_DEPRECATION_WARNINGS",
            "FSpaceAnimProxy",
            "BuildTangentTrajectory(",
            "SelectMotionMatchingDatabasePath(",
            "GetAllCanonicalMotionMatchingDatabasePaths(",
            "ESpaceLocomotionOverlay::CarryCargoCrateTwoHand",
            "ESpaceLocomotionOverlay::CombatCoverHigh",
            "FMemMark MotionMatchMemMark(FMemStack::Get());",
            "RequestAsyncBuildIndex(",
            "BlendDurationSec = 0.18f;",
            "Output.Pose[FCompactPoseBoneIndex(0)] = FTransform::Identity;",
            "ShouldApplyStraightenSpine(",
            "ShouldApplySitAstride(",
        ):
            self.assertIn(token, cpp, f"SpaceAnimInstance.cpp missing {token}")

        # Verify all 7-sample tangent trajectory offsets are present
        for offset in ("-0.4f", "-0.2f", "-0.1f", "0.0f", "0.2f", "0.4f", "0.6f"):
            self.assertIn(offset, cpp, f"BuildTangentTrajectory missing sample offset {offset}")

        # Verify all 11 / 11 canonical runtime databases are wired
        self.assertIn("AllPopulatedMotionMatchingDatabases[11]", cpp)
        for db in (
            "/Game/Animation/GASP/Databases/PSD_Unarmed_WalkRelaxed",
            "/Game/Animation/GASP/Databases/PSD_Unarmed_WalkBrisk",
            "/Game/Animation/GASP/Databases/PSD_Unarmed_JogSprint",
            "/Game/Animation/GASP/Databases/PSD_Carry_CargoCrate",
            "/Game/Animation/GASP/Databases/PSD_Seated_CivilianSocial",
            "/Game/Animation/GASP/Databases/PSD_Seated_ShipCrew",
            "/Game/Animation/GASP/Databases/PSD_Armed_Rifle_LowReady",
            "/Game/Animation/GASP/Databases/PSD_Armed_Rifle_ADS",
            "/Game/Animation/GASP/Databases/PSD_Combat_CoverLow",
            "/Game/Animation/GASP/Databases/PSD_Combat_CoverHigh",
            "/Game/Animation/GASP/Databases/PSD_Combat_UnarmedCQC",
        ):
            self.assertIn(db, cpp, f"SpaceAnimInstance.cpp missing canonical DB {db}")

        # Verify GetOuter() guard is used cleanly (no raw GetOwningComponent() calls that can assert on transient instances)
        self.assertNotIn("GetOwningComponent()", cpp, "Use Cast<USkeletalMeshComponent>(GetOuter()) instead of GetOwningComponent()")
        self.assertIn("Cast<USkeletalMeshComponent>(", cpp)

    def test_03_pipeline_automation_test_covers_motion_matching(self) -> None:
        test_cpp = PIPELINE_TEST_CPP.read_text(encoding="utf-8")
        for token in (
            '#include "Animation/AnimSequence.h"',
            '#include "PoseSearch/PoseSearchDatabase.h"',
            '#include "PoseSearch/PoseSearchHistory.h"',
            '#include "PoseSearch/PoseSearchLibrary.h"',
            "USpaceAnimInstance::BuildTangentTrajectory(",
            "USpaceAnimInstance::SelectMotionMatchingDatabasePath(",
            "USpaceAnimInstance::GetAllCanonicalMotionMatchingDatabasePaths()",
            "UPoseSearchLibrary::MotionMatch(",
            "FSpaceMotionMatchingAllDatabasesTest",
            "SpaceGame.Animation.MotionMatchingAllDatabases",
            "RequestAsyncBuildIndex(",
            "FMemMark MemMark(FMemStack::Get());",
            "static_cast<float>(Result.PoseCost)",
            "MotionMatchingAllDatabases PASS:",
            "PSD_Carry_CargoCrate",
            "PSD_Combat_CoverHigh",
            "PSD_Combat_CoverLow",
            "PSD_Combat_UnarmedCQC",
            "PSD_Armed_Rifle_ADS",
            "PSD_Armed_Rifle_LowReady",
            "PSD_Unarmed_JogSprint",
            "PSD_Unarmed_WalkBrisk",
            "PSD_Unarmed_WalkRelaxed",
        ):
            self.assertIn(token, test_cpp, f"SpaceAnimPipelineTest.cpp missing {token}")

    def test_04_motion_matching_telemetry_counters_showcases_and_no_shadowing(self) -> None:
        hdr = ANIM_INSTANCE_H.read_text(encoding="utf-8")
        cpp = ANIM_INSTANCE_CPP.read_text(encoding="utf-8")
        npc_sc = NPC_LIVING_SHOWCASE_CPP.read_text(encoding="utf-8")
        npc_contract = NPC_SHOWCASE_CONTRACT_TEST_CPP.read_text(encoding="utf-8")
        combat_sc = COMBAT_SHOWCASE_CPP.read_text(encoding="utf-8")

        # 1. Atomic Motion Matching counters declared, incremented, and reset in ResetPipelineTelemetryCounters()
        for sym in (
            "static int32 GetMotionMatchSearchCallCount();",
            "static int32 GetMotionMatchHitCallCount();",
            "static void ResetPipelineTelemetryCounters();",
        ):
            self.assertIn(sym, hdr, f"SpaceAnimInstance.h missing {sym}")

        for token in (
            "std::atomic<int32> GMotionMatchSearchCalls{0};",
            "std::atomic<int32> GMotionMatchHitCalls{0};",
            "GMotionMatchSearchCalls.fetch_add(1, std::memory_order_relaxed);",
            "GMotionMatchHitCalls.fetch_add(1, std::memory_order_relaxed);",
            "int32 USpaceAnimInstance::GetMotionMatchSearchCallCount()",
            "int32 USpaceAnimInstance::GetMotionMatchHitCallCount()",
            "GMotionMatchSearchCalls.store(0, std::memory_order_relaxed);",
            "GMotionMatchHitCalls.store(0, std::memory_order_relaxed);",
        ):
            self.assertIn(token, cpp, f"SpaceAnimInstance.cpp missing {token}")

        # Verify ResetPipelineTelemetryCounters resets ALL 4 atomic counters
        reset_m = re.search(
            r"void USpaceAnimInstance::ResetPipelineTelemetryCounters\(\)\s*\{([^}]+)\}",
            cpp,
            re.DOTALL,
        )
        self.assertIsNotNone(reset_m, "Could not locate ResetPipelineTelemetryCounters() body")
        reset_body = reset_m.group(1)  # type: ignore[union-attr]
        for counter in (
            "GStraightenSpineMetaHumanCalls.store(0",
            "GSitAstrideSmartObjectCalls.store(0",
            "GMotionMatchSearchCalls.store(0",
            "GMotionMatchHitCalls.store(0",
        ):
            self.assertIn(counter, reset_body, f"ResetPipelineTelemetryCounters missing {counter}")

        # 2. Verify Frame-0 & Planet-Up tangent-space trajectory guards in USpaceAnimInstance
        init_m = re.search(
            r"void USpaceAnimInstance::NativeInitializeAnimation\(\)\s*\{(.*?)\n\tconst bool bPreferMetaHuman",
            cpp,
            re.DOTALL,
        )
        self.assertIsNotNone(init_m, "Could not locate NativeInitializeAnimation() preamble")
        self.assertIn(
            "CachedMotionMatchingTrajectory = BuildTangentTrajectory(FVector2D::ZeroVector, 0.0f, 0.0f);",
            init_m.group(1),  # type: ignore[union-attr]
            "NativeInitializeAnimation must seed a valid 7-sample trajectory on Frame 0",
        )
        self.assertIn("ProjectVelocityToPlanetTangent(", cpp)
        self.assertIn("const FTransformTrajectory FallbackTraj = USpaceAnimInstance::BuildTangentTrajectory(", cpp)

        # 3. Verify SpaceNpcLivingShowcase.cpp telemetry wiring & strict ODR parity with SpaceNpcShowcaseContractTest.cpp
        for token in (
            "USpaceAnimInstance::GetMotionMatchSearchCallCount()",
            "USpaceAnimInstance::GetMotionMatchHitCallCount()",
            'TEXT("motion_match_searches")',
            'TEXT("motion_match_hits")',
            "mm_searches=%d | mm_hits=%d",
            "[npc_living_live] summary:",
        ):
            self.assertIn(token, npc_sc, f"SpaceNpcLivingShowcase.cpp missing {token}")

        # ODR safety: SpaceNpcLivingShowcaseDetail::FTelemetry must remain binary-identical to SpaceNpcShowcaseContractTest.cpp
        def _extract_ftelemetry(src: str) -> str:
            m = re.search(
                r"#ifndef SPACE_NPC_LIVING_SHOWCASE_TELEMETRY_DEFINED.*?struct FTelemetry\s*\{(.*?)\};",
                src,
                re.DOTALL,
            )
            self.assertIsNotNone(m, "Missing SPACE_NPC_LIVING_SHOWCASE_TELEMETRY_DEFINED struct FTelemetry")
            return re.sub(r"\s+", " ", m.group(1)).strip()  # type: ignore[union-attr]

        self.assertEqual(
            _extract_ftelemetry(npc_sc),
            _extract_ftelemetry(npc_contract),
            "SpaceNpcLivingShowcaseDetail::FTelemetry must match SpaceNpcShowcaseContractTest.cpp to prevent Unity ODR breakage",
        )

        # 4. Verify SpaceCombatShowcase.cpp telemetry wiring
        for token in (
            "int32 MotionMatchSearches = 0;",
            "int32 MotionMatchHits = 0;",
            "USpaceAnimInstance::GetMotionMatchSearchCallCount()",
            "USpaceAnimInstance::GetMotionMatchHitCallCount()",
            'TEXT("motion_match_searches")',
            'TEXT("motion_match_hits")',
            "mm_searches=%d | mm_hits=%d",
            "[combat_live] summary:",
        ):
            self.assertIn(token, combat_sc, f"SpaceCombatShowcase.cpp missing {token}")

        # 5. Clang 20 -Wshadow hygiene & balanced braces/parens on all touched C++ files
        update_m = re.search(
            r"void USpaceAnimInstance::NativeUpdateAnimation\(const float \w+\)\s*\{(.*)\Z",
            cpp,
            re.DOTALL,
        )
        self.assertIsNotNone(update_m, "Could not locate NativeUpdateAnimation body")
        update_body = update_m.group(1)  # type: ignore[union-attr]
        # Every new trajectory / velocity local in NativeUpdateAnimation is declared exactly once (zero -Wshadow)
        for decl_pat in (
            r"\bUSkeletalMeshComponent\*\s+OwnerSkelComp\b",
            r"\bUSkeletalMeshComponent\*\s+VelSkelComp\b",
            r"\bAActor\*\s+VelOwnerActor\b",
            r"\bFVector2D\s+EffectiveVelLocalCm\b",
            r"\bFVector2D\s+EffectiveDesiredVelLocalCm\b",
            r"\bfloat\s+EffectiveCurrentSpeedCm\b",
            r"\bfloat\s+MotionMatchRoutingSpeedCm\b",
        ):
            self.assertEqual(
                len(re.findall(decl_pat, update_body)),
                1,
                f"Expected exact 1 declaration matching {decl_pat} in NativeUpdateAnimation (Clang 20 -Wshadow guard)",
            )

        # Verify FSpaceAnimProxy::Evaluate declares FallbackTraj & SearchResult cleanly without shadowing Result
        eval_m = re.search(
            r"virtual bool Evaluate\(FPoseContext& Output\) override\s*\{(.*?)\n\t\t\}\n",
            cpp,
            re.DOTALL,
        )
        self.assertIsNotNone(eval_m, "Could not locate FSpaceAnimProxy::Evaluate body")
        eval_body = eval_m.group(1)  # type: ignore[union-attr]
        for decl_pat in (
            r"\bFAnimationPoseData\s+Result\(",
            r"\bFTransformTrajectory\s+FallbackTraj\b",
            r"\bFSearchResult\s+SearchResult\b",
        ):
            self.assertEqual(
                len(re.findall(decl_pat, eval_body)),
                1,
                f"Expected exact 1 declaration matching {decl_pat} in FSpaceAnimProxy::Evaluate (Clang 20 -Wshadow guard)",
            )

        def _strip_cpp_comments_and_strings(src: str) -> str:
            no_block = re.sub(r"/\*.*?\*/", "", src, flags=re.DOTALL)
            no_line = re.sub(r"//[^\n]*", "", no_block)
            return re.sub(r'"(?:\\.|[^"\\])*"', '""', no_line)

        for path in (ANIM_INSTANCE_H, ANIM_INSTANCE_CPP, NPC_LIVING_SHOWCASE_CPP, COMBAT_SHOWCASE_CPP):
            cleaned = _strip_cpp_comments_and_strings(path.read_text(encoding="utf-8"))
            self.assertEqual(cleaned.count("{"), cleaned.count("}"), f"Unbalanced braces in {path.name}")
            self.assertEqual(cleaned.count("("), cleaned.count(")"), f"Unbalanced parens in {path.name}")


if __name__ == "__main__":
    unittest.main(verbosity=2)
