#pragma once

#include "PlanetTypes.h"

// The helm and the standalone handling tests share this solver. All vectors are in the
// SHIP frame (+X nose, +Y starboard, +Z roof), in metres, seconds and radians. There
// is no privileged global Z, including when crossing a planetary pole or flying inverted.
namespace spaceflight
{
	using planet::Vec3d;

	// Integrate the full rendered frame through transient stalls. This bounds
	// work after e.g. a debugger pause at fifteen 120 Hz physics substeps.
	constexpr double MotionSeconds(const double FrameDt)
	{
		return FrameDt < .0001 ? .0001 : FrameDt > .125 ? .125 : FrameDt;
	}

	struct Environment
	{
		double Density = 0.0;       // sea-level Arden = 1
		double Gravity = 0.0;       // local m/s^2
		double LimitMps = 300.0;    // computed from clearance, plant output and class
		double EnginePips = 2.0;
		double Cooling = 1.0;
		double EnginePower = 1.0;
		double Agility = 1.0;
		double GroundGapM = 1.e9;    // from feet to nearest terrain or solid deck
		Vec3d RateLimit{1.9, 1.15, 0.85};
		Vec3d WindMps;
		double Turbulence = 0.0;
		bool Landed = false;
		bool Gear = false;
		bool Ramp = false;
		double MaxBoost = 1.;
		double Recharge = 1.;

		double ReserveRate() const
		{
			return (0.06 + 0.021 * EnginePips) * (0.4 + 0.6 * Cooling) * Recharge;
		}
	};

	struct Controls
	{
		Vec3d Stick;
		Vec3d Rates; // expressed about the positive body axes. Nose-up is negative Y.
		bool Decoupled = false;
		bool Boost = false;
		bool Brake = false;
		bool GearLocked = false;   // occupied helm and all legs deployed
	};

	struct State
	{
		double Governor = 1.0;
		double HoldMps = 0.0;
		double Reserve = 1.0;
		double RechargeRate = 0.0;  // reserve per second between burns
		double Boost = 0.0;
		double AxialLoad = 0.0;     // forward impulse supplied by the rear drives
		double Density = 0.0;
		double Wing = 0.0;
		double IncidenceRad = 0.0;
		double SlipRad = 0.0;
		double TurnAuthority = 1.0;
		Vec3d WindMps;
		double Turbulence = 0.0;
		bool Exhausted = false;
		bool Braking = false;
		bool AutoBank = false;
		bool Flaring = false;
		bool Precision = false;
		double HoverLimitMps = 0.;
		Vec3d HoverCommandMps;     // level nose, right, local vertical

		double YawLimit(const Environment& Env) const { return Env.RateLimit.z * TurnAuthority * (1.0 - 0.48 * Wing); }
		double PitchLimit(const Environment& Env) const { return Env.RateLimit.y * TurnAuthority * (1.0 + 0.12 * Wing); }

		// Edge-triggered input. Call once per frame, never once per physics substep.
		void SetSpeed(int WheelSteps, bool ToggleHold, double ForwardMps, double LimitMps);
		void CancelAssist();
		void StepBoost(double Dt, const Environment& Env, bool Requested, bool ButtonHeld);
	};

	// Under the brake, a low-speed pilot with the gear down can translate
	// over the field in metres per second. With no input the ship stops.
	constexpr double HoverGain = 6.35;
	Vec3d HoverRates(double HeightM, double Governor);
	struct HoverProjection
	{
		Vec3d VelocityMps;
		Vec3d OffsetM;
		double Seconds = 0.;
		bool Touchdown = false;
	};
	HoverProjection PredictHover(const State& Pilot, const Vec3d& VelocityMps, double HeightM,
		const Vec3d& Slope = {}, double YawRate = 0.);

	// A single shared strut stroke lowers the whole sprung hull. The feet
	// stay planted on the contact plane, including on a moving landing deck.
	struct Suspension
	{
		double StrokeM = 0.0;
		double VelocityMps = 0.0;
		void Contact(double SinkMps);
		double Settle(double Dt);
	};

	/** Whether the deployment sequence must begin to finish before touchdown. */
	bool LandingApproach(double GapM, double SinkMps, double HorizontalMps, double DeploySeconds);

	struct LandingPlane
	{
		double HeightM = 0.0;
		double ForwardGrade = 0.0;
		double RightGrade = 0.0;
	};

	LandingPlane FitWyvernFeet(double CentreM, double NoseM, double PortM, double StarboardM, double MostGrade = .14);

	// The caller rotates by RotationRad, then applies DeltaMps in that NEW frame.
	// With no thrust or external forces DeltaMps stays exactly zero through any roll.
	struct Impulse
	{
		Vec3d RotationRad;
		Vec3d Rate;
		Vec3d DeltaMps;
		double Load = 0.0;
	};

	double RelativeDensity(double SeaLevel, double HeightM, double TopM);
	Vec3d Rotate(const Vec3d& V, const Vec3d& AxisAngle);
	Impulse Step(double Dt, const Environment& Env, const Controls& In, State& Pilot,
		const Vec3d& VelocityMps, const Vec3d& Up, const Vec3d& Rate);
}
