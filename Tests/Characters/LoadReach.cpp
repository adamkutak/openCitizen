// A bag or a tool case set down and taken up by a recorded body: it is down when the hand is there, comes up to its end, and nothing jumps. Without the clips: by the plan, as ever.
//   clang++ -std=c++20 -I Source/SpaceGame/Public -I Source/SpaceGame/Private Tests/Characters/LoadReach.cpp -o loadreach && ./loadreach
#include "SpaceDaily.h"
#include "SpaceDailyActs.h"

#include <cassert>
#include <cstdio>

using namespace SpaceDaily;

int main()
{
	int Count = 0; FTake* All = TakesToLoad(Count);
	for (const bool bClips : {false, true})
	{
		for (int I = 0; I < Count; ++I) { if (All[I].First >= 0) { All[I].Has = bClips ? 5 : 0; All[I].Length = 4.2; } }
		for (const EAct Act : {EAct::RestBag, EAct::RestToolbox})
		{
			for (const double Board : {0., 45.}) // (the floor, and a ledge nobody was filmed at)
			{
				int Reaches = 0, Down = 0, Events = 0; double Fast = 0., Side = 0.;
				for (unsigned Seed = 1; Seed <= 30; ++Seed)
				{
					FRoutine R; R.Begin(Act, Seed*977u); FNow Now; Now.Board = Board; FShown Was = R.Now();
					for (double At = 0.; At < 70.; At += .05)
					{
						Now.bStop = At > 50.; R.Advance(.05, Now);
						const FShown& S = R.Now(); const auto& C = S.Clip;
						if (C.Of && C.Of != Was.Clip.Of) { ++Reaches; assert(Was.Clip.Share <= .151); }
						if (C.Of) { assert(C.Of->First >= 0 && C.At <= C.Of->Length+1e-6); if (C.Of == Was.Clip.Of) { assert(C.At >= Was.Clip.At-1e-9 && C.At-Was.Clip.At < .08); } }
						assert(std::abs(C.Share-Was.Clip.Share) <= .05/.3+1e-6);
						assert(std::abs(S.Body.Lean-Was.Body.Lean) < .08 && std::abs(S.Body.Stoop-Was.Body.Stoop) < .16);
						if (C.Of && Was.Clip.Share > .99) { Fast = std::max({Fast, std::abs(S.Body.Glance-Was.Body.Glance)*20., std::abs(S.Body.Nod-Was.Body.Nod)*20.}); Side = std::max(Side, std::abs(S.Body.Glance)); }
						if (!Now.bStop && S.Act == Act && Was.Act == Act)
						{
							bool bMoved = false; for (int I = 0; I < 2; ++I) { bMoved |= S.Placed[I] != Was.Placed[I]; }
							if (bMoved) { ++Events; Down += C.Of && C.Share > .99 && C.At > C.Of->Touch-.08 && C.At < C.Of->Lets+.08; }
						}
						Was = S;
					}
				}
				std::printf("%-34s clips %d, place at %2.0f cm: %d recorded, %d of %d taken or put with the body down; looks %.0f degrees aside, %.0f a second at most\n", ActOf(Act).Words, bClips, Board, Reaches, Down, Events, Side*57.3, Fast*57.3);
				assert(Events > 0);
				if (bClips && Board == 0.) { assert(Reaches > 0 && Down == Events && Fast*57.3 < 200. && Side > .2 && Side < 1.); }
				else { assert(Reaches == 0); }
			}
		}
	}
	// (The heavy case stands in for the light one, and gives way to it with -PriorHeavyCase.)
	assert(!ReachOf(EAct::RestToolbox, 0)->bWon);
	for (int I = 0; I < Count; ++I) { if (All[I].First >= 0 && !All[I].bWon) { All[I].Has = 0; } }
	assert(ReachOf(EAct::RestToolbox, 0)->bWon && ReachOf(EAct::RestBag, 2)->bWon && !ReachOf(EAct::RestBag, 1));
	std::printf("all well\n");
}
