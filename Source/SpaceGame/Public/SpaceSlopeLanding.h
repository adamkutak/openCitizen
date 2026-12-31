#pragma once

#include "PlanetTypes.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

/**
 * How a ship lies on sloping ground: on the plane of her feet, up to the steepest she is left standing on. Steeper ground does not
 * take her: she stays in the hover clear of the hillside. Metres; ahead, right, up. Heights are above any one datum.
 */
namespace spaceflight::slope
{
	constexpr double MostDeg = 12.;         // she lies down on this
	constexpr double LeaveDeg = 10.5;       // and once refused, only on less than this
	constexpr double ClearM = 1.5;          // how far the refused hull keeps off the highest ground under her
	constexpr double RiseMps = 1.6;         // and how fast she is eased up to that
	inline double MostGrade() { return std::tan(MostDeg*planet::kPi/180.); }

	struct Foot { double X = 0., Y = 0., GroundM = 0.; };

	struct Plane
	{
		double HeightM = 0.;                // under her origin
		double Fore = 0., Right = 0.;       // as she lies
		double SlopeDeg = 0.;               // as the ground is
		double At(const double X, const double Y) const { return HeightM + Fore*X + Right*Y; }
	};

	/** The plane through three feet or best through more, no steeper than Most, raised until no foot is in the ground. */
	template<std::size_t N>
	Plane Lay(const std::array<Foot,N>& Feet, const int Count, const double Most)
	{
		Plane Out;
		const int Used = std::clamp(Count, 0, static_cast<int>(N));
		if (Used < 1) { return Out; }
		double X = 0., Y = 0., Z = 0.;
		for (int I=0; I<Used; ++I) { X += Feet[I].X; Y += Feet[I].Y; Z += Feet[I].GroundM; }
		X /= Used; Y /= Used; Z /= Used;
		double XX = 0., XY = 0., YY = 0., XZ = 0., YZ = 0.;
		for (int I=0; I<Used; ++I)
		{
			const double A = Feet[I].X-X, B = Feet[I].Y-Y, H = Feet[I].GroundM-Z;
			XX += A*A; XY += A*B; YY += B*B; XZ += A*H; YZ += B*H;
		}
		const double Det = XX*YY - XY*XY;
		if (Det > 1.e-6)
		{
			Out.Fore = (XZ*YY - YZ*XY)/Det;
			Out.Right = (YZ*XX - XZ*XY)/Det;
		}
		const double Grade = std::hypot(Out.Fore,Out.Right);
		Out.SlopeDeg = std::atan(Grade)*180./planet::kPi;
		if (Grade > Most) { Out.Fore *= Most/Grade; Out.Right *= Most/Grade; }
		Out.HeightM = Feet[0].GroundM - Out.Fore*Feet[0].X - Out.Right*Feet[0].Y;
		for (int I=1; I<Used; ++I)
		{
			Out.HeightM = std::max(Out.HeightM, Feet[I].GroundM - Out.Fore*Feet[I].X - Out.Right*Feet[I].Y);
		}
		return Out;
	}

	/** Whether the ground refuses her, with a margin so that she does not waver at the limit. */
	inline bool Refuses(const bool Refused, const double SlopeDeg) { return SlopeDeg > (Refused ? LeaveDeg : MostDeg); }

	/** Her height over her standing height while refused: never a jump, only eased up, and never pulled down. */
	inline double Hold(const double NowM, const double WantM, const double AboveM, const double Dt)
	{
		return std::min(WantM, std::max(NowM, std::max(AboveM, 0.)) + RiseMps*Dt);
	}
}
