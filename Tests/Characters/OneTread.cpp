// Somebody at rest on a flight stands on one tread, wherever they stopped on it (SpaceOneTread.h).
#include "SpaceOneTread.h"
#include "SpaceBodyPlant.h"

#include <algorithm>
#include <cassert>
#include <cstdio>

namespace
{
	using namespace SpaceGround;

	FProfile Flight(double Run, double Rise, double Up, double Along, double Across)
	{
		const auto Tread = [&](double Y) { return std::floor((Along+Y)/Run); };
		FProfile P; const double Here = Tread(0.);
		P.Trace([&](double Y) { return FPlane{Up*Rise*(Tread(Y)-Here),0.,0.,true}; },
			[&](double A, double B, double, double) { return FEdge{Run*Tread(B)-Along,Across}; });
		return P;
	}
	/** Where a boot ends: moved with the body, then by what is still lacking to it alone. */
	double Ends(const FProfile& P, const FOneTread::FBoot& B, double With)
	{
		return With+P.PlantShift(B.X,B.Heel+With,B.X,B.Ball+With,true);
	}
	struct FSeen { int Two = 0, All = 0; double Far = 0.; };

	FSeen Look(bool bOne, double Run, double Rise, double Up, double Across, double Lead)
	{
		FSeen Seen; const double Boot = 17.;
		for (double Along = 200.; Along<200.+Run; Along += .5)
		{
			const FProfile P = Flight(Run,Rise,Up,Along,Across); assert(P.Stairs());
			const FOneTread::FBoot L{-10.,-9.+.5*Lead,-9.+.5*Lead+Boot}, R{10.,-9.-.5*Lead,-9.-.5*Lead+Boot};
			FOneTread One; double Was = 0., Fast = 0.;
			for (int I=0; I<60; ++I)
			{
				One.Go(P,L,R,0.,1./30.); assert(One.bOn);
				Fast = std::max(Fast,std::abs(One.Share-Was)*30.); Was = One.Share;
			}
			assert(std::abs(One.Share-One.Goal)<.1 && One.Level>.99 && Fast<70. && std::abs(One.Goal)<.5*Run+4.);
			const double A = Ends(P,L,bOne ? One.Goal : 0.), B = Ends(P,R,bOne ? One.Goal : 0.);
			const double ZL = P.Height(L.X,L.Middle()+A), ZR = P.Height(R.X,R.Middle()+B);
			++Seen.All; Seen.Two += std::abs(ZL-ZR)>1.; Seen.Far = std::max(Seen.Far,std::abs(L.Middle()+A-R.Middle()-B));
			if (bOne && Across==0.) { assert(std::abs(ZL)<1. && std::abs(ZR)<1.); } // (the tread they stand on, not a neighbour's)
			// Off again: nothing of it stays.
			for (int I=0; I<90; ++I) { One.Go(P,L,R,60.,1./30.); }
			assert(One.Rests());
		}
		return Seen;
	}

	/** Both boots a tread lower or higher than they are due, or the one of them: how deep one goes into a tread on its way (cm), and whether they get there. */
	double Steps(double Rise, bool bBoth, double Dt, bool bEdges)
	{
		using namespace SpaceBody;
		// The edge is at Y = 0. They were ahead of it and are due behind it, on a floor that is Rise higher (negative: lower) than theirs.
		const double Edge = 0.; double Deep = 0.;
		FPlant Plant; Plant.bShifts = true; Plant.bEdges = false;
		const auto Stand = [&](double YL, double YR, double ZL, double ZR)
		{
			FPose P; P.B[Pelvis].T = {0.,-10.,90.};
			for (int S = 0; S < 2; ++S)
			{
				P.B[Of(Ball,S)].T = {S ? 10. : -10., S ? YR : YL, 2.4+(S ? ZR : ZL)};
				P.B[Of(Foot,S)].T = P.B[Of(Ball,S)].T+FV{0.,-15.,5.4};
			}
			return P;
		};
		FInput In; In.Dt = float(Dt); In.WorldTurn[3] = 1.f;
		FPose Was = Stand(24.,bBoth ? 27. : -8.,-Rise,bBoth ? -Rise : 0.), Is = Stand(-12.,-8.,0.,0.);
		for (int I = 0; I < int(1./Dt); ++I) { FPose P = Was; Plant.Solve(P,Was,In,false); }
		for (int I = 0; I < int(2.5/Dt); ++I)
		{
			Plant.bEdges = bEdges;
			FPose P = Is; Plant.Solve(P,Is,In,false);
			for (int S = 0; S < 2; ++S)
			{
				const FV At = Plant.Goal[S].T+FV{0.,15.,-5.4}; // (the ball again; by the middle of the boot)
				const double Floor = At.Y-7.5 > Edge ? -Rise : 0.;
				Deep = std::max(Deep,Floor-(At.Z-2.4));
			}
		}
		for (int S = 0; S < 2; ++S) { assert((Plant.Goal[S].T-Is.B[Of(Foot,S)].T).Size()<1.5); }
		return Deep;
	}
}

int main()
{
	for (double Dt : {1./60.,1./30.,1./20.}) { for (double Rise : {20.,-20.}) { for (bool bBoth : {false,true})
	{
		const double Was = Steps(Rise,bBoth,Dt,false), Is = Steps(Rise,bBoth,Dt,true);
		std::printf("%2.0f a second, %s, %s: into a tread %4.1f > %4.1f cm\n",1./Dt,Rise>0. ? "up  " : "down",bBoth ? "both" : "one ",Was,Is);
		assert(Is<6.5);
	}}}
	for (double Run : {30.,34.,40.}) { for (double Up : {1.,-1.}) { for (double Across : {0.,.3}) { for (double Lead : {3.,10.,-14.})
	{
		const FSeen Was = Look(false,Run,20.,Up,Across,Lead), Is = Look(true,Run,20.,Up,Across,Lead);
		std::printf("run %2.0f %s across %.1f, feet %3.0f apart: on two treads %2d%% > %2d%%, at most %2.0f > %2.0f cm apart\n",
			Run,Up>0. ? "up  " : "down",Across,Lead,100*Was.Two/Was.All,100*Is.Two/Is.All,Was.Far,Is.Far);
		if (Across==0.) { assert(Is.Two==0 && Is.Far<=std::max(17.,std::abs(Lead)+4.)); assert(Was.Two>0); }
		assert(Is.Two<=Was.Two);
	}}}}
	// Somebody at rest whose stand grows wider than the tread: both boots stay on it, one of them used to end up before the riser.
	for (double Run : {28.,30.,34.}) { for (double Up : {1.,-1.}) { for (double Lead : {26.,-26.,35.,-35.})
	{
		double Low = 99., High = -99.; int Out = 0, Was = 0, All = 0;
		for (double Along = 200.; Along<200.+Run; Along += .5)
		{
			const FProfile F = Flight(Run,20.,Up,Along,0.); FOneTread One;
			for (int I=0; I<90; ++I)
			{
				const double Now = Lead*std::clamp((I-20)/25.,0.,1.); const FOneTread::FBoot L{-10.,-9.+.5*Now,8.+.5*Now}, R{10.,-9.-.5*Now,8.-.5*Now};
				One.Go(F,L,R,0.,1./30.);
				if (I<89) { continue; }
				++All; assert(One.bOn);
				const double A = L.Middle()+Ends(F,L,One.Goal+One.Give[0]), B = R.Middle()+Ends(F,R,One.Goal+One.Give[1]);
				Out += std::abs(F.Height(L.X,A))>1. || std::abs(F.Height(R.X,B))>1.;
				Was += std::abs(F.Height(L.X,L.Middle()+Ends(F,L,One.Goal)))>1. || std::abs(F.Height(R.X,R.Middle()+Ends(F,R,One.Goal)))>1.;
				Low = std::min(Low,std::abs(A-B)); High = std::max(High,std::abs(A-B));
			}
			for (int I=0; I<90; ++I) { One.Go(F,{-10.,-9.,8.},{10.,-9.,8.},60.,1./30.); }
			assert(One.Rests() && One.Give[0]==0. && One.Give[1]==0.);
		}
		std::printf("run %2.0f %s, grown to %3.0f apart: a boot off the tread %3d%% > %d%%, now %.0f to %.0f cm apart\n",Run,Up>0. ? "up  " : "down",Lead,100*Was/All,100*Out/All,Low,High);
		assert(Out==0);
	}}}
	// On the level, and in a stride, it does nothing at all.
	FOneTread None; FProfile Level; None.Go(Level,{-10.,0.,17.},{10.,0.,17.},0.,1./30.); assert(None.Rests());
	const FProfile P = Flight(34.,20.,1.,215.,0.);
	None.Go(P,{-10.,30.,47.},{10.,-20.,-3.},0.,1./30.); assert(None.Rests());
	None.Go(P,{-10.,0.,17.},{10.,3.,20.},105.,1./30.); assert(None.Rests());
	std::puts("ok");
}
