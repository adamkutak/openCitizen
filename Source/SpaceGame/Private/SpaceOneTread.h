#pragma once

#include "SpaceGroundProfile.h"

// Whoever comes to rest on a flight stands on one tread. Each boot looks for a tread by itself, and over an edge the one was
// pushed ahead and the other back: a stride of 37 cm that froze. So the whole body goes over by up to half a tread instead.
// (off with -PriorOneTread) Numbers only, tested in Tests/Characters/OneTread.cpp.
namespace SpaceGround
{
	struct FOneTread
	{
		struct FBoot { double X = 0., Heel = 0., Ball = 0.; double Middle() const { return .5*(Heel+Ball); } };

		bool bOn = false;
		double Goal = 0.;  // where the body is to stand, cm ahead of where it was left
		double Share = 0.; // where it is by now
		double Give[2] = {}; // and how much further each boot goes by itself, where the stand is wider than the tread: left out, one of them hung in the air before the riser
		double Level = 0.; // the share of standing on the tread itself, not on the mean line of the flight

		/** L, R: the boots as the stand itself has them, nothing of the flight in them yet. */
		void Go(const FProfile& Surface, const FBoot& L, const FBoot& R, double Speed, double Dt)
		{
			const double Apart = std::abs(L.Middle()-R.Middle());
			if (!Surface.Stairs() || Speed>(bOn ? 20. : 12.) || Apart>(bOn ? 40. : 24.)) { bOn = false; }
			else
			{
				double Low, High; Room(Surface,L,R,Low,High);
				// (Where they stand stays: a stand sways, and somebody turning finds the edges elsewhere.)
				if (!bOn || Goal<Low-4. || Goal>High+4.) { Goal = Low<=High ? std::clamp(0.,Low,High) : .5*(Low+High); }
				bOn = true;
				for (int S=0; S<2; ++S) { Room(Surface,S ? R : L,S ? R : L,Low,High); Give[S] = (Low<=High ? std::clamp(Goal,Low,High) : .5*(Low+High))-Goal; }
			}
			if (!bOn) { for (double& G : Give) { G *= std::exp(-Rate*std::clamp(Dt,0.,.1)); } }
			const double To = bOn ? Goal : 0., Is = Share-To, V = Speeds+Rate*Is, E = std::exp(-Rate*std::clamp(Dt,0.,.1));
			Share = To+(Is+V*Dt)*E; Speeds = (Speeds-Rate*V*Dt)*E;
			Level += ((bOn ? 1. : 0.)-Level)*(1.-std::exp(-Rate*std::clamp(Dt,0.,.1)));
			if (!bOn && std::abs(Share)+std::abs(Speeds)<.05 && Level<.002) { Share = Speeds = Level = Give[0] = Give[1] = 0.; }
		}
		bool Rests() const { return !bOn && Share==0. && Level==0.; }

	private:
		static constexpr double Rate = 6.5;
		double Speeds = 0.;

		/** How far the body may go so that both boots are on the tread it stands on. Low above High: they are too far apart for it, and each gives a little. */
		static void Room(const FProfile& Surface, const FBoot& L, const FBoot& R, double& Low, double& High)
		{
			// (More on the side of the riser. A heel may hang over the edge a little, and so may toes: PlantShift.)
			const double Back = Surface.Grade<0. ? 6.4 : 3., Front = Surface.Grade>0. ? 8.7 : 4.;
			Low = -60.; High = 60.;
			for (int J=0; J<Surface.Count; ++J)
			{
				const FEdge& E = Surface.Edges[J];
				for (const FBoot* B : {&L,&R})
				{
					if (E.Y<=0.) { Low = std::max(Low,E.At(B->X)-B->Heel+Back); }
					else { High = std::min(High,E.At(B->X)-B->Ball-Front); }
				}
			}
		}
	};
}
