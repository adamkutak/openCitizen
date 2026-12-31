#pragma once

#include "SpaceFlightModel.h"
#include "SpaceLandingLeg.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace spaceflight::field
{
	// Distances are in the plane perpendicular to local gravity. Forward
	// and starboard are positive. The first three points are the legs.
	enum Point { Nose, Port, Starboard, Ramp, Middle, Bow, LFore, RFore, LWing, RWing,
		LEngine, REngine, LBelly, RBelly, LToe, RToe, Points };
	inline constexpr std::array<Vec3d,Points> Sounding{{
		leg::StationM[0], leg::StationM[1], leg::StationM[2], leg::RampToeM, {},
		{12.65,0.,0.}, {4.2,-2.41,0.}, {4.2,2.41,0.}, {-4.8,-9.62,0.}, {-4.8,9.62,0.},
		{-8.58,-4.26,0.}, {-8.58,4.26,0.}, {-6.42,-1.8,0.}, {-6.42,1.8,0.},
		{leg::RampToeM.x,-1.02,0.}, {leg::RampToeM.x,1.02,0.}
	}};

	struct Surface
	{
		double HeightM = 0.;
		bool Underwater = false;
		bool Structure = false;
	};

	enum class Status { Clear, Water, Slope, Rock, RampGap, Broken, Drift, Sink, Gear, Level, Down };

	struct Survey
	{
		std::array<float,Points> RiseM{};
		double SlopeDeg = 0.;
		double UphillRad = 0.;
		double ToeM = 0.;
		double DriftMps = 0.;
		double ForwardMps = 0.;
		double RightMps = 0.;
		double SinkMps = 0.;
		double RollErrorDeg = 0.;
		double PitchErrorDeg = 0.;
		std::uint32_t Wet = 0;
		std::uint32_t High = 0;
		std::uint32_t Solid = 0;
		bool Live = false;
		Status Site = Status::Clear;
		Status Message = Status::Clear;

		static constexpr std::uint32_t Bit(int I) { return 1u << I; }
		bool Clear(int I) const { return !((Wet|High)&Bit(I)); }
		bool Blocked() const { return Site != Status::Clear; }

		void Move(const Vec3d& LocalMps, double PitchRad, double RollRad, bool GearDown, bool Landed)
		{
			ForwardMps = LocalMps.x;
			RightMps = LocalMps.y;
			SinkMps = -LocalMps.z;
			DriftMps = std::hypot(ForwardMps,RightMps);
			const double Offset = 180./planet::kPi;
			PitchErrorDeg = PitchRad*Offset - std::cos(UphillRad)*SlopeDeg;
			RollErrorDeg = RollRad*Offset + std::sin(UphillRad)*SlopeDeg;
			const bool Tilted = std::hypot(PitchErrorDeg,RollErrorDeg)>8.;
			Message = Blocked() ? Site : Landed ? Status::Down : !GearDown ? Status::Gear
				: SinkMps > 4.2 ? Status::Sink : DriftMps > 2. ? Status::Drift
				: Tilted ? Status::Level : Status::Clear;
		}
	};

	// The prediction and the actual hull share FitWyvernFeet. Height alone
	// misses steep terrain, the lowered ramp lip and rocks under a nacelle.
	template<typename Probe>
	Survey Measure(Probe&& Read, const double MostDeg = 6.35, const double MostGrade = .14)
	{
		Survey Out;
		std::array<double,Points> Floor{};
		for (int I=0; I<Points; ++I)
		{
			const Surface At = Read(Sounding[I].x,Sounding[I].y);
			if (!std::isfinite(At.HeightM)) { return {}; }
			Floor[I] = At.HeightM;
			if (At.Underwater) { Out.Wet |= Survey::Bit(I); }
			if (At.Structure) { Out.Solid |= Survey::Bit(I); }
		}
		Out.Live = true;
		const LandingPlane Base = FitWyvernFeet(Floor[Middle],Floor[Nose],Floor[Port],Floor[Starboard],MostGrade);
		const double Fore = (Floor[Nose]-(Floor[Port]+Floor[Starboard])*.5)/9.65;
		const double Right = (Floor[Starboard]-Floor[Port])/6.30;
		Out.SlopeDeg = std::atan(std::hypot(Fore,Right))*(180./planet::kPi);
		Out.UphillRad = std::atan2(Right,Fore);
		for (int I=0; I<Points; ++I)
		{
			const auto& P = Sounding[I];
			const double Rise = Floor[I]-(Base.HeightM+P.x*Base.ForwardGrade+P.y*Base.RightGrade);
			Out.RiseM[I] = static_cast<float>(Rise);
			const double MaxRise = I==LWing || I==RWing ? 1.18 : I==Bow ? 1.06 : .59;
			if ((I<3 && (Rise<-.123 || Rise>.172)) ||
				(I>=Middle && I<LToe && Rise > MaxRise))
			{
				Out.High |= Survey::Bit(I);
			}
		}
		Out.ToeM = Out.RiseM[Ramp];
		// The ramp's 4.37 m run and 8 degree actuator have about 0.6 m of
		// vertical reach. Reserve travel for the suspension and local grade.
		const bool BadLip = std::abs(Out.ToeM)>.47 || std::abs(Out.RiseM[LToe]-Out.RiseM[RToe])>.227
			|| std::abs(Out.RiseM[LToe]-Out.ToeM)>.179 || std::abs(Out.RiseM[RToe]-Out.ToeM)>.179;
		constexpr auto Feet = Survey::Bit(Nose)|Survey::Bit(Port)|Survey::Bit(Starboard);
		constexpr auto Door = Survey::Bit(Ramp)|Survey::Bit(LToe)|Survey::Bit(RToe);
		if (BadLip) { Out.High |= Door; }
		const bool SplitDeck = (Out.Solid&Feet) && (Out.Solid&Feet)!=Feet;
		Out.Site = (Out.Wet&(Feet|Door|Survey::Bit(Middle))) ? Status::Water
			: Out.SlopeDeg > MostDeg ? Status::Slope : (Out.High&~(Door|Feet)) ? Status::Rock
			: (Out.High&Feet) || SplitDeck ? Status::Broken : BadLip ? Status::RampGap : Status::Clear;
		if (Out.Site == Status::Slope || SplitDeck) { Out.High |= Feet; }
		Out.Message = Out.Site;
		return Out;
	}

	// Let the port's approach scope own prepared landings. A settled
	// survey can remain on STS briefly while weight goes on the shoes.
	inline bool Needed(double GapM, double SpeedMps, double ClimbMps, bool GearOut,
		bool Prepared, bool OnGround, double SettledSeconds)
	{
		return !Prepared && GearOut && GapM>=0. && GapM<96. && SpeedMps<31.
			&& ClimbMps<2.5 && (!OnGround || SettledSeconds<5.);
	}
}
