// A ship on sloping ground: every foot on it up to the limit, none in it beyond, and a refused ship eased off, never thrown.
#include "SpaceSlopeLanding.h"
#include "SpaceFieldSurvey.h"

#include <cstdio>
#include <cstdlib>

namespace
{
	using namespace spaceflight::slope;
	int Checks = 0;
	void Require(const bool Good, const char* Why)
	{
		++Checks;
		if (!Good) { std::fprintf(stderr,"Slope landing: %s\n",Why); std::abort(); }
	}

	struct Ship { const char* Name; std::array<Foot,6> Feet; int Count; };
	const Ship Ships[] = {
		{"wyvern", {{{7.45,0.},{-2.2,-3.15},{-2.2,3.15}}}, 3},
		{"kestrel", {{{10.2,-3.8},{-4.6,-3.8},{-3.8,4.8},{5.8,4.8}}}, 4},
		{"shrike", {{{3.75,0.},{-3.05,-1.76},{-3.05,1.76}}}, 3},
	};

	void Planes()
	{
		for (const Ship& Each : Ships)
		{
			for (int Tenth=0; Tenth<=350; Tenth+=5)
			{
				const double Deg = Tenth*.1, Grade = std::tan(Deg*planet::kPi/180.);
				for (int Way=0; Way<24; ++Way)
				{
					const double A = Way*planet::kPi/12.;
					auto Feet = Each.Feet;
					for (int I=0; I<Each.Count; ++I) { Feet[I].GroundM = -40.+Grade*(Feet[I].X*std::cos(A)+Feet[I].Y*std::sin(A)); }
					const Plane P = Lay(Feet,Each.Count,MostGrade());
					Require(std::abs(P.SlopeDeg-Deg)<1.e-6,"the slope is the ground's, whichever way she faces");
					Require(std::hypot(P.Fore,P.Right)<=MostGrade()+1.e-9,"never steeper than the limit");
					double Highest = -1.e9;
					for (int I=0; I<Each.Count; ++I)
					{
						const double Off = P.At(Feet[I].X,Feet[I].Y)-Feet[I].GroundM;
						Require(Off>-1.e-9,"no foot in the ground");
						Highest = std::max(Highest,Off);
					}
					if (Deg<=MostDeg) { Require(Highest<1.e-6,"every foot on it"); }
				}
			}
			// Uneven ground: one foot on a hump.
			auto Feet = Each.Feet;
			Feet[1].GroundM = .4;
			const Plane P = Lay(Feet,Each.Count,MostGrade());
			for (int I=0; I<Each.Count; ++I) { Require(P.At(Feet[I].X,Feet[I].Y)>=Feet[I].GroundM-1.e-9,"no foot in a hump"); }
		}
	}

	void Refusing()
	{
		Require(!Refuses(false,11.9) && Refuses(false,12.1),"the limit");
		Require(Refuses(true,11.) && !Refuses(true,10.4),"no wavering at it");
		for (const double Dt : {1./240.,1./60.,1./20.})
		{
			// Coming down at 3 m/s onto ground that wants her 3.5 m off.
			double Above = 9., Held = 0., Last = 9.;
			for (double T=0.; T<8.; T+=Dt)
			{
				Above -= 3.*Dt;
				Held = Hold(Held,3.5,Above,Dt);
				Above = std::max(Above,Held);
				Require(Above-Last<=RiseMps*Dt+1.e-9,"never thrown up");
				Last = Above;
			}
			Require(std::abs(Above-3.5)<.01,"stays clear of it");
			// Slid over a steep place with her feet at the ground.
			Above = Last = Held = 0.;
			for (double T=0.; T<4.; T+=Dt)
			{
				Held = Hold(Held,3.5,Above,Dt);
				Above = std::max(Above,Held);
				Require(Above-Last<=RiseMps*Dt+1.e-9,"eased up");
				Last = Above;
			}
			Require(std::abs(Above-3.5)<.01,"and reaches it");
		}
	}

	void Display()
	{
		using namespace spaceflight::field;
		for (const double Deg : {5.,9.,11.5,12.5,20.})
		{
			const double Grade = std::tan(Deg*planet::kPi/180.);
			for (int Way=0; Way<36; ++Way)
			{
				const double A = Way*planet::kPi/18.;
				const auto Map = Measure([&](double X,double Y) { return Surface{Grade*(X*std::cos(A)+Y*std::sin(A))}; }, MostDeg, MostGrade());
				Require((Map.Site==Status::Slope)==(Deg>MostDeg),"the display and the ship agree on the limit");
				if (Deg<MostDeg) { Require(!Map.Blocked() && std::abs(Map.ToeM)<1.e-4,"and the ramp meets the ground"); }
			}
		}
	}
}

int main()
{
	Planes();
	Refusing();
	Display();
	std::printf("Slope landing %d checks\n",Checks);
}
