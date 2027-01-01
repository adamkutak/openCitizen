// Everyday acts by somebody who really did them: they begin, touch what they have to, let themselves be ended, and no hand is sent anywhere in one picture. Without the clips: by the plan, as ever.
//   clang++ -std=c++20 -I Source/SpaceGame/Public -I Source/SpaceGame/Private Tests/Characters/WonActs.cpp -o wonacts && ./wonacts
#include "SpaceDaily.h"
#include "SpaceDailyActs.h"

#include <cassert>
#include <cstdio>
#include <map>
#include <string>

using namespace SpaceDaily;

/** Where a hand is, on somebody of the usual build. */
static FVec Rough(const FHand& H, int Side)
{
	switch (H.In)
	{
	case EFrame::Chest: return FVec{0.,0.,134.}+H.At; case EFrame::Mouth: return FVec{0.,12.,157.}+H.At; case EFrame::Hip: return FVec{0.,0.,97.}+H.At;
	case EFrame::Other: return FVec{Side ? 10. : -10., 34., 118.}; default: return {Side ? 25. : -25., 2., 82.};
	}
}

int main()
{
	// (Seconds of the clips as they are in the game.)
	const std::map<EAct, double> Long = {{EAct::ShopLean, 7.5}, {EAct::EatRoll, 6.77}, {EAct::WristCheck, 4.67}, {EAct::Hips, 6.4}, {EAct::Wave, 3.}, {EAct::SipFlask, 13.4}};
	int Count = 0; FTake* All = TakesToLoad(Count);
	for (const auto& [Id, Seconds] : Long) { (void)Seconds; assert(!TakeOf(Id)); } // (none there: the plan)
	for (int I = 0; I < Count; ++I) { if (const auto It = Long.find(All[I].Act); It != Long.end() && All[I].First < 0) { assert(All[I].bWon); All[I].Has = 5; All[I].Length = It->second; } }
	for (const auto& [Id, Seconds] : Long)
	{
		const FTake& T = *TakeOf(Id); double Ran = 0., Ended = 0.; int Mouths = 0;
		for (int K = 0; K < T.NumTouches; ++K) { assert(T.Touches[K].bLies || (T.Touches[K].From < T.Touches[K].To && T.Touches[K].From < T.Length)); }
		for (unsigned Seed = 1; Seed <= 30; ++Seed)
		{
			FRoutine R; R.Begin(Id, Seed*131u); FNow Now; double At = 0., On = 0.; bool bWas = false, bHad = false; FVec Hand[2] = {};
			for (; At < 60. && !R.Idle() && !R.Leaving(); At += .05)
			{
				Now.bStop = !T.bOnce && At > 20.; R.Advance(.05, Now);
				const FShown& S = R.Now(); On = std::max(On, S.Clip.Share);
				const FReach& Right = S.Hand[S.Mirrored ? 0 : 1]; const bool bMouth = S.Clip.Of == &T && Right.To.In == EFrame::Mouth && Right.T > .9; Mouths += bMouth && !bWas; bWas = bMouth;
				for (int H = 0; H < 2; ++H)
				{
					const FReach& Way = S.Hand[H]; const FVec A = Rough(Way.From, H), B = Rough(Way.To, H), Is = A+(B-A)*Way.T;
					if (S.Clip.Of == &T && R.Follows(&T) && bHad && (Is-Hand[H]).Size() > 24.) { std::printf("%s: seed %u hand %d at %.2f (clip %.2f): %.0f cm in one go\n", T.Stand, Seed, H, At, S.Clip.At, (Is-Hand[H]).Size()); return 1; }
					Hand[H] = Is;
				}
				bHad = true;
			}
			assert(On > .99 && At < (T.bOnce ? T.Length+3. : 32.)); Ran += At; Ended = std::max(Ended, At);
		}
		std::printf("%-26s runs %5.1f s (at most %.1f), at the mouth %.1f times\n", ActOf(Id).Words, Ran/30., Ended, Mouths/30.);
		assert(Id != EAct::EatRoll && Id != EAct::SipFlask ? true : Mouths >= 30);
	}
	// Over a counter: the body is out when the hand takes or puts the thing, comes back to its end, and neither the clip nor the trunk jumps. A board at another height, or no clip: by the plan.
	for (const bool bClips : {false, true})
	{
		for (int I = 0; I < Count; ++I) { if (All[I].First >= 0) { All[I].Has = bClips ? 5 : 0; All[I].Length = 2.1; } }
		for (const EAct Id : {EAct::Stock, EAct::Serve})
		{
			for (const double Board : {98., 143.})
			{
				int Reaches = 0, Down = 0, Events = 0; double Fast = 0., Side = 0.;
				for (unsigned Seed = 1; Seed <= 30; ++Seed)
				{
					FRoutine R; R.Begin(Id, Seed*977u); FNow Now; Now.Board = Board; FShown Was = R.Now();
					for (double At = 0.; At < 70.; At += .05)
					{
						Now.bStop = At > 50.; R.Advance(.05, Now); const FShown& S = R.Now(); const auto& C = S.Clip;
						if (C.Of && C.Of != Was.Clip.Of) { ++Reaches; assert(Was.Clip.Share <= .151); }
						if (C.Of) { assert(C.Of->First >= 0 && C.At <= C.Of->Length+1e-6); if (C.Of == Was.Clip.Of) { assert(C.At >= Was.Clip.At-1e-9 && C.At-Was.Clip.At < .08); } }
						assert(std::abs(C.Share-Was.Clip.Share) <= .05/.3+1e-6 && std::abs(S.Body.Lean-Was.Body.Lean) < .08 && std::abs(S.Body.Stoop-Was.Body.Stoop) < .16);
						if (C.Of && Was.Clip.Share > .99) { Fast = std::max({Fast, std::abs(S.Body.Glance-Was.Body.Glance)*20., std::abs(S.Body.Nod-Was.Body.Nod)*20.}); Side = std::max(Side, std::abs(S.Body.Glance)); }
						if (!Now.bStop && S.Act == Id && Was.Act == Id)
						{
							bool bMoved = false; for (int I = 0; I < 2; ++I) { bMoved |= S.Placed[I] != Was.Placed[I]; }
							if (bMoved) { ++Events; Down += C.Of && C.Share > .99 && C.At > C.Of->Touch-.08 && C.At < C.Of->Lets+.08; }
						}
						Was = S;
					}
				}
				std::printf("%-26s clips %d, counter at %3.0f cm: %d recorded reaches, %d of %d things taken or put with the body out; looks %.0f degrees aside, %.0f a second at most\n", ActOf(Id).Words, bClips, Board, Reaches, Down, Events, Side*57.3, Fast*57.3);
				assert(Events > 0 && (bClips && Board < 110. ? Reaches > 0 && Fast*57.3 < 200. && Side < 1. : Reaches == 0) && (Id != EAct::Stock || Reaches == 0 || Down == Events));
			}
		}
	}
	std::printf("all well\n");
}
