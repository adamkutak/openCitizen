#pragma once

#include "SpaceBodyPalm.h"

/** A hand in a pocket is in it. The place is written for a coat, which has room for a hand: on everybody in trousers it lay on the thigh with all its fingers to be seen.
 * Here it goes in through the cloth of their own clothes: knuckles and fingers inside, the wrist at the opening. */
namespace SpaceBody
{
	struct FPocket
	{
		static constexpr double Deep = 2.6, Tips = 1.6, Mouth = .8; // cm: the knuckles and the fingers under the cloth, the wrist over it
		bool bFresh = true;
		struct FOne { double On = 0., Slope = 0., In = 0., Finger[5] = {}; } Hands[2];

		void Solve(FPose& P, const FShape& Shape, const FInput& In)
		{
			const bool bCut = bFresh || In.Dt <= 0.f || In.Dt > .3f; const double Step = bCut ? 1. : 1.-std::exp(-14.*In.Dt); bFresh = false;
			for (int Side = 0; Side < 2; ++Side)
			{
				FOne& Is = Hands[Side];
				const bool bIn = (In.Pockets>>Side&1) && !In.bDead && !In.bOther && !In.bAir && !In.Item[Side] && In.Armed < .5f;
				const auto Hip = [](std::uint8_t F) { return F == std::uint8_t(SpaceDaily::EFrame::Hip) ? 1. : 0.; };
				const double T = std::clamp(double(In.T[Side]), 0., 1.), Wants = bIn ? Ease(In.OnBody[Side])*std::max(Hip(In.From[Side])*(1.-Ease(0., .4, T)), Hip(In.To[Side])*Ease(.6, 1., T)) : 0.;
				Is.On = bCut ? Wants : Is.On+std::clamp(Wants-Is.On, -4.*In.Dt, 4.*In.Dt);
				if (Is.On < .002) { Is = {}; continue; }
				const FX H = P.B[Of(Hand, Side)]; const FV K = (P.B[Of(Index1, Side)].T+P.B[Of(Pinky1, Side)].T)*.5;
				const FTouch Root = FPalm::Cloth(P, Shape, H.T), Mid = FPalm::Cloth(P, Shape, P.B[Of(Middle1, Side)].T);
				if (Mid.Out > 9.) { Is.On = std::max(0., Is.On-8.*In.Dt); } // (nowhere near one: an act called away)
				const double Knuckles = std::max({Mid.Out, FPalm::Cloth(P, Shape, P.B[Of(Index1, Side)].T).Out, FPalm::Cloth(P, Shape, P.B[Of(Pinky1, Side)].T).Out});
				const FV Arm = H.T-K; const double Long = std::max(4., Arm.Size());
				// (In a coat it is deep enough already, and stays as it is.)
				const double Goes = std::clamp(Knuckles+Deep, 0., 7.), Now = Root.Out-Knuckles;
				Is.Slope += (std::clamp((Mouth+Deep-Now)/Long, -.40, .40)*Ease(0., 2., Goes)-Is.Slope)*Step; Is.In += (Goes-Is.In)*Step;
				const FV Way = Mid.Way; const FQ Lay = FQ::Of(Arm.Cross(Way).Unit()*(Is.Slope*Is.On));
				FPalm::Bring(P, Side, K+Lay.Turn(Arm)-Way*(Is.In*Is.On), (Lay*H.R).Unit());
				for (int F = 0; F < 5; ++F)
				{
					// The fingers after it, each by as much as it still shows.
					const int I = Of(Thumb1+3*F, Side); const FV A = P.B[I].T, B = P.B[I+1].T, C = P.B[I+2].T, End = C+(C-B)*.95;
					double Most = 0.; FV Out = Way;
					for (const FV& Each : {B, C, End})
					{
						const FTouch G = FPalm::Cloth(P, Shape, Each); const double Far = std::max(2., (Each-A).Size());
						if (const double By = std::asin(std::clamp((G.Out+Tips)/Far, 0., .64)); By > Most) { Most = By; Out = G.Way; }
					}
					Is.Finger[F] += (Most-Is.Finger[F])*Step;
					if (Is.Finger[F]*Is.On < .002) { continue; }
					const FQ Q = FQ::Of((End-A).Cross(Out*-1.).Unit()*(Is.Finger[F]*Is.On));
					for (int J = I; J < I+3; ++J) { P.B[J] = {(Q*P.B[J].R).Unit(), A+Q.Turn(P.B[J].T-A)}; }
				}
			}
		}
	};
}
