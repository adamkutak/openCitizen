#pragma once

#include "SpaceBodyHold.h"
#include "SpaceDaily.h"

/** A hand on the hip, a thumb in the belt, hands folded before the body: the palm lies on the clothes and the fingers follow them. The places are written for
 * one body. On most others the fingertips ended four centimetres deep, and the solve that keeps arms out of bodies then took the whole hand off: it hung
 * a hand's breadth beside the hip in the air. Here the hand turns flat to what it lies on and only the fingers that would go in are straightened. */
namespace SpaceBody
{
	struct FPalm
	{
		static constexpr double Thick = 1.7, Tip = .9; // cm from the knuckles and from the bones of a finger to the cloth
		bool bFresh = true;
		struct FOne { double On = 0., Slope = 0., Out = 0., Finger[5] = {}; } Hands[2];

		bool Lies() const { return Hands[0].On > .001 || Hands[1].On > .001; }

		static FTouch Cloth(const FPose& P, const FShape& Shape, const FV& At)
		{
			FTouch Best;
			for (int S = 0; S < 7; ++S) { if (!Shape.bHas[S]) { continue; } if (const FTouch T = Outside(P, Shape, S, At); T.Out < Best.Out) { Best = T; } }
			return Best;
		}

		void Solve(FPose& P, const FShape& Shape, const FInput& In)
		{
			const bool bCut = bFresh || In.Dt <= 0.f || In.Dt > .3f; const double Step = bCut ? 1. : 1.-std::exp(-14.*In.Dt); bFresh = false;
			for (int Side = 0; Side < 2; ++Side)
			{
				FOne& Is = Hands[Side];
				const auto Hip = [](std::uint8_t F) { return F == std::uint8_t(SpaceDaily::EFrame::Hip) ? 1. : 0.; };
				const bool bNone = In.bDead || In.bOther || In.bAir || In.Item[Side] || (In.Pockets>>Side&1) || In.Armed > .5f || In.Link > .05f || In.Hold[Side] > .5f
					|| (In.Item[1-Side] && (P.B[Of(Hand, 0)].T-P.B[Of(Hand, 1)].T).Size() < 24.); // (the second hand on a bag)
				const double T = std::clamp(double(In.T[Side]), 0., 1.), Wants = bNone ? 0. : Ease(In.OnBody[Side])*std::max(Hip(In.From[Side])*(1.-Ease(0., .5, T)), Hip(In.To[Side])*Ease(.4, 1., T));
				Is.On = bCut ? Wants : Is.On+std::clamp(Wants-Is.On, -4.*In.Dt, 4.*In.Dt);
				if (Is.On < .002) { Is = {}; continue; }
				const FX H = P.B[Of(Hand, Side)]; const FV K = (P.B[Of(Index1, Side)].T+P.B[Of(Pinky1, Side)].T)*.5;
				const FTouch Root = Cloth(P, Shape, H.T), Mid = Cloth(P, Shape, P.B[Of(Middle1, Side)].T);
				const double Knuckles = std::min({Mid.Out, Cloth(P, Shape, P.B[Of(Index1, Side)].T).Out, Cloth(P, Shape, P.B[Of(Pinky1, Side)].T).Out});
				// (Behind the back the hands lie on one another, and somebody bent double is not to be laid straight.)
				if (Mid.Out > 9.) { Is.On = std::max(0., Is.On-8.*In.Dt); }
				const FV Arm = H.T-K; const double Long = std::max(4., Arm.Size());
				const double Goes = std::max(0., Thick-Knuckles), Now = Root.Out-Knuckles, Flat = std::clamp(Now, -.6, 1.3);
				Is.Slope += (std::clamp((Flat-Now)/Long, -.55, .55)-Is.Slope)*Step; Is.Out += (std::min(Goes, 6.)-Is.Out)*Step;
				const FV Way = Mid.Way, Axis = Arm.Cross(Way).Unit();
				const FQ Lay = FQ::Of(Axis*(Is.Slope*Is.On)), HandTurn = (Lay*H.R).Unit();
				Bring(P, Side, K+Lay.Turn(Arm)+Way*(Is.Out*Is.On), HandTurn);
				for (int F = 0; F < 5; ++F)
				{
					const int I = Of(Thumb1+3*F, Side); const FV A = P.B[I].T, B = P.B[I+1].T, C = P.B[I+2].T, End = C+(C-B)*.95;
					double Most = 0.; FV Out = Way;
					for (const FV& Each : {B, C, End})
					{
						const FTouch G = Cloth(P, Shape, Each); const double Far = std::max(2., (Each-A).Size());
						if (const double By = std::asin(std::clamp((Tip-G.Out)/Far, 0., .72)); By > Most) { Most = By; Out = G.Way; }
					}
					Is.Finger[F] += (Most-Is.Finger[F])*Step;
					if (Is.Finger[F]*Is.On < .002) { continue; }
					const FQ Q = FQ::Of((End-A).Cross(Out).Unit()*(Is.Finger[F]*Is.On));
					for (int J = I; J < I+3; ++J) { P.B[J] = {(Q*P.B[J].R).Unit(), A+Q.Turn(P.B[J].T-A)}; }
				}
			}
		}

		/** The wrist to a place, the elbow as near as it can stay to where it was. */
		static void Bring(FPose& P, int Side, const FV& Wrist, const FQ& HandTurn)
		{
			const FV S = P.B[Of(Upper, Side)].T, E = P.B[Of(Lower, Side)].T, W = P.B[Of(Hand, Side)].T;
			const double Lu = (E-S).Size(), Lf = (W-E).Size(), Is = std::clamp((Wrist-S).Size(), std::abs(Lu-Lf)+1., std::max((Lu+Lf)*.9985, (W-S).Size()));
			const FV Dir = (Wrist-S).Unit(), To = S+Dir*Is; const double Along = std::clamp((Lu*Lu+Is*Is-Lf*Lf)/(2.*Is), -Lu, Lu);
			LayArm(P, Side, S+Dir*Along+(E-S).Across(Dir).Unit((FV{0., -1., -.3}).Across(Dir).Unit())*std::sqrt(std::max(0., Lu*Lu-Along*Along)), To, HandTurn);
		}
	};
}
