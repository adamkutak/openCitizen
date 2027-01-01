// Two walk side by side and the one who leads turns round: the other comes round on the spot and goes on, never backwards (off with -PriorRoundTogether).
#include "SpaceBodyBeside.h"

#include <cassert>
#include <cstdio>

using namespace SpaceBody;

namespace
{
	struct FGo { double Near = 1.e3, Back = 0., Apart = 0., Beside = 0.; };

	/** bFile: it was narrow, and they went a step behind, as in the recording. So many centimetres go backwards, how far they get from the other, and how far beside them they are at the end (to the side they are meant to be on). */
	FGo Walk(bool bNew, double Hz, double Side, double Sharp, bool bFile)
	{
		constexpr double Pi = 3.14159265; const double Dt = 1./Hz;
		double LX = 0., LY = 0., LA = 0., X = bFile ? .15*Side : Side, Y = bFile ? -92. : -4., A = 0., Going = 120.; // (angles from +Y, to the right positive)
		double WX = 0., WY = 0.; bool bWas = false; FGo Is; double Held = 0., Turned = 0.;
		for (double T = 0.; T < 7.; T += Dt)
		{
			// As it was recorded: from 1.2 m/s to nothing, round in Sharp seconds, and off the other way.
			const double Lead = T < 2. ? 120. : T < 2.25 ? 120.*(1.-(T-2.)/.25) : T < 2.25+Sharp ? 0. : std::min(125., 400.*(T-2.25-Sharp));
			LA = T < 2.25 ? 0. : Pi*std::min(1., (T-2.25)/Sharp);
			const double SX = std::sin(LA), SY = std::cos(LA); LX += SX*Lead*Dt; LY += SY*Lead*Dt;
			const auto Right = [&](double PX, double PY) { return PX*SY-PY*SX; };
			if (bNew && Lead > FBeside::Walks) { if (bWas && WX*SX+WY*SY < -.3) { Turned = 1.6; FBeside::Swaps(WX*SX+WY*SY, Right(X-LX, Y-LY), Side); } WX = SX; WY = SY; bWas = true; }
			Turned = std::max(0., Turned-Dt);
			const bool bBehind = bFile && Turned <= 0. && T < 3.2; const double Beside = bBehind ? .15*Side : Side, Ahead = bBehind ? -92. : -4.;
			const double ToX = LX+SY*Beside+SX*Ahead-X, ToY = LY-SX*Beside+SY*Ahead-Y;
			double VX = SX*Lead+1.3*ToX, VY = SY*Lead+1.3*ToY;
			{ const double GX = LX-X, GY = LY-Y, Off = std::max(1., std::hypot(GX, GY)), Into = ((VX-SX*Lead)*GX+(VY-SY*Lead)*GY)/Off; if (Off < 72. && Into > 0.) { VX -= GX/Off*Into; VY -= GY/Off*Into; } }
			bool bRound = false;
			if (bNew && Lead >= 12.)
			{
				double Along = VX*SX+VY*SY, Aside = Right(VX, VY);
				bRound = FBeside::Steps(std::abs(std::remainder(LA-A, 2.*Pi))*180./Pi, Going, Along, Aside) && Held < 1.8; Held = bRound ? Held+Dt : 0.;
				VX = SX*Along+SY*Aside; VY = SY*Along-SX*Aside;
			}
			double Pace = std::min(std::hypot(VX, VY), 188.);
			if (Lead < 12.) { Pace = 0.; } // (they wait: bWaits)
			const double Way = std::atan2(VX, VY), Off = std::remainder(Way-A, 2.*Pi), Faces = bRound ? std::remainder(LA+std::atan(FBeside::Over(Right(VX, VY)))-A, 2.*Pi) : Off;
			if (Pace <= 14.) { Pace = 0.; }
			X += std::sin(Way)*Pace*Dt; Y += std::cos(Way)*Pace*Dt; Going += (Pace-Going)*std::min(1., 10.*Dt);
			if (Pace > 0. && std::cos(Off) < -.5) { Is.Back += Pace*Dt; }
			if (Pace > 30. || bRound) { A += std::clamp(Faces, -200.*Pi/180.*Dt, 200.*Pi/180.*Dt); }
			Is.Near = std::min(Is.Near, std::hypot(X-LX, Y-LY)); Is.Apart = std::max(Is.Apart, std::hypot(X-LX, Y-LY)); Is.Beside = Right(X-LX, Y-LY)*(Side > 0. ? 1. : -1.);
		}
		return Is;
	}
}

int main()
{
	for (const double Hz : {20., 60.}) for (const double Side : {-78., 78.}) for (const double Sharp : {.4, .8}) for (const bool bFile : {false, true})
	{
		const FGo Was = Walk(false, Hz, Side, Sharp, bFile), Is = Walk(true, Hz, Side, Sharp, bFile);
		std::printf("%s, %.0f/s side %.0f, round in %.1f s: backwards %.0f -> %.0f cm, apart %.0f to %.0f -> %.0f to %.0f, beside at the end %.0f -> %.0f\n", bFile ? "behind" : "beside", Hz, Side, Sharp, Was.Back, Is.Back, Was.Near, Was.Apart, Is.Near, Is.Apart, Was.Beside, Is.Beside);
		assert(Was.Back > (bFile && Sharp > .5 ? 1. : 15.) && Is.Back < 6.);
		assert(Is.Near > 45. /* (for a moment, shoulder by shoulder) */ && Is.Apart < 110. && Is.Beside > 65. && Is.Beside < 90.);
	}
	double Side = 78.; assert(!FBeside::Swaps(.2, -78., Side) && !FBeside::Swaps(-1., 40., Side) && Side == 78. && FBeside::Swaps(-1., -78., Side) && Side == -78.);
	double Along = 20., Aside = -30.; assert(!FBeside::Steps(180., 0., Along, Aside) && Along == 20. && Aside == -30.);
	Along = 100.; Aside = -150.; assert(FBeside::Steps(180., 0., Along, Aside) && Along == 0. && Aside == -110.);
	Along = -90.; Aside = 0.; assert(!FBeside::Steps(5., 100., Along, Aside) && Along == 0.);
	std::puts("Beside: ok");
}
