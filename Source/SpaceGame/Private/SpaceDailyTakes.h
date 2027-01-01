#pragma once

// Everyday acts by somebody who really did them: a captured clip gives the whole body its weight and its rhythm, and the plan in
// SpaceDailyActs.h only closes the hand round what it holds and brings it the last way to what it touches. An act without a line
// here, or whose clip is not in the game, is done by its plan as before. Included at the end of SpaceDailyActs.h.
//
// Clips are named below /Game/Animation/MetaHuman/Retargeted/, loop, and stay on the spot. All times are seconds of the standing clip.
namespace SpaceDaily
{
	inline FTake* AllTakes(int& Count)
	{
		// (Those from 100STYLE that people walk and stand by already: SpaceWalks.cpp.)
		static const FHand Lips = [] { FHand H; H.In = EFrame::Mouth; H.At = {0.,.4,-.3}; H.Finger = {-.64,.74,.16}; H.Palm = {-.74,-.66,0.}; H.Close = .5; H.Point = EPoint::Rim; return H; }();
		static const FTouch Sips[] = {{1, 2.33, 3.97, .36, .45, Lips, EDo::Sip}, {1, 9.90, 11.57, .36, .45, Lips, EDo::Sip}};
		static const double Cup[] = {12.93, 8.93, 5.27}, Tell1[] = {4.87, 7.60, 12.53}, Tell2[] = {14.17, 18.83, 7.60}, Tell3[] = {18.43, 5.37, 12.40}, Tell4[] = {11.97, 5.67};
		static const double Sweep1[] = {.27}, Sweep3[] = {9.67, 2.87};
		const auto In = [](FTake T, const double* Enters, int Count) { T.Enters = Enters; T.NumEnters = Count; return T; };
		const auto Drinks = [&](EAct Act) { FTake T{Act, "Acts/MH_Cup", nullptr, "Acts/MH_Cup_L"}; T.Touches = Sips; T.NumTouches = 2; return In(T, Cup, 3); };
		const auto Tells = [&](const char* Clip, const char* Left, const double* Enters, int Count) { FTake T{EAct::TalkHands, Clip, nullptr, Left}; T.bTells = true; return In(T, Enters, Count); };
		const auto Stick = [&](EAct Act, const char* Clip, const double* Enters, int Count) { FTake T{Act, Clip}; T.bStick = true; return In(T, Enters, Count); };
		const auto Once = [](EAct Act, const char* Clip, const char* Left) { FTake T{Act, Clip, nullptr, Left}; T.bOnce = true; return T; };
		const auto Won = [](FTake T) { T.bWon = true; return T; };
		static FTake Table[] = {
			// (From the CMU motion capture database, mocap.cs.cmu.edu: SourceAssets/captured/cmu, Tools/unreal/import_acts.py.)
			Drinks(EAct::SipCup), Drinks(EAct::TalkCup),
			Tells("Acts/MH_Tell_1", "Acts/MH_Tell_1_L", Tell1, 3), Tells("Acts/MH_Tell_2", "Acts/MH_Tell_2_L", Tell2, 3), Tells("Acts/MH_Tell_3", "Acts/MH_Tell_3_L", Tell3, 3), Tells("Acts/MH_Tell_4", "Acts/MH_Tell_4_L", Tell4, 2),
			// (Those with the right hand above the left all along and its thumb up, as our people hold a broom. In MH_Sweep_2 the hands change over, in MH_Mop the upper thumb points down: our mop would stand on its handle.)
			Stick(EAct::Sweep, "Acts/MH_Sweep_1", Sweep1, 1), Stick(EAct::Sweep, "Acts/MH_Sweep_3_L", Sweep3, 2),
			Once(EAct::Yawn, "Acts/MH_Yawn", "Acts/MH_Yawn_L"),
			// (Cold: they hunch, rub their arms, and blow into their hands.)
			Won(Once(EAct::WarmHands, "Acts/MH_Freezing", "Acts/MH_Freezing_L")), Won({EAct::RainHug, "Acts/MH_Cold", nullptr, "Acts/MH_Cold_L"}),
			// (Nothing from 100STYLE for folded arms, pockets and hands behind the back: there the hands hang in the air before the belly or beside the thighs. Ours get there.)
		};
		Count = static_cast<int>(sizeof(Table)/sizeof(Table[0]));
		return Table;
	}

	const FTake* TakeOf(EAct Id, int Which)
	{
		int Count = 0;
		FTake* All = AllTakes(Count);
		for (int I = 0; I < Count; ++I) { if (All[I].Act == Id && All[I].Has && Which-- == 0) { return All+I; } }
		return nullptr;
	}
	FTake* PairTakes(int& Count)
	{
		// (All three from one calm talk; they stood 105 to 109 cm apart.)
		const auto One = [](const char* Clip) { FTake T{EAct::TalkHands, Clip}; T.bOnce = true; return T; };
		static FTake Table[] = {One("Acts/MH_Talk_1a"), One("Acts/MH_Talk_1b"), One("Acts/MH_Talk_2a"), One("Acts/MH_Talk_2b"), One("Acts/MH_Talk_3a"), One("Acts/MH_Talk_3b")};
		Count = static_cast<int>(sizeof(Table)/sizeof(Table[0]));
		return Table;
	}
	FTake* TakesToLoad(int& Count) { return AllTakes(Count); }
}
