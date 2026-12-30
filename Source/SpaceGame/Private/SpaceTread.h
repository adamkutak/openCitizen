#pragma once

#include <algorithm>
#include <cmath>

/**
 * What a step is to somebody walking: a tread with the next one up or down within half a foot of it. Heights in cm over the place asked about.
 * No engine types, so that Tools/tests/stair_treads.cpp can walk flights of 15, 18 and 21 cm with it.
 */
namespace SpaceTread
{
	/** The highest riser taken in one stride. (The legs' own survey of a flight, SpaceGroundProfile.h, reads risers up to 23 cm.) */
	inline constexpr double MaxRise = 23.;
	/** And the highest where more steps follow it. A kerb, a planter or a low wall of that height is walked round. */
	inline constexpr double HighRise = 26.;
	/** Nosings, grooves and worn edges: still the same tread. */
	inline constexpr double Level = 4.;
	/** What lies under a sole without lifting it off the floor: the bars of a grating stand 4.5 cm high. */
	inline constexpr double Sole = 5.;
	/** As far up or down as is felt for around a foot. (Some flights rise 25 cm: too much for one stride, but no reason to sink beside them.) */
	inline constexpr double Felt = 28.;
	/** Any steeper and it is a flank: nothing to stand on by itself. */
	inline constexpr double Flat = .65;
	/** From here up a thing before the shins is no riser any more: at a run the third one is felt as well. */
	inline constexpr double Shins = 3.*MaxRise+2.;

	/** The floor felt for on four sides of a foot. */
	struct FFoot
	{
		int Same = 0, Up = 0, Down = 0, Flank = 0, Edge = 0; // edge: those of the flanks that are no higher or lower than the foot
		double Side[4] = {0., 0., 0., 0.}; // one way and its opposite, then the other two
		bool bLeans[2] = {false, false};
		/** Which of the four, first one way and its opposite, then the other two; Upward: how level it is where it was felt, 1 for a floor. */
		void Put(int Which, double Z, double Upward = 1.)
		{
			if (std::abs(Z) > Felt) { return; }
			const bool bFlank = Upward < Flat || std::abs(Z) > MaxRise;
			Side[Which] = Z;
			bLeans[Which/2] |= bFlank;
			Edge += bFlank && std::abs(Z) <= Sole;
			++(bFlank ? Flank : std::abs(Z) <= Sole ? Same : Z > 0. ? Up : Down);
		}
		/** On both sides, and one of them steeply. */
		bool FallsAway(int Pair) const { return bLeans[Pair] && std::max(Side[2*Pair], Side[2*Pair+1]) < -1. && Side[2*Pair]+Side[2*Pair+1] < -8.; }
		/** Half the foot on one tread and the rest on its neighbours; or, on a narrow tread met at a slant, one neighbour above and one below. (The top of a rail or a bollard has neither.)
		 *  Where no side of it hangs over nothing, the flanks of bars, nosings and leaning risers, and a neighbour too high for one stride, are part of the steps. Not on a bank, with a flank on every side, nor on a pipe or a
		 *  ball: steps go down one way, those fall away on both.
		 *  (Right before the lowest step two of the four are on the step already. With the bar of a grating taken for a tread, or its flank for a hole, there was no footing, and people sank to the land below.) */
		bool Holds() const
		{
			const int Treads = Same+Up+Down;
			const bool bBetween = Up > 0 && Down > 0, bAll = Treads+Flank == 4;
			const bool bRound = FallsAway(0) || FallsAway(1);
			if (Treads >= 3) { return Same >= 2 || bBetween || (bAll && Same >= 1); }
			return bAll && !bRound && (Treads == 2 ? Same >= 1 || bBetween : Same == 1 && Edge == 2); // (the last: on the nosing itself)
		}
	};

	/** Do steps lead up to what is in the way, its top TopCm over the feet and AwayCm off? Floor(cm ahead, height out): false where there is none. Tallest: MaxRise, or HighRise for the steps of a flight. */
	template<class FFloor>
	bool LeadsUp(double TopCm, double AwayCm, FFloor&& Floor, double Tallest = MaxRise)
	{
		constexpr double Tread = 45.; // as far as one looks for the next step
		if (TopCm > Shins) { return false; }
		double Last = 0., Until = AwayCm+14.;
		int Risers = 0;
		bool bHigh = false;
		for (double Ahead = 6.; Ahead <= Until; Ahead += 6.)
		{
			double Z = 0.;
			if (!Floor(Ahead, Z) && !Floor(Ahead+1.5, Z) && !Floor(Ahead+3., Z)) { return false; } // (felt right on the flank of a nosing, or on a riser that leans)
			if (Z-Last > Tallest || Last-Z > Sole) { return false; } // (off the bar of a grating it goes down 4.5 cm, and the steps still lead up)
			if (Z-Last > MaxRise) { bHigh = true; Until = std::max(Until, Ahead+Tread); }
			if (Z-Last > Sole) { ++Risers; }
			Last = Z;
			if (Ahead >= AwayCm && Risers > (bHigh ? 1 : 0) && Last >= TopCm-Level) { return true; }
		}
		return false;
	}

	/** Two risers the same way within a stride before and behind: a flight, and no kerb. */
	template<class FFloor>
	bool Flight(FFloor&& Floor)
	{
		double Last = 0.;
		int Up = 0, Down = 0;
		bool bAny = false;
		for (double Along = -48.; Along <= 48.; Along += 6.)
		{
			double Z = 0.;
			if (!Floor(Along, Z)) { bAny = false; continue; }
			if (bAny && std::abs(Z-Last) > Level && std::abs(Z-Last) <= MaxRise) { ++(Z > Last ? Up : Down); }
			Last = Z;
			bAny = true;
		}
		return std::max(Up, Down) >= 2 && std::min(Up, Down) == 0;
	}
}
