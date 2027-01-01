#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

// What the hands of somebody do who is telling somebody something: short phrases cut from talks people really had (CMU motion capture, the clips the
// everyday acts use), each from where the hands leave their rest to where they are back, laid over whatever way they stand. Small ones most of the
// time, with pauses, and in some turns none. Who speaks and whether their hands are free is said from outside. No engine types (Tests/Characters/TalkMoves.cpp).
namespace SpaceBody
{
	/** Clip: which take (SpaceBodyTalkPlay.cpp). Size: how much of it is as large as people gesture who stand a metre apart. */
	struct FPhrase { int Clip; float From, To, Size; };
	constexpr int TalkClips = 6;
	inline constexpr FPhrase Phrases[] = {
		{0, 12.70f, 14.90f, .85f}, {0, 14.70f, 17.70f, 1.f}, {0, 7.60f, 9.60f, .90f}, {1, .02f, 1.90f, .95f}, {1, 3.f, 6.70f, .90f},
		{2, 14.30f, 18.40f, 1.f}, {3, 4.30f, 6.f, .95f}, {4, 1.70f, 3.80f, .70f}, {5, 2.90f, 4.50f, .95f}};
	constexpr int NumPhrases = static_cast<int>(sizeof(Phrases)/sizeof(Phrases[0]));

	class FTalkMoves
	{
	public:
		int Which = -1;       // the phrase, -1: none
		bool bLeft = false;   // the mirrored take
		float Time = 0.f;     // into the clip
		float Weight = 0.f;   // 0 to 1
		bool bMark = false;   // this moment a phrase of theirs is over: whoever listens may nod to it

		/** bSpeaks: it is their turn. bFree: on their feet, nothing in their hands and nothing to do. */
		void Step(const bool bSpeaks, const bool bFree, const std::uint32_t Seed, const float Dt)
		{
			bMark = false;
			if (Dt <= 0.f) { return; }
			if (!S) { S = (Seed^0x7a11u)*2654435761u | 1u; for (int I = 0; I < 4; ++I) { Roll(); } Own = Roll(); Rate = .92f+.12f*Roll(); }
			// (Not with the first word, and one turn out of four goes without.)
			if (bSpeaks && !bWas) { Wait = .15f+.75f*Roll(); bQuiet = Roll() < .25f; }
			bWas = bSpeaks;
			// (Who speaks without their hands makes pauses all the same.)
			Talked = bSpeaks && Which < 0 ? Talked+Dt : 0.f;
			if (Talked > Pause) { Talked = 0.f; Pause = 2.4f+2.2f*Roll(); bMark = true; }
			if (Which < 0)
			{
				Wait -= Dt;
				if (!bSpeaks || !bFree || bQuiet || Wait > 0.f) { return; }
				Begin();
			}
			const FPhrase& P = Phrases[Which];
			Time = std::min(Time+Dt*Rate, P.To);
			// Whoever is done speaking brings a gesture that is nearly over to its end and lets a longer one go; hands that are wanted elsewhere go at once.
			if (!bFree) { Going = std::max(Going, 1.f/.35f); }
			else if (!bSpeaks && P.To-Time > 1.2f) { Going = std::max(Going, 1.f/.75f); }
			if (Going > 0.f) { Left = std::max(0.f, Left-Going*Dt); }
			const auto Ease = [](const float X) { const float U = std::clamp(X, 0.f, 1.f); return U*U*(3.f-2.f*U); };
			Weight = Size*Ease((Time-P.From)/.45f)*Ease((P.To-Time)/.55f)*Ease(Left);
			if (Time >= P.To || Left <= 0.f)
			{
				Last = Which; Which = -1; Weight = 0.f; bMark = bSpeaks;
				Wait = .5f+2.2f*Roll(); bQuiet = Roll() < .35f;
			}
		}

	private:
		void Begin()
		{
			Which = static_cast<int>(Roll()*NumPhrases)%NumPhrases;
			if (Which == Last) { Which = (Which+1+static_cast<int>(Roll()*(NumPhrases-1)))%NumPhrases; if (Which == Last) { Which = (Which+1)%NumPhrases; } }
			bLeft = Roll() < .5f;
			// (A large one now and then, the more often the livelier they are.)
			const float Big = Roll() < .08f+.14f*Own ? .85f+.10f*Roll() : .42f+.12f*Own+.14f*Roll();
			Size = Big*Phrases[Which].Size; Time = Phrases[Which].From; Left = 1.f; Going = 0.f;
		}
		float Roll() { S ^= S << 13; S ^= S >> 17; S ^= S << 5; return static_cast<float>(S >> 8)/16777216.f; }
		std::uint32_t S = 0;
		float Own = .5f, Rate = 1.f, Wait = 0.f, Size = 0.f, Left = 1.f, Going = 0.f, Talked = 0.f, Pause = 3.f;
		int Last = -1;
		bool bWas = false, bQuiet = false;
	};

	/** One double nod: how long up, down, up and down again (s), and how high the head is at each turn (degrees over where it rests). It lifts first and drops
	 * back; the second beat is as quick as the first. Fitted to two that somebody made while listening (CMU trial 18_08), nowhere more than .9 degrees off. */
	struct FNod { float Long[4], High[4], Swing; };
	inline constexpr FNod Nods[2] = {{{.23f, .25f, .23f, .37f}, {10.f, 3.1f, 12.5f, 0.f}, 12.5f}, {{.28f, .30f, .19f, .25f}, {5.6f, -3.f, 7.5f, 0.f}, 10.5f}};
	constexpr float NodRoll = -.27f; // the head leans over a little as it lifts

	inline float NodAt(const FNod& Nod, float Time)
	{
		float From = 0.f;
		for (int I = 0; I < 4; ++I)
		{
			if (Time < Nod.Long[I]) { return From+(Nod.High[I]-From)*(.5f-.5f*std::cos(3.14159265f*std::max(0.f, Time)/Nod.Long[I])); }
			Time -= Nod.Long[I]; From = Nod.High[I];
		}
		return 0.f;
	}

	/** Whoever listens nods now and then to the end of what somebody says. */
	class FNodding
	{
	public:
		float Pitch = 0.f, Roll = 0.f; // degrees: up, and over to their left shoulder
		int Count = 0;

		/** bMay: they listen, with their eyes on the speaker and nothing at their mouth. bGoesOn: all of that but whose turn it is, a nod once begun is not broken
		 * off by it. bMark: the speaker has just come to the end of a phrase. */
		void Step(const bool bMay, const bool bGoesOn, const bool bMark, const std::uint32_t Seed, const float Dt)
		{
			if (Dt <= 0.f) { return; }
			if (!S) { S = (Seed^0x40du)*2654435761u | 1u; for (int I = 0; I < 4; ++I) { Dice(); } Tempo = .8f+.4f*Dice(); Own = .8f+.4f*Dice(); Kind = Dice() < .5f; Rest = 1.f+4.f*Dice(); }
			Rest -= Dt;
			if (bMay && bMark && !bOn && Wait < 0.f && Rest <= 0.f) { Wait = .08f+.45f*Dice(); }
			if (Wait >= 0.f && !bOn)
			{
				Wait -= Dt;
				if (!bMay) { Wait = -1.f; }
				else if (Wait < 0.f)
				{
					// Mostly small ones; the other of the two each time, and never as deep as the one before.
					float Deep = std::clamp((4.5f+6.f*std::pow(Dice(), 1.6f))*Own, 4.f, 11.f);
					if (std::fabs(Deep-Was) < 1.2f) { Deep = Was > 7.5f ? Was-1.8f : Was+1.8f; }
					Kind = !Kind; Size = Deep/Nods[Kind].Swing; Was = Deep; Time = 0.f; Share = 1.f; bOn = true; ++Count; Rest = 4.f+5.f*Dice(); Wait = -1.f;
				}
			}
			if (!bOn) { Pitch = Roll = 0.f; return; }
			Time += Dt*Tempo;
			if (!bGoesOn) { Share = std::max(0.f, Share-Dt/.25f); }
			Pitch = Size*Share*NodAt(Nods[Kind], Time); Roll = NodRoll*Pitch;
			const FNod& Nod = Nods[Kind];
			if (Share <= 0.f || Time >= Nod.Long[0]+Nod.Long[1]+Nod.Long[2]+Nod.Long[3]) { bOn = false; Pitch = Roll = 0.f; }
		}

	private:
		float Dice() { S ^= S << 13; S ^= S >> 17; S ^= S << 5; return static_cast<float>(S >> 8)/16777216.f; }
		std::uint32_t S = 0;
		float Tempo = 1.f, Own = 1.f, Rest = 0.f, Wait = -1.f, Time = 0.f, Size = 0.f, Share = 1.f, Was = 0.f;
		bool bOn = false; int Kind = 0;
	};
}
