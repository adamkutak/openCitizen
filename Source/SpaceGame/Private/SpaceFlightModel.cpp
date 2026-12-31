#include "SpaceFlightModel.h"

#include <algorithm>
#include <cmath>

namespace spaceflight
{
	using planet::clampd;
	using planet::dot;
	using planet::length;
	using planet::lerpd;
	using planet::saturate;
	using planet::smoothstep;

	namespace
	{
		double Blend(const double Response, const double Dt)
		{
			return -std::expm1(-Response * Dt);
		}

		Vec3d LimitLength(const Vec3d& V, const double MaxLength)
		{
			const double Size = length(V);
			return Size > MaxLength && Size > 0.0 ? V * (MaxLength / Size) : V;
		}

		Vec3d ClampAxes(const Vec3d& V, const Vec3d& Limit)
		{
			return {clampd(V.x, -Limit.x, Limit.x), clampd(V.y, -Limit.y, Limit.y), clampd(V.z, -Limit.z, Limit.z)};
		}

		// Preserve small velocity requests, then compress the remainder of
		// the input range up to the authority of the side jets. A large
		// diagonal input can still spend its spare thrust going forward.
		Vec3d Translate(const Vec3d& Raw, const Vec3d& Stick, double MaxSide)
		{
			if (MaxSide>=1.) { return Stick; }
			const double Knee = std::min(.25, .62*MaxSide);
			const double Side = std::min(std::abs(Raw.y),1.);
			if (Side<=Knee) { return Stick; }
			const double Demand = lerpd(Knee,MaxSide,(Side-Knee)/(1.-Knee));
			return LimitLength({Raw.x,std::copysign(Demand,Raw.y),Raw.z},1.);
		}
	}

	double RelativeDensity(const double SeaLevel, const double HeightM, const double TopM)
	{
		if (SeaLevel <= 0.0 || TopM <= 0.0 || HeightM >= TopM)
		{
			return 0.0;
		}
		// Height is relative to the sphere, so passing over a ridge cannot change lift.
		const double H = std::max(HeightM, 0.0) / TopM;
		return SeaLevel * std::exp(-4.3 * H) * (1.0 - smoothstep(0.74, 1.0, H));
	}

	Vec3d Rotate(const Vec3d& V, const Vec3d& AxisAngle)
	{
		const double Angle = length(AxisAngle);
		if (Angle <= 1.e-12)
		{
			return V;
		}
		const Vec3d Axis = AxisAngle * (1.0 / Angle);
		const double C = std::cos(Angle);
		return V * C + planet::cross(Axis, V) * std::sin(Angle) + Axis * (dot(Axis, V) * (1.0 - C));
	}

	void State::SetSpeed(const int WheelSteps, const bool ToggleHold, const double ForwardMps, const double LimitMps)
	{
		Governor = clampd(Governor + 0.1 * WheelSteps, 0.1, 1.0);
		if (ToggleHold)
		{
			HoldMps = HoldMps > 0.0 || ForwardMps < 2.0 ? 0.0 : ForwardMps;
		}
		// Capturing a speed never commands an acceleration on the way out of a port.
		HoldMps = std::min(HoldMps, Governor * LimitMps);
	}

	void State::CancelAssist()
	{
		HoldMps = 0.0;
		AxialLoad = 0.0;
		Wing = IncidenceRad = SlipRad = 0.0;
		WindMps = {};
		Turbulence = 0.0;
		TurnAuthority = 1.0;
		Braking = false;
		Precision = false;
		HoverLimitMps = 0.;
		HoverCommandMps = {};
		AutoBank = false;
		Flaring = false;
	}

	bool LandingApproach(const double GapM, const double SinkMps, const double HorizontalMps, const double DeploySeconds)
	{
		// Allow a slow hovering approach to an elevated pad, or a vertical descent
		// from altitude. A low, fast fly-by should never lower the wheels.
		const double Need = clampd(std::max(SinkMps, 0.0) * (DeploySeconds + 2.4) + 45.0, 90.0, 700.0);
		return GapM < Need && HorizontalMps < 42.0;
	}

	LandingPlane FitWyvernFeet(const double CentreM, const double NoseM, const double PortM, const double StarboardM, const double MostGrade)
	{
		// Feet in Content/Ships/V7/wyvern_v7_report.json. Limit bank and pitch
		// independently, raising the plane if the ground is steeper at one foot.
		const double Pitch = clampd((NoseM - (PortM + StarboardM) * 0.5) / 9.65, -MostGrade, MostGrade);
		const double Bank = clampd((StarboardM - PortM) / 6.30, -MostGrade, MostGrade);
		const double Aft = std::max(PortM + 3.15 * Bank, StarboardM - 3.15 * Bank) + 2.20 * Pitch;
		const double Height = std::max(std::max(NoseM - 7.45 * Pitch, Aft), CentreM - 0.65);
		return {Height, Pitch, Bank};
	}

	void Suspension::Contact(const double SinkMps)
	{
		// Travel peaks at 13 cm for hard contact. A standing ship can't wind
		// up the spring by repeatedly applying negative thrust.
		if (SinkMps > 0.12 && StrokeM < 0.002)
		{
			VelocityMps = std::min(3.35, 0.62 * SinkMps + 0.61 * std::sqrt(SinkMps));
		}
	}

	double Suspension::Settle(const double Dt)
	{
		if (VelocityMps == 0.0 && StrokeM == 0.0)
		{
			return 0.0;
		}
		// Exact step of a critically damped spring. No constraint chatter at rest.
		constexpr double Frequency = 9.5;
		const double Initial = StrokeM;
		const double C = VelocityMps + Frequency * Initial;
		const double Attenuation = std::exp(-Frequency * Dt);
		StrokeM = (Initial + C * Dt) * Attenuation;
		VelocityMps = (VelocityMps - C * Frequency * Dt) * Attenuation;
		if (StrokeM < 0.0001 && std::abs(VelocityMps) < 0.002)
		{
			StrokeM = VelocityMps = 0.0;
		}
		return Initial - StrokeM;
	}

	void State::StepBoost(const double Dt, const Environment& Env, const bool Requested, const bool ButtonHeld)
	{
		Density = Env.Density;
		RechargeRate = Env.EnginePower > 0.0 ? Env.ReserveRate() : 0.0;
		WindMps = !Env.Landed && Env.Density > 0.0 ? Env.WindMps : Vec3d();
		Turbulence = !Env.Landed && Env.Density > 0.0 ? saturate(Env.Turbulence) : 0.0;
		if (!ButtonHeld && Reserve >= 0.22)
		{
			Exhausted = false;
		}
		const bool Available = Requested && !Exhausted && Env.EnginePower > 0.0 && !Env.Landed && !Env.Ramp && !Env.Gear;
		if (Available)
		{
			Reserve = std::max(0.0, Reserve - Dt / (4.4 + 0.35 * Env.EnginePips));
			Exhausted = Reserve <= 0.0;
		}
		else if (Env.EnginePower > 0.0)
		{
			Reserve = std::min(1.0, Reserve + Dt * RechargeRate);
		}
		const double Target = Available ? saturate(Env.MaxBoost) * smoothstep(0.0, 0.08, Reserve) : 0.0;
		Boost = Env.Ramp || Env.Gear || Env.EnginePower <= 0.0 ? 0.0 : lerpd(Boost, Target, Blend(7.5, Dt));
	}

	Vec3d HoverRates(const double HeightM, const double Governor)
	{
		const double Full = smoothstep(.55,13.,HeightM);
		const double Scale = .32+.68*saturate(Governor);
		// X is the planar limit, Y the climb rate, Z the safe sink rate.
		return {Scale*lerpd(1.36,5.2,Full),Scale*lerpd(1.71,3.26,Full),Scale*lerpd(.51,3.43,Full)};
	}

	HoverProjection PredictHover(const State& Pilot, const Vec3d& VelocityMps, const double HeightM,
		const Vec3d& Slope, const double YawRate)
	{
		HoverProjection Result;
		Result.VelocityMps = VelocityMps;
		if (!Pilot.Precision || HeightM<=0.) { return Result; }
		const Vec3d Target = Pilot.HoverCommandMps;
		if (VelocityMps.z>=0. && Target.z>=0. && Slope.x==0. && Slope.y==0.) { return Result; }
		const Vec3d Limit = HoverRates(HeightM,Pilot.Governor);
		const double Sink = std::max(0.,-Target.z)/Limit.z;
		const double Climb = std::max(0.,Target.z)/Limit.y;
		constexpr double Dt = 1./24.;
		const double Gain = Blend(HoverGain,Dt);
		Vec3d Speed = VelocityMps;
		Vec3d Track(Target.x,Target.y,0.);
		const double SinYaw = std::sin(YawRate*Dt);
		const double CosYaw = std::cos(YawRate*Dt);
		const auto Rise = [&Slope](const Vec3d& StepM)
		{
			return StepM.z-Slope.x*StepM.x-Slope.y*StepM.y;
		};
		// Re-evaluate the taper as the ship descends. Keep the mark on the
		// current tangent plane and suppress long speculative projections.
		for (int Sample=0; Sample<120; ++Sample)
		{
			const double Gap = HeightM + Rise(Result.OffsetM);
			if (Gap<1.e-7) { Result.Touchdown=true; return Result; }
			const Vec3d Caps = HoverRates(Gap,Pilot.Governor);
			Track = {CosYaw*Track.x-SinYaw*Track.y,SinYaw*Track.x+CosYaw*Track.y,0.};
			const Vec3d Aim(Track.x*Caps.x/Limit.x,Track.y*Caps.x/Limit.x,Climb*Caps.y-Sink*Caps.z);
			const Vec3d Next = Speed+(Aim-Speed)*Gain;
			const Vec3d StepM = (Speed+Next)*(.5*Dt);
			const double StepHeight = Rise(StepM);
			if (StepHeight<=-Gap)
			{
				const double Fraction = -Gap/StepHeight;
				Result.OffsetM = Result.OffsetM+StepM*Fraction;
				Result.Seconds += Dt*Fraction;
				Result.Touchdown = true;
				return Result;
			}
			Result.OffsetM = Result.OffsetM+StepM;
			Result.Seconds += Dt;
			Speed = Next;
		}
		return Result;
	}

	Impulse Step(const double Dt, const Environment& Env, const Controls& In, State& Pilot,
		const Vec3d& VelocityMps, const Vec3d& Up, const Vec3d& Rate)
	{
		Impulse Out;
		const bool Powered = Env.EnginePower > 0.0;
		const bool WasBraking = Pilot.Braking;
		Pilot.Braking = Powered && In.Brake;
		const bool Coupled = Powered && (!In.Decoupled || Pilot.Braking);
		Pilot.Flaring = false;
		const double Height = Env.GroundGapM;
		// Arriving fast with a thrust key held is an ordinary hard stop.
		// Require neutral after that stop before accepting fine movement.
		Pilot.Precision = Pilot.Braking && !In.Decoupled && !Env.Landed && Env.Gear && In.GearLocked
			&& Height < (Pilot.Precision ? 135. : 120.) && Up.z>.84
			&& length(VelocityMps) < (Pilot.Precision ? 9. : 6.25)
			&& (Pilot.Precision || !WasBraking || dot(In.Stick,In.Stick)<.001);
		Pilot.HoverCommandMps = {};
		Pilot.HoverLimitMps = 0.;
		if (!Coupled || In.Brake || In.Stick.x < -0.01 || Env.Landed)
		{
			Pilot.HoldMps = 0.0;
		}
		const Vec3d Stick = In.Brake ? Vec3d() : LimitLength(In.Stick, 1.0);
		const bool HasThrust = dot(Stick, Stick) > 0.001;
		Pilot.StepBoost(Dt, Env, In.Boost && HasThrust, In.Boost);

		// Nose-first flight picks up wing authority, washing out in a deep slip or stall.
		// Moving sideways or lifting off vertically never engages a bank turn.
		const Vec3d AirRelative = VelocityMps - Pilot.WindMps;
		const double Forward = std::max(AirRelative.x, 0.0);
		const double Airspeed = Forward * std::sqrt(Env.Density);
		const double Speed = length(AirRelative);
		const double Alignment = Forward / std::max(Speed, 1.0);
		const double Across = std::sqrt(VelocityMps.x * VelocityMps.x + VelocityMps.y * VelocityMps.y);
		const double StationKeeping = Pilot.Precision ? 1. : Coupled && Pilot.HoldMps == 0.0 && std::abs(Stick.x) + std::abs(Stick.y) < 0.02
			? 1.0 - smoothstep(2.0, 24.0, Across) : 0.0;
		const double Wing = smoothstep(28.0, 86.0, Airspeed) * smoothstep(0.55, 0.92, Alignment) * (1.0 - StationKeeping);
		Pilot.Wing = Wing;
		Pilot.IncidenceRad = std::atan2(-AirRelative.z, std::max(1.0, Forward));
		Pilot.SlipRad = std::atan2(AirRelative.y, std::max(1.0, Forward));

		// The most responsive part of a turn is about half speed. Full burn buys speed
		// at a cost in turn rate. Weight shift is gradual as air gets thinner.
		const double Fraction = length(VelocityMps) / std::max(Env.LimitMps, 1.0);
		const double Band = smoothstep(0.14, 0.48, Fraction) * (1.0 - smoothstep(0.62, 1.15, Fraction));
		const double Fast = smoothstep(0.80, 2.20, Fraction);
		const double Pips = 0.85 + 0.05 * Env.EnginePips;
		const double Torque = Pips * (0.86 + 0.26 * Band - 0.26 * Fast);
		Pilot.TurnAuthority = Torque;
		const Vec3d MaxRate{Env.RateLimit.x * Pips * (1.0 - 0.20 * Fast),
			Pilot.PitchLimit(Env), Pilot.YawLimit(Env)};
		Vec3d DesiredRate = Powered ? ClampAxes(In.Rates, MaxRate) : Vec3d();
		const double Bank = std::atan2(-Up.y, Up.z);
		if (!Coupled || std::abs(In.Rates.x) > 0.01 || Up.z <= 0.24 || Wing < 0.02 || In.Brake)
		{
			Pilot.AutoBank = false;
		}
		else if (std::abs(In.Rates.z) > 0.04 && std::abs(Bank) < 0.32)
		{
			Pilot.AutoBank = true;
		}
		// Steer a mouse-induced lean around the local vertical. Yaw about
		// the tilted hull roof would also keep pitching the nose down.
		// Fade to body axes near vertical. Manual bank remains in body axes.
		const double Coordinated = Pilot.AutoBank ? smoothstep(0.24, 0.55, Up.z) : 0.0;
		if (Pilot.AutoBank)
		{
			const double WantBank = 0.67 * Wing * Coordinated * clampd(In.Rates.z / std::max(0.01, Env.RateLimit.z), -1.0, 1.0);
			const double Yaw = DesiredRate.z * Coordinated;
			DesiredRate.x = clampd(3.1 * Coordinated * (Bank - WantBank) + Yaw * Up.x, -MaxRate.x, MaxRate.x);
			DesiredRate.y += Yaw * Up.y;
			DesiredRate.z += Yaw * (Up.z - 1.0);
		}
		if (Powered && Wing > 0.0)
		{
			// Bank into a turn about the local horizon. Use pitch as well as yaw:
			// the axes swap roles as the bank approaches 90 degrees.
			const double Tilt = -Up.y * smoothstep(0.0, 0.46, Up.z);
			const double Swing = Tilt * Wing * std::min(0.55, (12.0 + 2.7 * Env.Gravity) / std::max(Forward, 55.0));
			DesiredRate.x += Swing * Up.x * Coordinated;
			DesiredRate.y += Swing * Up.y;
			DesiredRate.z += Swing * Up.z;
			if (!Coupled)
			{
				// In free flight, the airstream slowly brings the nose into the wind.
				DesiredRate.y += 0.55 * Wing * Pilot.IncidenceRad;
				DesiredRate.z += 0.72 * Wing * Pilot.SlipRad;
			}
		}
		if (Pilot.Precision)
		{
			// Recentre the two tilt axes only when released. Yaw remains
			// under the pilot's hand for aligning with pad markings.
			// Hand off to the measured landing plane in the last few metres.
			const double Level = 2.24*smoothstep(5.,25.,Height);
			if (std::abs(In.Rates.x)<.01) { DesiredRate.x = -Level*Up.y; }
			if (std::abs(In.Rates.y)<.01) { DesiredRate.y = Level*Up.x; }
			DesiredRate = ClampAxes(DesiredRate,MaxRate*.65);
		}
		if (Env.Landed)
		{
			DesiredRate.x = DesiredRate.y = 0.0;
		}
		const double Response = clampd(9.6 * Env.Agility, 3.0, 15.0);
		const Vec3d RateChange = (DesiredRate - Rate) * Blend(Response, Dt);
		Out.Rate = Rate + RateChange;
		Out.RotationRad = DesiredRate * Dt - RateChange * (1.0 / Response);
		if (Coordinated > 0.0)
		{
			// Up rotates through the ship axes while the stick filter spins
			// up. Transport the yaw part of its rate to the new frame and
			// use the midpoint for this step. A rapid roll-in would otherwise
			// leave a residual dive even after the controls return to centre.
			const double Share = Coordinated / lerpd(1.0, Up.z, Coordinated);
			const Vec3d Shift = planet::cross(Up, Out.RotationRad) * Share;
			Out.RotationRad = Out.RotationRad + Shift * (0.5 * Out.RotationRad.z);
			Out.Rate = Out.Rate + Shift * Out.Rate.z;
		}
		const Vec3d V = Rotate(VelocityMps, -Out.RotationRad);
		const Vec3d Ambient = Rotate(Pilot.WindMps, -Out.RotationRad);
		const Vec3d Flow = V - Ambient;
		const Vec3d Vertical = Rotate(Up, -Out.RotationRad);

		// Passive forces are still present in decoupled flight. Apply pressure drag
		// implicitly so a fast re-entry can dissipate energy without reversing velocity.
		const double SlipSq = 1.0 - Alignment * Alignment;
		const double DragRate = Speed * Env.Density * (0.00018 + 0.00085 * SlipSq
			+ (Env.Gear ? 0.00045 : 0.0) + (Env.Ramp ? 0.00090 : 0.0) + (Pilot.Braking ? 0.0014 : 0.0));
		const double DragFraction = DragRate * Dt / (1.0 + DragRate * Dt);
		const Vec3d Drag = Flow * -DragFraction;
		const Vec3d Weight = Env.Landed ? Vec3d() : Vertical * -Env.Gravity;
		Vec3d Lift;
		Vec3d Trim;
		if (Wing > 0.0)
		{
			// Lift acts perpendicular to airflow. Banking spends vertical support
			// on a lateral turn, and a pull-up converts forward speed into climb.
			const Vec3d Wind = Flow * (1.0 / Speed);
			const Vec3d Normal = planet::normalized(Vec3d(0.0, 0.0, 1.0) - Wind * Wind.z);
			const double Pressure = Airspeed * Airspeed * 0.0012;
			const double Support = Coupled ? Env.Gravity / std::max(0.54, Vertical.z) : 16.0;
			Trim = Normal * (Wing * std::min(Pressure, Support));
			double Incidence = Wind.z;
			if (Coordinated > 0.0)
			{
				// A horizontal slip in a bank also crosses the roof axis.
				// Remove that component while coordinating a level turn so
				// the wing does not read it as a pull-up.
				const double Side = Wind.y * Vertical.z - Wind.z * Vertical.y;
				const double Plane = Vertical.y * Vertical.y + Vertical.z * Vertical.z;
				Incidence += Coordinated * Side * Vertical.y / std::max(Plane, 0.01);
			}
			const double Pull = clampd(-Incidence * std::min(Pressure * 12.0, 330.0), -52.0, 72.0);
			Lift = Trim + Normal * (Wing * Pull);
		}
		Out.DeltaMps = Drag + (Weight + Lift) * Dt;
		if (!Powered)
		{
			Pilot.AxialLoad = 0.;
			return Out;
		}

		// The governor scales the available acceleration in free drift as well:
		// even in deep space a single tap can make a precise docking correction.
		const double BaseLimit = Env.LimitMps * Pilot.Governor;
		const double RequestedLimit = lerpd(BaseLimit, Env.LimitMps * 3.0, Pilot.Boost);
		const double Push = std::max(30.0 * std::min(Env.EnginePower, 1.0), BaseLimit / 1.6)
			* (0.8 + 0.1 * Env.EnginePips);
		const bool Approach = Coupled && Env.Gear && !Env.Landed && Env.GroundGapM < 700.0
			&& Vertical.z > 0.74 && Stick.z < -0.02 && std::abs(Stick.x) < 0.65;
		// The landing controller may use the full braking reserve even when
		// the pilot has dialled down the speed limit for fine control.
		const double LandingPush = Approach ? std::max(Push, std::min(Env.EnginePower, 1.0) * 43.0) : Push;
		const double Budget = LandingPush * Dt * (Pilot.Braking ? 2.1 : 1.0 + 1.1 * Pilot.Boost);
		// At the foot of a dive the clearance governor reduces the main
		// thrust limit quickly. With assist on, a deliberate upward input
		// can also call on the landing jets to arrest the sink. Reserve
		// that extra impulse for +Z and fade it out before levelling off.
		const double Catch = Coupled && !Env.Landed && !Env.Ramp && Stick.z > .14
			? smoothstep(.14,.69,Stick.z)*smoothstep(.55,.88,Vertical.z)
				*smoothstep(1.,14.,-dot(V,Vertical))*(1.-smoothstep(280.,610.,Env.GroundGapM))
			: 0.;
		const double LiftBudget = Catch*std::max(0.,52.*std::min(1.,Env.EnginePower)*Dt-Budget);
		// Side jets steer the pilot's requested translation. Their scale
		// follows actual motion, independent of the large transit speed
		// ceiling in orbit. In dense flow the wings favour rolling into
		// the turn. Leave automatic slip correction and braking at full
		// strength, even at maximum atmospheric pressure.
		Vec3d Demand = Stick;
		if (Stick.y!=0. && RequestedLimit>0.)
		{
			const double FlowSpeed = std::max(Airspeed,.45*Speed*std::sqrt(Env.Density));
			const double Pressure = smoothstep(51.,141.,FlowSpeed);
			const double SideMps = lerpd(41.+.73*length(V),16.+.22*Forward,Pressure) * (.25+.75*Pilot.Governor);
			// Boost deliberately opens the auxiliary manifold for a hard
			// dodge. Dense air still limits broadside movement.
			const double Burst = Pilot.Boost * Pilot.Boost * (1.-.71*Pressure);
			if (Coupled)
			{
				Demand = Translate(In.Stick, Stick, lerpd(SideMps/RequestedLimit,1.,Burst));
			}
			else
			{
				// In free flight this scales only a live jet. No input leaves
				// momentum untouched, including during a roll or reversal.
				const double FractionY = std::min(.60,1.14*SideMps/std::max(LandingPush,.01));
				Demand.y *= lerpd(FractionY,.60,Burst);
			}
		}
		Vec3d Delta;
		if (Coupled)
		{
			Vec3d Want = Demand * RequestedLimit;
			if (Stick.x == 0.0 && !In.Brake)
			{
				Want.x = std::min(Pilot.HoldMps, BaseLimit);
			}
			if (Pilot.Precision)
			{
				const Vec3d Caps = HoverRates(Height,Pilot.Governor);
				const Vec3d Plane = LimitLength({In.Stick.x,In.Stick.y,0.},1.);
				const double Heave = clampd(In.Stick.z,-1.,1.)*(In.Stick.z>0. ? Caps.y : Caps.z);
				Pilot.HoverCommandMps = {Plane.x*Caps.x,Plane.y*Caps.x,Heave};
				Pilot.HoverLimitMps = Caps.x;
				const Vec3d Nose = planet::normalized(Vec3d(1.,0.,0.)-Vertical*Vertical.x);
				const Vec3d Right = planet::cross(Vertical,Nose);
				Want = Nose*Pilot.HoverCommandMps.x+Right*Pilot.HoverCommandMps.y+Vertical*Heave;
			}
			const double Gain = Pilot.Precision ? HoverGain : Pilot.Braking ? 4.1 : 1.0 + 0.2 * Env.EnginePips;
			Delta = (Want - V) * Blend(Gain, Dt);
			if (Approach)
			{
				// Shape only the vertical component. Retain horizontal corrections
				// and allow a less aggressive descent at reduced throttle.
				const double Gap = std::max(Env.GroundGapM, 0.0);
				const double MaxSink = std::min(0.76 + Gap * 0.46, std::sqrt(1.0 + 8.2 * Gap));
				const double Ask = dot(Want, Vertical);
				const double Desired = std::max(Ask, -MaxSink);
				Pilot.Flaring = Desired > Ask;
				const double Correction = (Desired - dot(V, Vertical)) * Blend(3.8, Dt);
				Delta = Delta + Vertical * (Correction - dot(Delta, Vertical));
			}
			// The hover jets carry just the portion of weight the wings cannot support.
			// The horizontal component of banked lift remains available for turning.
			Delta = Delta - Vertical * (dot(Weight + Trim, Vertical) * Dt);
			// Hold position over a pad in a crosswind. Reserve the required
			// thruster impulse, fading out the correction as the pilot departs.
			Delta = Delta - Ambient * (StationKeeping * DragFraction);
			if (Want.x > 0.0 && V.x > 0.0)
			{
				Delta.x -= 0.68 * Drag.x;
			}
		}
		else
		{
			Delta = Demand * Budget;
		}
		const double AskZ = Delta.z;
		Delta = ClampAxes(Delta, Vec3d(Delta.x < 0.0 ? 0.78 : 1.0, 0.60, 0.74) * Budget);
		Delta = LimitLength(Delta, Budget);
		Delta.z += clampd(AskZ-Delta.z,0.,.74*LiftBudget);
		Out.DeltaMps = Out.DeltaMps + Delta;
		Out.Load = saturate(length(Delta) / std::max(Budget, 1.e-9));
		// A vertical liftoff or lateral correction can load the plant
		// fully while the two main exhausts remain close to idle.
		const double Main = saturate(Delta.x / std::max(Budget,1.e-9));
		Pilot.AxialLoad += (Main-Pilot.AxialLoad)*Blend(7.3,Dt);
		return Out;
	}
}
