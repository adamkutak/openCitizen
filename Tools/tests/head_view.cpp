// Between the outside view and the player's own eyes, and over a crate: nobody looks into the open collar of their own body.
#include "SpaceHeadView.h"
#include "SpaceCourierMotion.h"
#include <cmath>
#include <cstdio>

// As ASpaceCharacter::StepViewBlendAlpha and UpdatePlayerCamera do it: .22 s, at most .05 s a frame, eased.
static double Open(double Boom, double Fps, bool bIn, bool bPrior, double& Inside)
{
	double Share = bIn ? 1. : 0., Worst = 0.;
	bool bHidden = !bIn, bDue = true;
	Inside = 0.;
	if (bPrior) { bHidden = bIn; bDue = false; }
	for (int Frame = 0; Frame < 200; ++Frame)
	{
		const double Step = std::min(1./Fps, .05)/.22;
		Share = std::clamp(Share + (bIn ? -Step : Step), 0., 1.);
		const double Away = Boom*Share*Share*(3.-2.*Share);
		if (bDue && SpaceHeadView::MayChange(bIn, Away, Share)) { bHidden = bIn; bDue = false; }
		if (bHidden) { Worst = std::max(Worst, Away); }
		else if (Away < 20.) { Inside = std::max(Inside, 20.-Away); } // the camera inside a head that is drawn
	}
	return bDue ? 1e9 : Worst;
}

// The head of the body goes 62 cm down and 30 forward with the bend (ApplyCourierGrip); how far the view is from it at worst.
static double Bent(double Fps, bool bPrior)
{
	using namespace wyvern::courier;
	double Worst = 0.;
	for (const Task What : {Task::Lift, Task::Lower})
	{
		double X = 0., Z = 0.;
		for (double T = 0.; T < Seconds(What) + .3; T += 1./Fps)
		{
			const double Bend = Sample(What, T).Bend, Share = bPrior ? 1. : SpaceHeadView::WithHead(Bend, 0.);
			const double GoX = (bPrior ? 17. : 30.)*Bend*Share, GoZ = (bPrior ? 46. : 62.)*Bend*Share;
			const double Follow = std::min(1., (bPrior ? 12. : SpaceHeadView::FollowPerSec)/Fps);
			X += (GoX-X)*Follow; Z += (GoZ-Z)*Follow;
			Worst = std::max(Worst, std::hypot(30.*Bend-X, 62.*Bend-Z));
		}
	}
	return Worst;
}

int main()
{
	bool bGood = true;
	for (const bool bPrior : {true, false})
	{
		double Collar = 0., Face = 0., Eye = 0.;
		for (const double Fps : {12., 20., 30., 60., 120.})
		{
			for (const double Boom : {34., 125., 165., 220., 330.})
			{
				for (const bool bIn : {true, false})
				{
					double Inside = 0.;
					Collar = std::max(Collar, Open(Boom, Fps, bIn, bPrior, Inside));
					Face = std::max(Face, Inside);
				}
			}
			Eye = std::max(Eye, Bent(Fps, bPrior));
		}
		std::printf("%s: headless body seen from %.0f cm, %.0f cm inside a drawn head, eye %.0f cm from the bent head\n", bPrior ? "before" : "now", Collar, Face, Eye);
		const bool bOk = Collar <= 35. && Eye <= 15.;
		if (bOk == bPrior) { bGood = false; }
	}
	return bGood ? 0 : 1;
}
