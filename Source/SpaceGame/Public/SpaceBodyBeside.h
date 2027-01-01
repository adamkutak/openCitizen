#pragma once

#include "SpaceBodyCoast.h"

#include <algorithm>
#include <cmath>

// Whoever walks beside somebody, when that one turns round. The place beside them used to swing over to the other side in one picture, and they went
// after it backwards, at full pace. Two people who turn round do it each on their own spot: who was on the left is on the right then.
namespace SpaceBody
{
	struct FBeside
	{
		static constexpr double Walks = 60.; // cm/s: below it whoever leads may be in the middle of coming round, and their way says nothing

		/** Their way now against the one they walked last (the cosine), and how far to the right of it the other stands: do the two change sides? Side: to the right positive. */
		static bool Swaps(double Along, double Right, double& Side)
		{
			if (Along > -.3 || Right*Side >= 0.) { return false; }
			Side = -Side; return true;
		}

		/**
		 * What they may walk of what they want to (cm/s, along the way and to the side): nobody goes backwards along it, or on along it before they have come
		 * round. Out of the way of whoever comes back towards them they may step meanwhile. Off: how far they still face from the way, degrees. True: they come round.
		 */
		static bool Steps(double Off, double Going, double& Along, double& Aside)
		{
			if (std::hypot(Along, Aside) < 45.) { return false; } // (a shuffle of a foot's length needs no turn)
			const double May = MayGo(Off, Going);
			Along = std::max(0., Along)*May; Aside = std::clamp(Aside, -Mix_(110., 188., May), Mix_(110., 188., May));
			return May < .5;
		}

		/** They come round over the side they step to: the other way about that step would be one backwards. How much of the side is in what they turn to. */
		static double Over(double Aside) { return .8*std::clamp(Aside/60., -1., 1.); }

	private:
		static double Mix_(double A, double B, double T) { return A+(B-A)*T; }
	};
}
