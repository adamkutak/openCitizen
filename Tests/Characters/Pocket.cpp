// clang++ -std=c++20 -I Source/SpaceGame/Public Tests/Characters/Pocket.cpp -o /tmp/pocket && /tmp/pocket
// A hand in a pocket is in it, in trousers as in a coat (SpaceBodyPocket.h), the wrist at the opening; bones keep their length, it goes in and out without a jump.
#include "SpaceBodyPocket.h"
#include <cstdio>
using namespace SpaceBody;

/** Upright, the left hand beside the hip, Off cm further out than the hip bone's own side, fingers bent inward. */
static FPose Beside(double Off)
{
	FPose P; P.B[Pelvis] = {FQ{}, {0., 0., 95.}};
	for (int I = 1; I < Count; ++I)
	{
		FV To{0., 0., 9.};
		if (I >= SideL)
		{
			const int J = (I-SideL)%PerSide; const double Side = I < SideL+PerSide ? 1. : -1.;
			To = J == Collar ? FV{4.*Side, 0., 5.} : J == Upper ? FV{14.*Side, 0., 0.} : J == Lower ? FV{8.*Side, -4., -25.} : J == Hand ? FV{-4.*Side, 8., -23.} : J == Thigh ? FV{10.*Side, 0., -4.}
				: J == Ball ? FV{0., 14., -6.} : J > Hand && J < Thigh ? ((J-Thumb1)%3 ? FV{-1.6*Side, 1.5, -2.2} : FV{-2.*Side, 1.5*((J-Thumb1)/3)-3., -8.}) : FV{0., 0., -42.};
		}
		P.B[I] = P.B[Above(I)]*FX{FQ{}, To};
	}
	const FX H = P.B[Of(Hand, 0)]; MoveHand(P, 0, {H.R, H.T+FV{Off, 0., 0.}});
	return P;
}

int main()
{
	int Wrong = 0; const auto Say = [&](bool bGood, const char* What, double Is) { if (!bGood) { ++Wrong; std::printf("WRONG: %s (%.2f)\n", What, Is); } };
	FInput In; In.Dt = 1.f/30.f; In.To[0] = std::uint8_t(SpaceDaily::EFrame::Hip); In.T[0] = 1.f;
	double Shows = -1.e9, Before = -1.e9, Wrist = -1.e9, Leap = 0.;
	for (const char* Name : {"SKM_Orbital_hand_averagemale", "SKM_Orbital_transit_averagemale", "SKM_Orbital_fitter_averagemale"})
	{
		const FShape Shape = ShapeOf(Name);
		for (double Off : {0., 2., 4.})
		{
			const FPose Was = Beside(Off); FPocket Pocket; FPose P, Last;
			for (int I = 0; I < 90; ++I)
			{
				P = Was; const bool bIn = I >= 4 && I <= 60; In.OnBody[0] = bIn ? 1.f : 0.f; In.Pockets = bIn ? 1 : 0; Pocket.Solve(P, Shape, In);
				if (I) { Leap = std::max(Leap, (P.B[Of(Hand, 0)].T-Last.B[Of(Hand, 0)].T).Size()); } Last = P;
				if (I != 55) { continue; }
				for (int B : {Of(Index1, 0), Of(Middle1, 0), Of(Middle2, 0), Of(Middle3, 0), Of(Pinky1, 0)}) { Before = std::max(Before, FPalm::Cloth(Was, Shape, Was.B[B].T).Out); Shows = std::max(Shows, FPalm::Cloth(P, Shape, P.B[B].T).Out); }
				Wrist = std::max(Wrist, FPalm::Cloth(P, Shape, P.B[Of(Hand, 0)].T).Out);
				for (int B = Of(Lower, 0); B <= Of(Pinky3, 0); ++B) { const double Long = (P.B[B].T-P.B[Above(B)].T).Size()-(Was.B[B].T-Was.B[Above(B)].T).Size(); Say(std::abs(Long) < .02, "a bone changed its length", Long); }
			}
			Say((P.B[Of(Hand, 0)].T-Was.B[Of(Hand, 0)].T).Size() < 1.e-6, "the hand did not come back to the pose", 0.);
		}
	}
	Say(Shows < -.8, "a hand still shows", Shows); Say(Leap < 3., "the hand jumps, cm a frame", Leap);
	{ FInput Bag = In; Bag.Pockets = 1; Bag.OnBody[0] = 1.f; Bag.Item[0] = 1; const FPose Was = Beside(2.); FPose P = Was; FPocket Pocket; Pocket.Solve(P, ShapeOf("SKM_Orbital_hand_averagemale"), Bag); Say((P.B[Of(Hand, 0)].T-Was.B[Of(Hand, 0)].T).Size() < 1.e-9, "a hand with something in it was moved", 0.); }
	std::printf("knuckles and fingers %.1f cm out, then %.1f; wrist %.1f; most in a frame %.2f cm; %d wrong\n", Before, Shows, Wrist, Leap, Wrong);
	return Wrong != 0;
}
