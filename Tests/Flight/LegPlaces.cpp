// Prints where the Wyvern's landing legs stand (SpaceLandingLeg.h), for Tools/tests/test_flicker.py: legs_places <gear 0..1>, on level ground.
#include "SpaceLandingLeg.h"

#include <cstdio>
#include <cstdlib>

int main(int Count, char** Words)
{
	using namespace spaceflight::leg;
	const double Gear = Count > 1 ? std::atof(Words[1]) : 1.;
	Surface Floor;
	if (Gear > .99) { Floor.HeightM = 0.; }
	std::printf("%.9g\n", Door(Gear));
	for (int Id = 0; Id < spaceflight::leg::Count; ++Id)
	{
		const Position P = Solve(Id, Gear, Gear > .99, Floor);
		std::printf("%.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g %.9g\n", P.OriginM.x, P.OriginM.y, P.OriginM.z, P.Pitch, P.Yaw,
			P.Scale, P.Stroke, P.SealScale, P.Top.x, P.Top.y, P.Top.z, P.Base.x, P.Base.y, P.Base.z, P.Knee.x, P.Knee.y, P.Knee.z);
	}
	return 0;
}
