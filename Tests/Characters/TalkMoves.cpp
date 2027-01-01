// Gestures of a talk: small, with pauses, never a jump, never without a turn. clang++ -std=c++20 -O2 -ISource/SpaceGame/Public Tests/Characters/TalkMoves.cpp
#include "SpaceBodyTalkMoves.h"
#include <cstdio>
#include <set>
using namespace SpaceBody;
int main()
{
	int Wrong = 0; const auto Say = [&](bool bOk, const char* What, double V) { printf("%s %s: %.3f\n", bOk ? "ok   " : "WRONG", What, V); Wrong += !bOk; };
	for (const FPhrase& P : Phrases) { if (P.To-P.From < 1.2f || P.To-P.From > 4.3f || P.Clip < 0 || P.Clip >= TalkClips) { Say(false, "a phrase is too short, too long or without a clip", P.From); } }
	double Most = 0., On = 0., Speaks = 0., Idle = 0., Large = 0., Count = 0., After = 0., Cut = 0.; std::set<int> Seen; int Same = 0; double Fewest = 1.;
	for (std::uint32_t Who = 1; Who <= 200; ++Who)
	{
		FTalkMoves M; float Was = 0.f; int Last = -1, Now = -1; double Mine = 0., Said = 0., Tail = 0.; const float Dt = Who%2 ? 1.f/60.f : 1.f/12.f; float Peak = 0.f;
		for (int I = 0; I*Dt < 120.f; ++I)
		{
			// (Turns of 4.5 s, as the groups in the street have them.)
			const bool bTurn = int(I*Dt/4.5f+Who*.37)%2 == 0;
			M.Step(bTurn, true, Who*7919u, Dt);
			Most = std::max(Most, double(std::fabs(M.Weight-Was))/Dt); Was = M.Weight;
			if (bTurn) { Speaks += Dt; Said += Dt; if (M.Weight > .05f) { On += Dt; Mine += Dt; } Tail = 0.; } else { Tail += Dt; if (M.Weight > .02f) { After = std::max(After, Tail); } }
			if (M.Which >= 0 && Now < 0) { Same += M.Which == Last; Last = M.Which; Seen.insert(M.Which*2+M.bLeft); ++Count; Peak = 0.f; }
			Peak = std::max(Peak, M.Weight); if (M.Which < 0 && Now >= 0) { Large += Peak > .7f; } Now = M.Which;
		}
		Fewest = std::min(Fewest, Mine/Said);
		FTalkMoves N; for (int I = 0; I < 3000; ++I) { N.Step(false, true, Who, Dt); Idle = std::max(Idle, double(N.Weight)); N.Step(true, false, Who, Dt); Idle = std::max(Idle, double(N.Weight)); }
		// Hands that are wanted elsewhere: gone within .4 s.
		FTalkMoves C; int I = 0; for (; I < 4000 && C.Weight < .3f; ++I) { C.Step(true, true, Who, Dt); if (I%400 == 399) { C.Step(false, true, Who, Dt); } } double T = 0.; while (C.Weight > 0.f && T < 5.) { C.Step(true, false, Who, Dt); T += Dt; } Cut = std::max(Cut, T);
	}
	Say(Most < 3.6, "fastest change of the share, per second", Most);
	Say(On/Speaks > .30 && On/Speaks < .65, "share of the speaking time with a gesture", On/Speaks);
	Say(Fewest > .08, "the stillest of 200", Fewest);
	Say(Large/Count > .05 && Large/Count < .25, "share of large ones", Large/Count);
	Say(After < 1.9, "longest gesture after the last word, s", After);
	Say(Idle == 0., "a gesture without a turn or with busy hands", Idle);
	Say(Cut < .45, "until hands are free for something else, s", Cut);
	Say(Same == 0, "the same one twice running", Same);
	Say(Seen.size() == 2*NumPhrases, "different ones seen", double(Seen.size()));
	// The nods begin and end at rest, without a step.
	double Off = 0.; for (const FNod& Nod : Nods) { float Long = 0.f; for (float L : Nod.Long) { Long += L; } Off = std::max({Off, double(std::fabs(NodAt(Nod, 0.f))), double(std::fabs(NodAt(Nod, Long-.001f)))}); }
	Say(Off < .05, "a nod's first and last moment, degrees", Off);
	double Deepest = 0., Least = 99., Closest = 99., Gap = 99., Quick = 0., Stray = 0.; int All = 0, Late = 0;
	for (std::uint32_t Who = 1; Who <= 200; ++Who)
	{
		FNodding L; FTalkMoves M; const float Dt = Who%2 ? 1.f/60.f : 1.f/20.f; float Was = 0.f, Low = 0.f, High = 0.f, Before = -9.f; int Count = 0; double Began = -99.;
		for (int I = 0; I*Dt < 180.f; ++I)
		{
			const bool bTurn = int(I*Dt/4.5f)%2 == 0; M.Step(bTurn, Who%3 != 0, Who*31u, Dt); L.Step(bTurn, true, M.bMark, Who*17u, Dt);
			if (L.Count != Count) { Gap = std::min(Gap, I*Dt-Began); Began = I*Dt; Count = L.Count; Low = High = 0.f; ++All; }
			Low = std::min(Low, L.Pitch); High = std::max(High, L.Pitch); Quick = std::max(Quick, double(std::fabs(L.Pitch-Was))/Dt);
			if (L.Pitch == 0.f && Was != 0.f) { const float Deep = High-Low; Late += !bTurn; Deepest = std::max(Deepest, double(Deep)); Least = std::min(Least, double(Deep)); if (Before > 0.f) { Closest = std::min(Closest, double(std::fabs(Deep-Before))); } Before = Deep; }
			Was = L.Pitch;
		}
		FNodding Q; for (int I = 0; I < 4000; ++I) { Q.Step(false, true, true, Who, Dt); Stray = std::max(Stray, double(std::fabs(Q.Pitch))); Q.Step(true, true, false, Who, Dt); Stray = std::max(Stray, double(std::fabs(Q.Pitch))); }
	}
	Say(Deepest < 11.3 && Least > 3.4, "deepest nod, degrees", Deepest); Say(Least > 3.4, "smallest nod, degrees", Least);
	Say(Gap > 3.9, "shortest time from nod to nod, s", Gap); Say(All/600. > 1. && All/600. < 8., "nods a minute", All/600.);
	Say(Closest > .3, "two running, least difference in depth", Closest); Say(Quick < 130., "fastest, degrees a second", Quick); Say(Stray == 0., "nods without a phrase or without leave", Stray); printf("      over only after the turn has changed: %d of %d\n", Late, All);
	FNodding B; int I = 0; for (; I < 20000 && std::fabs(B.Pitch) < 2.f; ++I) { B.Step(true, true, true, 5u, 1.f/60.f); } double Gone = 0.; while (B.Pitch != 0.f && Gone < 5.) { B.Step(false, false, false, 5u, 1.f/60.f); Gone += 1./60.; } Say(Gone < .3, "until the head is free for something else, s", Gone);
	printf("%d wrong\n", Wrong); return Wrong != 0;
}
