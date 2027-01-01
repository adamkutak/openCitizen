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
		static const FTouch Bites[] = {{0, -9., 99., .5, .5, Acts::M(Acts::Pocket), EDo::Still, true, true}, {1, 1.15, 1.6, .35, .35, Acts::RollMouth, EDo::Bite}, {1, 3.72, 4.12, .35, .35, Acts::RollMouth, EDo::Bite}};
		static const FTouch Akimbo[] = {{0, .65, 5.1, .3, .3, Acts::M(Acts::OnHip)}, {1, .65, 5.1, .3, .3, Acts::OnHip}};
		static const FTouch Swigs[] = {{1, 3.8, 5.3, .45, .4, Acts::FlaskMouth, EDo::Sip}, {1, 7.6, 8.9, .45, .4, Acts::FlaskMouth, EDo::Sip}};
		static const double Bite[] = {.3, 2.9, 5.2};
		const auto Won = [](FTake T) { T.bWon = true; return T; };
		const auto With = [](FTake T, const FTouch* Touches, int Count) { T.Touches = Touches; T.NumTouches = Count; return T; };
		const auto OnThem = [](FTake T) { T.bOnBody = true; return T; };
		// (There: measured on our own skeleton, Tools/qa/body/captured/everyday.py.)
		const auto Reach = [](EAct Act, int Step, const char* Clip, const char* Left, double Touch, double Lets, FVec There) { FTake T{Act, Clip, nullptr, Left}; T.First = T.Last = Step; T.Touch = Touch; T.Lets = Lets; T.There = There; return T; };
		// (Over a counter: straight on, and to one side.)
		const auto Near = [&](EAct Act, int First, int Last) { FTake T = Reach(Act, First, "Acts/MH_Reach_105", "Acts/MH_Reach_105_L", .83, 1.30, {11.,64.,107.}); T.Last = Last; T.Face = -.24; T.Bows = .08; return Won(T); };
		const auto Aside = [&](EAct Act, int First, int Last) { FTake T = Reach(Act, First, "Acts/MH_Reach_103", "Acts/MH_Reach_103_L", .77, 1.00, {21.,63.,108.}); T.Last = Last; T.Face = -.31; T.Bows = .36; return Won(T); };
		static FTake Table[] = {
			// (From the CMU motion capture database, mocap.cs.cmu.edu: SourceAssets/captured/cmu, Tools/unreal/import_acts.py.)
			Drinks(EAct::SipCup), Drinks(EAct::TalkCup),
			Tells("Acts/MH_Tell_1", "Acts/MH_Tell_1_L", Tell1, 3), Tells("Acts/MH_Tell_2", "Acts/MH_Tell_2_L", Tell2, 3), Tells("Acts/MH_Tell_3", "Acts/MH_Tell_3_L", Tell3, 3), Tells("Acts/MH_Tell_4", "Acts/MH_Tell_4_L", Tell4, 2),
			// (Those with the right hand above the left all along and its thumb up, as our people hold a broom. In MH_Sweep_2 the hands change over, in MH_Mop the upper thumb points down: our mop would stand on its handle.)
			Stick(EAct::Sweep, "Acts/MH_Sweep_1", Sweep1, 1), Stick(EAct::Sweep, "Acts/MH_Sweep_3_L", Sweep3, 2),
			Once(EAct::Yawn, "Acts/MH_Yawn", "Acts/MH_Yawn_L"),
			// (Short ones that begin and end at ease on the very spots where the engine's idle stands: Tools/qa/body/captured/everyday.py. Left-handed is as it was filmed for the look at the wrist: ours wear it on the left.)
			Won(In(With({EAct::EatRoll, "Acts/MH_Eat_Roll", nullptr, "Acts/MH_Eat_Roll_L"}, Bites, 3), Bite, 3)), Won(Once(EAct::WristCheck, "Acts/MH_Wrist_L", "Acts/MH_Wrist")),
			Won(OnThem(With(Once(EAct::Hips, "Acts/MH_Akimbo", "Acts/MH_Akimbo_L"), Akimbo, 2))),
			Won(Once(EAct::Wave, "Acts/MH_Wave", "Acts/MH_Wave_L")), Won(With(Once(EAct::SipFlask, "Acts/MH_Flask", "Acts/MH_Flask_L"), Swigs, 2)),
			// (The engine's own, as it is: out of its idle, leaning over to look, and into it again.)
			Won(Once(EAct::ShopLean, "Locomotion/Walk/MH_M_Relaxed_Stand_Idle_Break_v09", "Locomotion/Walk/MH_M_Relaxed_Stand_Idle_Break_v09")),
			// (Only the body under single reaches over a counter.)
			Near(EAct::Stock, 0, 0), Aside(EAct::Stock, 2, 3), Aside(EAct::Serve, 1, 1),
			// (Cold: they hunch, rub their arms, and blow into their hands.)
			Won(Once(EAct::WarmHands, "Acts/MH_Freezing", "Acts/MH_Freezing_L")), Won({EAct::RainHug, "Acts/MH_Cold", nullptr, "Acts/MH_Cold_L"}),
			// (Only the body under single steps: down to a bag or a tool case beside them, and up again.)
			Won(Reach(EAct::RestBag, 0, "Acts/MH_Bag_Up", "Acts/MH_Bag_Up_L", 1.97, 2.37, {51.,15.,39.})), Won(Reach(EAct::RestBag, 2, "Acts/MH_Bag_Down", "Acts/MH_Bag_Down_L", 1.93, 2.37, {53.,13.,37.})),
			Won(Reach(EAct::RestToolbox, 0, "Acts/MH_Case_Up", "Acts/MH_Case_Up_L", 1.97, 2.37, {51.,15.,29.})), Won(Reach(EAct::RestToolbox, 2, "Acts/MH_Case_Down", "Acts/MH_Case_Down_L", 1.93, 2.37, {53.,13.,27.})),
			// (The same case as if it weighed twice as much. In place of those above, which come back with -PriorHeavyCase: so these are not among the Won.)
			Reach(EAct::RestToolbox, 0, "Acts/MH_Heavy_Up", "Acts/MH_Heavy_Up_L", 2.10, 2.43, {58.,21.,30.}), Reach(EAct::RestToolbox, 2, "Acts/MH_Heavy_Down", "Acts/MH_Heavy_Down_L", 2.10, 2.57, {59.,20.,26.}),
			// (Nothing from 100STYLE for folded arms, pockets and hands behind the back: there the hands hang in the air before the belly or beside the thighs. Ours get there.)
		};
		Count = static_cast<int>(sizeof(Table)/sizeof(Table[0]));
		return Table;
	}

	const FTake* TakeOf(EAct Id, int Which)
	{
		int Count = 0;
		FTake* All = AllTakes(Count);
		for (int I = 0; I < Count; ++I) { if (All[I].Act == Id && All[I].Has && All[I].First < 0 && Which-- == 0) { return All+I; } }
		return nullptr;
	}
	const FTake* ReachOf(EAct Id, int Step, std::uint32_t Which)
	{
		int Count = 0, Fits = 0;
		FTake* All = AllTakes(Count);
		const auto Is = [&](const FTake& T) { return T.Act == Id && T.Has && Step >= T.First && Step <= T.Last && T.First >= 0; };
		bool bTrial = false; // (the heavy case stands in for the light one)
		for (int I = 0; I < Count; ++I) { bTrial |= Is(All[I]) && !All[I].bWon; }
		const auto May = [&](const FTake& T) { return Is(T) && !(bTrial && T.bWon); };
		for (int I = 0; I < Count; ++I) { Fits += May(All[I]); }
		if (!Fits) { return nullptr; }
		Which %= static_cast<std::uint32_t>(Fits);
		for (int I = 0; I < Count; ++I) { if (May(All[I]) && Which-- == 0) { return All+I; } }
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
