#pragma once

#include <algorithm>

/** Own eyes and the hidden head. Lengths in cm. */
namespace SpaceHeadView
{
	/** Between the outside view and their own eyes the camera is still a metre or two away: without its head the body is an open collar until it has come in. */
	constexpr double GoneWithin = 28., ThereBeyond = 34.;

	/** Whether the head may change over now. bHide: it is on its way out of view. Share: how far the view is outside, 0 to 1. */
	inline bool MayChange(bool bHide, double CameraToEyeCm, double Share)
	{
		return bHide ? CameraToEyeCm < GoneWithin || Share <= 0. : CameraToEyeCm > ThereBeyond || Share >= 1.;
	}

	/** Bending over a load the eye goes where the head goes; standing it keeps its own calm height. */
	inline double WithHead(double Bend, double ShelfReach)
	{
		const double X = std::clamp(std::max(Bend/.2, ShelfReach), 0., 1.);
		return X*X*(3.-2.*X);
	}
	constexpr double FollowPerSec = 30.; // (12 trailed it by a hand's breadth)
}
