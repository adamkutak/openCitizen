#pragma once

#include "SpaceBodyFeet.h"

// A foot on the ground stays where it is while one motion becomes another (foot locking, as in "Dead Blending" and the foot sliding
// cleanup of Kovar, Gleicher and Schreiner 2002). The new motion has its feet elsewhere. What differs is kept as it is for as long as
// a foot bears weight and comes in while it swings; somebody who has come to rest takes a small step instead. By the ball of the
// foot, so the heel may rise over it. No engine types: see SpaceBodyRig.h.
namespace SpaceBody
{
	class FPlant
	{
	public:
		bool bFresh = true;
		int Steps = 0;
		bool bSetsOff = true;        // (-PriorSetOff)
		bool bLowStep = true;        // (-PriorHighStep)
		bool bLeads = true;          // (-PriorCoverFeet)
		bool bAgain = false;         // the same frame once more, with a new body in the old one's stance: it has got nowhere meanwhile, and its feet may be a whole step out

		bool bEdges = false;         // on a flight, at rest: between where a foot is and where it is due there may be an edge. Its height waits for the step then (off with -PriorOneTread)
		bool bTake = false;          // a captured take of steps plays: what is left over comes in with the performer's own steps, not with one more of ours (-TakeFeet)
		bool bShifts = false;        // at rest the weight goes over onto the one foot before the other is lifted (not with -PriorShift; nobody's own eyes)
		FV Lean;                     // how far the hips are over for it, in the body's space
		FV Ahead;                    // somebody who stands is moving over to a place beside them: what is still to go, in the world, cm. The foot on that side
		                             // steps out to where it will stand and the other one closes up. (Led by where the body was already, the first stepped twice and the other trailed 40 cm)

		/** Is: the pose as it is shown before this; Raw: what comes in, whose feet say when they are down. bJoin: another motion since this frame. */
		void Solve(FPose& P, const FPose& Raw, const FInput& In, bool bJoin)
		{
			const double Dt = In.Dt;
			const FX Body{FQ{In.WorldTurn[0], In.WorldTurn[1], In.WorldTurn[2], In.WorldTurn[3]}, {In.World[0], In.World[1], In.World[2]}};
			const FV Went = (Body.T-Stood.T)*(1./std::max(Dt, 1.e-3)), Up = Body.R.Turn({0.,0.,1.});
			// (Behind cover every step is set by the act itself, foot by foot, and the body shifts over them without being told a speed. Kept here as well, a foot hung
			// 30 cm behind its place and got there in one frame. So only a true leap is taken up there, and it is over in a tenth of a second.)
			const bool bLed = bLeads && In.Cover > .5f;
			const bool bHere = bAgain; bAgain = false; Met = bHere ? 0. : Met+Dt;
			const bool bCarried = !bHere && std::abs(Went.Across(Up).Size()-In.Speed) > 60.+.5*In.Speed && !bLed;
			const double Turns = Dt > 0. ? 2.*(Body.R*Stood.R.Inv()).Unit().Vec().Size()/Dt : 0.;
			Stood = Body;
			if (bFresh || bCarried || In.bDead || In.bOther || In.bAir || In.Speed > 330.f || Dt <= 0. || Dt > .1)
			{
				for (int S = 0; S < 2; ++S) { FFoot& F = Foot[S]; F = {}; F.Raw = F.At = Body.At(Raw.B[Of(Ball, S)].T); F.Turned = F.RawTurn = Body.R*Raw.B[Of(SpaceBody::Foot, S)].R; Goal[S] = Raw.B[Of(SpaceBody::Foot, S)]; Wants[S] = 0.; }
				Over = OverSpeed = Lean = {}; bFresh = bBusy = false; return; // (with goals of its own: the feet of the last time, or of nobody, were used for a frame)
			}
			// Setting off, the stand is mixed with a walk that is somewhere else in its stride, and both feet slid there over the floor. For the first
			// strides a foot that only slides stays where it is, and takes a step of its own once the walk has left it behind.
			if (In.Speed < 8.f) { Waited += Dt; Goes = 0.; } else { if (Waited < .4 && Goes <= 0.) { Goes = 9.; } Waited = 0.; Goes += Dt; }
			if (In.Speed > 40.f) { Walked = 0.; } else { Walked += Dt; }
			const bool bStops = bSetsOff && In.Speed < 25.f && Walked < 1.; // (and the same when they come to a stand)
			Rested = In.Speed < 25.f ? Rested+Dt : 0.;
			Calm = Rested > 0. && Turns < .5 ? Calm+Dt : 0.;
			const bool bStays = bShifts && Calm > .12; // (one stand mixed with another: neither foot slides over to where the next one has it)
			const bool bOff = bStops || bStays || (bSetsOff && Goes > 0. && Goes < 1.);
			if (Ahead.Size() <= 1.) { AllAhead = 0.; }
			else
			{
				// (By the side of the body they go to; straight ahead or back, the foot that is behind.)
				if (AllAhead <= 0.) { const FV Goes1 = Body.R.Inv().Turn(Ahead); First = std::abs(Goes1.X) > .35*Goes1.Size() ? (Goes1.X > 0. ? 0 : 1) : (Foot[0].At-Foot[1].At).Dot(Ahead) < 0. ? 0 : 1; }
				AllAhead = std::max(AllAhead, Ahead.Size());
			}
			bool bAny = false;
			const bool bLow = In.Seated > .02f || In.Kneel > .02f; // (sitting or kneeling down: the feet go along, softly)
			const double Least = std::min({3., Raw.B[Of(Ball, 0)].T.Z, Raw.B[Of(Ball, 1)].T.Z});
			for (int S = 0; S < 2; ++S)
			{
				FFoot& F = Foot[S];
				const FV Due = Body.At(Raw.B[Of(Ball, S)].T); const FQ DueTurn = (Body.R*Raw.B[Of(SpaceBody::Foot, S)].R).Unit();
				const double Pace = (Due-F.Raw).Size()/Dt;
				const bool bOther = bEdges && std::abs((Due-F.Raw).Dot(Up)) > 5.; // (another tread, however slow the picture)
				const bool bLeaps = bOther || (bLed ? (Due-F.Raw-F.RawSpeed*Dt).Size() > 22. : bJoin || Pace > 480.+3.2*In.Speed || (DueTurn*F.RawTurn.Inv()).Unit().Vec().Size() > Whirl*Dt); // (nor does a foot swing like that)
				const double Tall = (Due-Body.T).Dot(Up);
				if (Goes <= 0.) { F.Floor = Tall; } else { F.Floor = std::min(F.Floor, Tall); }
				// (A foot that has come down as they stop stays there, whatever speed the walk still had for it.)
				if (bStops && !bLow && !bLed && !F.bDown && Tall < F.Floor+Clears && (F.At-Body.T).Dot(Up) < F.Floor+Clears+.4) { F.bDown = true; }
				const bool bSlides = bOff && !bLow && F.bDown && !bLeaps && F.Age >= F.Takes && (bStays || Pace > Slides) && Tall < F.Floor+Clears;
				F.RawTurn = DueTurn; F.RawSpeed = bLeaps ? FV{} : (Due-F.Raw)*(1./Dt);
				if (bLeaps)
				{
					// (Where it is, or where its swing was taking it.)
					FV Swing = F.bDown ? FV{} : F.Speed.Capped(500.);
					if (bLowStep) { Swing = Swing-Up*std::max(0., Swing.Dot(Up)); } // (it was on its way up: once the next motion has it, only that lifts it)
					const FV Now = F.At+Swing*Dt;
					F.Off = Now-Due; F.Turn = (F.Turned*DueTurn.Inv()).Unit().Vec(); F.Drift = F.Spin = {};
					if (const double Most = Met < .3 ? 90. : Far; F.Off.Size() > Most) { F.Off = F.Off.Capped(Most); }
					F.Age = 9.;
				}
				else if (!bSlides) { F.bDown = !bLow && !bLed && (F.bDown ? Pace < Lifts : Pace < Lands); }
				if (bSlides)
				{
					const FV Slid = (Due-F.Raw).Across(Up);
					F.Off = F.Off-Slid; F.Drift = Up*F.Drift.Dot(Up);
				}
				F.Raw = Due;
				if (F.Age < F.Takes)
				{
					F.Age += Dt; const double T = std::clamp(F.Age/F.Takes, 0., 1.);
					F.Off = F.From*(1.-FFeet::Ease5(T))+Ahead*FFeet::Ease5(T);
					// (Up first and then over, and down only behind the edge.)
					if (const double Rises = F.From.Dot(Up); bEdges && std::abs(Rises) > 5.) { F.Off += Up*(Rises*(1.-FFeet::Ease5(std::clamp(Rises < 0. ? T/.6 : (T-.4)/.6, 0., 1.)))-F.Off.Dot(Up)); }
					F.Turn = F.FromTurn*(1.-FFeet::Ease5(T)); F.High = 16.*T*T*(1.-T)*(1.-T)*std::min(5., 1.2+.22*F.Wide);
				}
				else
				{
					F.High = 0.;
					if (!bLeaps)
					{
						// (On a spring, from rest: what comes in at once would be a jump of its own.)
						const double Fast = bLed ? 2.4*Rate : Rate, E = std::exp(-Fast*Dt);
						const FV A = F.Drift+F.Off*Fast, B = F.Spin+F.Turn*Fast;
						F.Turn = (F.Turn+B*Dt)*E; F.Spin = F.Turn*-Fast+B*E;
						// (Of a foot that stands only its height comes in: the floor is where it is.)
						const FV Was = F.Off;
						F.Off = (F.Off+A*Dt)*E; F.Drift = F.Off*-Fast+A*E;
						if (F.bDown && bEdges && std::abs(Was.Dot(Up)) > 5.) { F.Off = Was; F.Drift = {}; }
						else if (F.bDown) { F.Off = Was+Up*(F.Off-Was).Dot(Up); F.Drift = Up*F.Drift.Dot(Up); }
					}
					const FV Lacks = F.Off-Ahead; const bool bOver = Ahead.Size() > 1.;
					const bool bTurn1 = !bOver || S == First || ((Foot[1-S].Off-Ahead).Size() < 4. && Ahead.Size() < .42*AllAhead); // (the one on that side first; the other once the weight is over that)
					const bool bWants = F.bDown && !bTake && bTurn1 && (Rested > .12 ? Lacks.Size() > 4. || (bShifts && std::abs(F.Turn.Dot(Up)) > .3) : bOff && F.Off.Across(Up).Size() > Behind) && Foot[1-S].Age >= Foot[1-S].Takes*(bOver ? 1. : .8) && !bLeaps;
					// (One after the other, and first the one whose way keeps clear of the leg that stands: that shows only once they have begun to go.)
					Wants[S] = bWants && Wants[1-S] <= 0. ? Wants[S]+Dt : 0.;
					const double Ready = bOver ? .06 : Readies;
					if (bStays && !bOver && Wants[S] > Readies && Foot[1-S].bDown && Foot[1-S].Off.Size() > 3. && Past(1-S, Up).Size() > Past(S, Up).Size()+2.) { Wants[1-S] = Wants[S]; Wants[S] = 0.; }
					if (bWants && (!bStays || Wants[S] > Ready)) { F.From = F.Off; F.Wide = Lacks.Size(); F.FromTurn = F.Turn; F.Age = 0.; F.Takes = bStays ? std::clamp(.26+.0075*F.Wide, Long, .5) : Long; F.Round = {}; Wants[S] = 0.; ++Steps;
						if (const FV By = Past(S, Up); bStays && By.Size() < Room) { const FV Out = Body.R.Turn({S == 0 ? 1. : -1., 0., 0.}); F.Round = ((By.Dot(Out) > 0. ? By.Unit(Out) : Out)*(Room-(By.Dot(Out) > 0. ? By.Size() : -By.Size()))).Capped(16.); } }
				}
				// (A body that turns on takes a planted foot along, on its ball, once the hip has nothing left to give.)
				if (const double Yaw = F.Turn.Dot(Up), Over = std::abs(Yaw)-Pivot; Over > 0.)
				{
					const double Less = std::min(Over*(1.-std::exp(-20.*Dt)), 15.7*Dt)*(Yaw > 0. ? 1. : -1.);
					F.Turn = F.Turn-Up*Less; if (F.Age < F.Takes) { F.FromTurn = F.FromTurn-Up*Less; }
				}
				if (F.Off.Size() < .15 && F.Turn.Size() < .01 && !(bStays && F.bDown)) { F.Off = F.Turn = {}; }
				// (Never lower than the new motion has the lower of its feet: that is the floor.)
				if (const double Under = Least-(Due+F.Off-Body.T).Dot(Up); Under > 0. && F.Off.Dot(Up) < 0. && !bEdges) { F.Off += Up*std::min(Under, -F.Off.Dot(Up)); }
				// (What is left over of the old height comes on top of a foot that is lifted anyway, and a small step went up to the knee: it lifts nothing by itself.)
				if (const double Lift = F.Off.Dot(Up); bLowStep && Lift > 0.) { F.Off = F.Off-Up*(Lift-std::clamp((F.At-Body.T).Dot(Up)-Tall, 0., Lift)); }
				const FV At = Due+F.Off+Up*F.High+(F.Age < F.Takes ? F.Round*Bulge(F.Age/F.Takes) : FV{});
				F.Speed = (At-F.At)*(1./Dt); F.At = At; F.Turned = (FQ::Of(F.Turn)*DueTurn).Unit();
				bAny |= F.Off.Size() > 0. || F.Turn.Size() > 0. || F.High > 0.;
			}
			if (bShifts)
			{
				FV Goes1;
				for (int S = 0; S < 2; ++S)
				{
					const FFoot& F = Foot[S]; const double T = F.Age/F.Takes;
					if (!bStays || bLow || !(Wants[S] > 0. || T < .7)) { continue; }
					Goes1 = (Foot[1-S].At-Body.At(P.B[Pelvis].T)).Across(Up); Goes1 = (Goes1*.55).Capped(6.);
				}
				const double E = std::exp(-Leans*Dt); const FV C = OverSpeed+(Over-Goes1)*Leans;
				Over = Goes1+(Over-Goes1+C*Dt)*E; OverSpeed = (Over-Goes1)*-Leans+C*E;
				if (Over.Size() < .03 && OverSpeed.Size() < .1) { Over = OverSpeed = {}; }
				Lean = Body.R.Inv().Turn(Over); bAny |= Over.Size() > 0.;
			}
			bBusy = bAny;
			for (int S = 0; S < 2; ++S)
			{
				const FQ R = (Body.R.Inv()*Foot[S].Turned).Unit();
				const FV Reach = Raw.B[Of(SpaceBody::Foot, S)].Local(Raw.B[Of(Ball, S)].T);
				Goal[S] = {R, Body.Local(Foot[S].At)-R.Turn(Reach)};
			}
		}

		FX Goal[2];
		bool bBusy = false;
		double Far = 34., Lands = 45., Lifts = 85., Rate = 16., Whirl = 17., Long = .3, Pivot = .8;
		double Slides = 20., Clears = 1.4, Behind = 7., Readies = .17, Leans = 12., Room = 17.;

	private:
		static double Bulge(double T) { return 16.*T*T*(1.-T)*(1.-T); }
		/** Where the way of this foot passes the other one closest, seen from that. */
		FV Past(int S, const FV& Up) const
		{
			const FV From = (Foot[S].At-Foot[1-S].At).Across(Up), Go = (Ahead-Foot[S].Off).Across(Up);
			return From+Go*std::clamp(-From.Dot(Go)/std::max(Go.Dot(Go), 1.e-6), 0., 1.);
		}
		struct FFoot { FV Round; FV Raw, RawSpeed, At, Off, Turn, Speed, Drift, Spin, From, FromTurn; FQ Turned, RawTurn; double Age = 9., High = 0., Floor = 3., Takes = .3, Wide = 0.; bool bDown = true; };
		FFoot Foot[2];
		FX Stood;
		FV Over, OverSpeed; double Wants[2] = {0., 0.};
		double AllAhead = 0.; int First = 0; // (as it was when they began to move over; which foot steps out)
		double Calm = 0., Rested = 0., Waited = 0., Goes = 9., Walked = 9., Met = 9.; // (at rest for so long; since they set off; since they had another body)
	};
}
