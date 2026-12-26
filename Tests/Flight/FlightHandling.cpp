// The same body-frame integrator used by ASpaceShip. See Tools/tests/test_space_flight_model.py.
#include "SpaceFlightModel.h"
#include "SpaceHullWeather.h"
#include "SpaceMouseStick.h"
#include "SpaceWyvernHelm.h"
#include "SpaceWyvernService.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace
{
	using namespace spaceflight;
	using planet::dot;
	using planet::length;

	int Checks = 0;

	void Require(const bool Condition, const char* Message)
	{
		++Checks;
		if (!Condition)
		{
			std::fprintf(stderr, "FAIL  %s\n", Message);
			std::exit(1);
		}
	}

	struct Run
	{
		Environment Env;
		State Pilot;
		Controls Input;
		Vec3d V;
		Vec3d Right{0., 1., 0.};
		Vec3d Up{0., 0., 1.};
		Vec3d Rate;
		Vec3d Travel;
		double Load = 0.;

		Vec3d ToWorld(const Vec3d& Local) const
		{
			return {dot(Local, planet::cross(Right, Up)), dot(Local, Right), dot(Local, Up)};
		}

		void Frame(const double FrameDt)
		{
			const double Seconds = MotionSeconds(FrameDt);
			const int N = std::max(1, static_cast<int>(std::ceil(120. * Seconds)));
			const double Dt = Seconds / N;
			for (int i = 0; i < N; ++i)
			{
				const Impulse Result = Step(Dt, Env, Input, Pilot, V, Up, Rate);
				Right = Rotate(Right, -Result.RotationRad);
				Up = Rotate(Up, -Result.RotationRad);
				Env.WindMps = Rotate(Env.WindMps, -Result.RotationRad);
				V = Rotate(V, -Result.RotationRad) + Result.DeltaMps;
				Rate = Result.Rate;
				Travel = Travel + ToWorld(V - Result.DeltaMps * 0.5) * Dt;
				Load = Result.Load;
			}
		}

		void Fly(const int Frames, const int Fps = 60)
		{
			for (int i = 0; i < Frames; ++i)
			{
				Frame(1. / Fps);
			}
		}
	};

	void CheckFramePacing()
	{
		// The movement recorder compares frame velocities in cm/s, multiplied by
		// their midpoint interval. A long frame must cover its whole distance.
		const double Seconds[] = {.021, .023, .0545, .023, .017, .046, .0532, .022, .083, .023, .112, .026};
		Run Coasting;
		Coasting.V.x = 57.4;
		Coasting.Input.Decoupled = true;
		Vec3d Previous = Coasting.V;
		double LastDt = 0.;
		double PeakCm = 0.;
		double Elapsed = 0.;
		for (double FrameDt : Seconds)
		{
			const Vec3d Before = Coasting.Travel;
			Coasting.Frame(FrameDt);
			const Vec3d Current = (Coasting.Travel - Before) * (1. / FrameDt);
			PeakCm = std::max(PeakCm, 50. * length(Current - Previous) * (FrameDt + LastDt));
			Previous = Current;
			LastDt = FrameDt;
			Elapsed += FrameDt;
		}
		Require(PeakCm < 1.e-6 && std::abs(Coasting.Travel.x - Elapsed * 57.4) < 1.e-8,
			"no artificial velocity discontinuity across 54-112 ms frames");
		Require(MotionSeconds(3.) == .125, "bounded recovery from suspension");
	}

	void CheckServiceAccess()
	{
		using wyvern::Target;
		using wyvern::ServiceTarget;
		const Vec3d Eye(3.25, -4.15, .155);
		const Vec3d Left(.36, 1.36, -.017);
		const Vec3d Right(-.36, 1.36, .105);
		Require(ServiceTarget(Eye, Left, 0.) == Target::Cover, "hatch shields avionics");
		Require(ServiceTarget(Eye, Right, .63) == Target::Cover, "hatch stops repairs in transit");
		Require(ServiceTarget(Eye, Left, 1.) == Target::Avionics, "left hatch bay");
		Require(ServiceTarget(Eye, Right, 1.) == Target::Cooler, "right hatch bay");
		Require(ServiceTarget(Eye, {-.46, 1.22, -.67}, 1.) == Target::Cover, "reach the deployed handle");
		Require(ServiceTarget(Eye, {1.1, 1., 0.}, 1.) == Target::None, "missed the cabinet");
		Require(ServiceTarget(Eye, -Right, 1.) == Target::None, "facing away");
		Require(ServiceTarget({3.12, -.56, .2}, -Left, 1.) == Target::None, "cannot reach from inside ship");
		Require(ServiceTarget({3.15, -5.64, .1}, Left, 1.) == Target::None, "outside reach");
		const Vec3d Start = wyvern::CoverTravel(0.);
		const Vec3d Crack = wyvern::CoverTravel(.12);
		const Vec3d End = wyvern::CoverTravel(1.);
		Require(length(Start) < 1.e-8 && Crack.y < -.01 && Crack.z == 0., "seal breaks before sliding");
		Require(length(End - Vec3d(0., -.024, -.743)) < 1.e-8, "deployed slide travel");
	}

	void CheckGrip(const bool Right)
	{
		using namespace wyvern::helm;
		const auto& Hand = Grip(Right);
		const double S = Right ? 1. : -1.;
		// Three reference thumb joints expressed in the anatomical
		// palm frame. Rotate the two phalanges through the whole press.
		const Vec3d A(1.5044,-S*1.95975,-1.78543);
		const Vec3d B(5.30875,-S*4.25412,-3.90854);
		const Vec3d C(7.87152,-S*4.65563,-5.35142);
		const auto Frame = [](Vec3d X,Vec3d Y,Vec3d Point)
		{
			X = planet::normalized(X);
			const Vec3d Z = planet::normalized(planet::cross(X,Y));
			return X*Point.x+planet::cross(Z,X)*Point.y+Z*Point.z;
		};
		const auto Rotate = [](Vec3d V,Vec3d Axis,double Degrees)
		{
			Axis = planet::normalized(Axis);
			const double T = Degrees*.0174532925199433;
			return V*std::cos(T)+planet::cross(Axis,V)*std::sin(T)+Axis*(dot(Axis,V)*(1.-std::cos(T)));
		};
		for (int I=0; I<=100; ++I)
		{
			const float Travel = static_cast<float>(I)*.01f;
			const auto Curl = [&Hand,S,Travel,&Rotate](const Vec3d V)
			{
				return Rotate(V,{S,0.,0.},ThumbCurl(Hand,0,Travel));
			};
			const Vec3d Mid = A+Curl(B-A);
			const Vec3d Distal = Mid+Rotate(Curl(C-B),{S*.62147,.78343,0.},ThumbCurl(Hand,1,Travel));
			const Vec3d Patch = Distal+Frame(Distal-Mid,{1.,0.,0.},ThumbPatchCm(Right));
			const Vec3d Skin = Hand.WristCm+Frame(Hand.Along,Hand.Across,Patch);
			const Vec3d Key = Hand.KeyCm-Vec3d(0.,0.,Hand.StrokeCm*Travel);
			Require(length(Skin-Key)<.21,"thumb pad remains on moving button");
		}
		for (const int Fps : {15,20,30,60,120})
		{
			double P=0.;
			for (int I=0; I<Fps; ++I)
			{
				const double Prior=P;
				P=KeyPress(P,1.,1./Fps);
				Require(P>=Prior && P<=1.,"button compression");
			}
			Require(P==1. && KeyPress(P,0.,.5)<.001,"button release");
		}
	}

	void CheckHelm()
	{
		using namespace wyvern::helm;
		CheckGrip(false);
		CheckGrip(true);
		const Vec3d Eye(40., -12., 6.);
		for (int Key = Start; Key < Count; ++Key)
		{
			const Vec3d Tip = ContactCm(Key);
			const Vec3d Ray = planet::normalized(Tip-Eye);
			double Nearest = 100.;
			Require(Pick(Display(Key), Eye, Ray, Nearest) == Key, "select physical key");
			Require(std::abs(Nearest - length(Tip-Eye)) < 1.e-8, "contact reaches key cap");
			Require(Pick(Display(Key), Eye, -Ray, Nearest) == None, "cannot click through back");
			Nearest -= .01;
			Require(Pick(Display(Key), Eye, Ray, Nearest) == None, "nearer display wins");
			Nearest = 100.;
			const Vec3d LowerScreen(0., Tip.y, -10.97);
			Require(Pick(Display(Key), Eye, planet::normalized(LowerScreen-Eye), Nearest) == None,
				"physical controls clear the lower screen bezel");
			const Vec3d UpperScreen(0., Tip.y, 10.97);
			Require(Pick(Display(Key), Eye, planet::normalized(UpperScreen-Eye), Nearest) == None,
				"windscreen controls clear the upper screen bezel");
		}
		Require(Display(Tint)==0 && Display(Demist)==1 && Rotary(Tint) && !Rotary(Demist),
			"port dial and starboard heating key use the corresponding glove");
		// build_wyvern_shade.py, two 27 mm carriers below the sill.
		Require(length(ContactCm(Tint)-Vec3d(4.9,24.3,6.7))<1.e-7 &&
			length(ContactCm(Demist)-Vec3d(4.3,-24.3,6.7))<1.e-7,"contact includes carrier depth");
		for (const int Key : {Tint,Demist})
		{
			const double Sign=Key==Tint ? 1. : -1.;
			for (int Row=-11; Row<=11; ++Row)
			{
				const Vec3d Outer(0.,Sign*17.,Row);
				double Range=100.;
				Require(Pick(Display(Key),Eye,planet::normalized(Outer-Eye),Range)==None,
					"window controls clear outer edge of glass");
			}
		}
		Require(PressCm(.31) == 0. && PressCm(0.) == 0., "key returns to rest");
		Require(PressCm(.09) == .42 && PressCm(.15) < PressCm(.13), "switch travels under finger");
		for (int Hz : {15,24,30,47,60,90,120,240})
		{
			double Time=TouchStroke::Duration;
			int Pulses=0;
			while (Time>0.)
			{
				const double Next=std::max(0.,Time-1./Hz);
				if (TouchStroke::Closes(Time,Next))
				{
					Require(TouchStroke::Duration-Next>=.25 && Next>.06,"glass contact while fully extended");
					++Pulses;
				}
				Time=Next;
			}
			Require(Pulses==1,"one detent per glass tap");
		}
		Require(TouchStroke::Closes(TouchStroke::Duration,0.),"tap survives a long frame");
		for (const bool Right : {false,true})
		{
			const double Reach = length(ContactFromWristCm(Right));
			Require(Reach>17.54 && Reach<17.93,"index reach matches evaluated glove");
		}
	}

	void CheckWind()
	{
		const Vec3d Gust(-9., 17., 1.3);
		Run Hover;
		Hover.Env.WindMps = Gust;
		Hover.Env.Density = 1.;
		Hover.Env.Gravity = 9.81;
		Hover.Env.Gear = true;
		Hover.Env.Turbulence = .6;
		Hover.Fly(600);
		Require(length(Hover.Travel) < 1.e-7 && Hover.Pilot.Turbulence == .6, "assisted station keeping in a gale");
		Hover.Input.Decoupled = true;
		Hover.Env.Gravity = 0.;
		Hover.Fly(180);
		Require(Hover.Travel.y > .55, "gust physically drives a free ship");

		Run Vertical;
		Vertical.Env.WindMps = Gust;
		Vertical.Env.Density = 1.;
		Vertical.Env.Gravity = 9.81;
		Vertical.Env.Gear = true;
		Vertical.Env.GroundGapM = 14.;
		Vertical.Input.Stick.z = -1.;
		Vertical.Fly(120);
		Require(std::abs(Vertical.Travel.x) + std::abs(Vertical.Travel.y) < 1.e-7, "no crosswind walk on final approach");
		Run Deck;
		Deck.Env.Landed = true;
		Deck.Env.WindMps = Gust;
		Deck.Env.Density = 1.;
		Deck.Fly(150);
		Require(length(Deck.V) == 0. && length(Deck.Pilot.WindMps) == 0., "wind cannot slide landed gear");
		Run Orbit;
		Orbit.Env.WindMps = Gust;
		Orbit.Input.Decoupled = true;
		Orbit.Fly(120);
		Require(length(Orbit.Travel) == 0. && length(Orbit.Pilot.WindMps) == 0., "no wind in vacuum");

		Run Still;
		Still.Input.Decoupled = true;
		Still.Env.Density = .92;
		Still.V = {155., 0., 0.};
		Run Moving = Still;
		Moving.Env.WindMps = Gust;
		Moving.V = Moving.V + Gust;
		Still.Fly(150);
		Moving.Fly(150);
		Require(length(Moving.ToWorld(Moving.V)-Still.ToWorld(Still.V)-Gust) < 1.e-6,
			"relative airflow preserved in a moving air mass");
		Require(length(Moving.Travel-Still.Travel-Gust*2.5) < 1.e-6, "world displacement includes wind drift");
	}

	void CheckAirAndDrift()
	{
		Require(RelativeDensity(0., 0., 30000.) == 0., "airless moon");
		Require(RelativeDensity(1., -30., 30000.) == 1., "below datum density is bounded");
		Require(RelativeDensity(1., 29999., 30000.) < 1.e-8 &&
			RelativeDensity(1., 30000., 30000.) == 0., "continuous high-altitude exit");
		Require(RelativeDensity(1., 1000., 30000.) > RelativeDensity(1., 7000., 30000.), "altitude pressure gradient");
		Run Free;
		Free.Input.Decoupled = true;
		Free.Input.Rates = {0.8, -0.8, 0.47};
		Free.V = {90., 40., -30.};
		const Vec3d Drift = Free.V;
		Free.Fly(600);
		Require(length(Free.ToWorld(Free.V) - Drift) < 1.e-7, "turning does not steer a coasting ship in vacuum");
		Require(length(Free.Travel - Drift * 10.) < 1.e-6, "drift displacement");

		Run Air;
		Air.Env.Density = 1.;
		Air.Input.Decoupled = true;
		Air.V = {100., 0., 0.};
		Air.Fly(60);
		Require(Air.Travel.z > 1. && length(Air.V) < 100., "a nose-first glide gets lift and pays drag");
		Run Drag;
		Drag.Env.Density = 1.;
		Drag.Input.Decoupled = true;
		Drag.V = {0., 100., 0.};
		Drag.Fly(60);
		Require(length(Drag.V) < length(Air.V) && std::abs(Drag.V.z) < 1.e-9, "crossflow is draggier and cannot create lift");
		Run Fast;
		Fast.Input.Decoupled = true;
		Fast.Env.Density = 1.;
		Fast.V = {0., 15000., 0.};
		Fast.Frame(0.05);
		Require(Fast.V.y > 0. && Fast.V.y < 10000., "fast entry dissipates energy without velocity reversal");

		Run Hover;
		Hover.Env.Gravity = 9.81;
		Hover.Env.Density = 1.;
		Hover.Input.Rates = {0.6, -0.5, 0.2};
		Hover.Fly(180);
		Require(length(Hover.V) < 1.e-9 && Hover.Load > 0., "assisted hover in arbitrary orientations");
		Hover.Input.Decoupled = true;
		Hover.Env.Density = 0.;
		Hover.Fly(120);
		Require(length(Hover.ToWorld(Hover.V) - Vec3d(0., 0., -19.62)) < 1.e-7, "local down and inverse orientation in free drift");
	}

	void CheckCoordinatedYaw()
	{
		// At this speed, steering around the banked roof for 1.5 s used
		// to leave an 18 degree dive even with the pitch stick untouched.
		// Measure both the attitude and the actual path after release.
		for (const double Speed : {110.,173.25,277.2,504.})
		for (const double Wind : {-18.,0.,18.})
		for (const double Side : {-1.,1.})
		{
			double Reference=0.;
			for (int Fps : {20,24,30,32,60,120,144})
			{
				Run A;
				A.Env.LimitMps=315.;
				A.Env.Gravity=9.81;
				A.Env.Agility=1.05;
				A.Env.Density=.89;
				A.Env.WindMps={0.,Wind,0.};
				A.Pilot.HoldMps=A.V.x=Speed;
				A.Input.Rates.z=Side*.85;
				A.Fly(Fps*3/2,Fps);
				const Vec3d Turn=A.ToWorld({1.,0.,0.});
				Require(A.Pilot.AutoBank && Side*A.Up.y<-.45 && Side*Turn.y>.42,
					"assisted turn rolls with either mouse direction");
				Require(std::abs(Turn.z)<.0003 && std::abs(A.Travel.z)<.02 && Side*A.Travel.y>7.,
					"turn preserves level nose and trajectory in crosswinds");
				A.Input.Rates.z=0.;
				A.Fly(Fps*4,Fps);
				const Vec3d Nose=A.ToWorld({1.,0.,0.});
				const double Course=Side*std::atan2(Nose.y,Nose.x);
				if (Fps==20) { Reference=Course; }
				Require(std::abs(Course-Reference)<.001 && Course>.46 && Course<1.13,
					"heading after release agrees at 20 to 144 Hz");
				Require(std::abs(A.Up.y)<.001 && std::abs(Nose.z)<.0003 &&
					std::abs(A.Travel.z)<.15 && std::abs(A.ToWorld(A.V).z)<.06,
					"bank release leaves no dive, climb or residual roll");
			}
		}
		for (int Fps : {20,60,144})
		for (double Side : {-1.,1.})
		{
			Run Base;
			Base.Env.Density=.89;
			Base.Env.Gravity=9.81;
			Base.Pilot.HoldMps=Base.V.x=166.;
			Base.Input.Rates.z=Side*.85;
			for (double Pitch : {-planet::kPi*.5,-1.48,-1.41,1.41,1.48,planet::kPi*.5})
			{
				Run Pole=Base;
				Pole.Up={std::sin(Pitch),0.,std::cos(Pitch)};
				Pole.Fly(Fps,Fps);
				Require(!Pole.Pilot.AutoBank && std::abs(Pole.Rate.x)<.001 &&
					std::abs(Pole.Up.x)<.99 && length(Pole.Rate)<1.65 && length(Pole.V)<260.,
					"near-vertical steering stays on hull axes without a roll snap");
			}
			Run Inverted=Base;
			Inverted.Up={0.,0.,-1.};
			Inverted.Right={0.,-1.,0.};
			Inverted.Fly(Fps,Fps);
			Require(!Inverted.Pilot.AutoBank && Inverted.Up.z<-.9999 &&
				Side*Inverted.ToWorld({1.,0.,0.}).y<-.24 && std::abs(Inverted.Rate.x)<.001,
				"inverted yaw respects hull axes without recovery assist");
			Run Climb=Base;
			Climb.Up={std::sin(.43),0.,std::cos(.43)};
			Climb.Fly(Fps,Fps);
			Require(Climb.Pilot.AutoBank && std::abs(Climb.Up.x-std::sin(.43))<.002,
				"coordinated steering preserves an established climb");
			Run Pull=Base;
			Pull.Input.Rates.y=-.42;
			Pull.Fly(Fps,Fps);
			Require(Pull.Up.x>.24 && Pull.Travel.z>7., "pilot can pull through a coordinated turn");
			Run Override=Base;
			Override.Fly(Fps,Fps);
			Override.Input.Rates.x=-Side*.6;
			Override.Fly(Fps/2,Fps);
			Require(!Override.Pilot.AutoBank && Side*Override.Rate.x<-.49 && Side*Override.Up.y<-.64,
				"manual roll takes the bank away from the assist");
			for (int Exclude=0; Exclude<3; ++Exclude)
			{
				Run Manual=Base;
				if (Exclude==0) { Manual.Input.Decoupled=true; }
				if (Exclude==1) { Manual.Env.Density=0.; }
				if (Exclude==2) { Manual.Input.Brake=true; }
				Manual.Fly(Fps/2,Fps);
				Require(!Manual.Pilot.AutoBank && std::abs(Manual.Rate.x)<.001,
					"free, vacuum or braking steering does not auto-bank");
			}
		}
	}

	void CheckSideJets()
	{
		for (int Hz : {20,30,60,120,144})
		for (double Side : {-1.,1.})
		{
			const int Tap=static_cast<int>(std::round(.2*Hz));
			Run Orbit;
			Orbit.Env.LimitMps=4200.;
			Orbit.Input.Stick.y=Side;
			Run Fine=Orbit, Burst=Orbit, Drift=Orbit;
			Fine.Pilot.Governor=.1;
			Burst.Input.Boost=true;
			Drift.Input.Decoupled=true;
			Orbit.Fly(Tap,Hz);
			Fine.Fly(Tap,Hz);
			Burst.Fly(Tap,Hz);
			Drift.Fly(Tap,Hz);
			Require(Side*Orbit.V.y>10. && Side*Orbit.V.y<12., "orbital tap is local at rest");
			Require(Side*Fine.V.y>2. && Side*Fine.V.y<4., "wheel trims orbital side jets");
			Require(Side*Burst.V.y>140. && Burst.Pilot.AxialLoad==0., "deliberate lateral boost opens auxiliary jets");
			Orbit.Input={};
			Orbit.Fly(Hz*3,Hz);
			Require(Side*Orbit.Travel.y<9.2 && Side*Orbit.Travel.y>8.1 && length(Orbit.V)<.2,
				"assisted orbital tap settles near the intended point");
			const auto Coasting=Drift.ToWorld(Drift.V);
			Drift.Input.Stick={};
			Drift.Input.Rates={.53,.19,-.31};
			Drift.Fly(Hz*4,Hz);
			Require(length(Coasting)>8. && length(Coasting)<13. && length(Drift.ToWorld(Drift.V)-Coasting)<1.e-7,
				"decoupled orbital tap carries full momentum through a roll");

			Run Vacuum;
			Vacuum.Env.LimitMps=315.;
			Vacuum.Pilot.HoldMps=Vacuum.V.x=277.2;
			Vacuum.Input.Stick.y=Side;
			Run Air=Vacuum;
			Air.Env.Gravity=9.81;
			Air.Env.Density=.89;
			Run Diagonal=Air;
			Diagonal.Input.Stick.x=1.;
			Vacuum.Fly(Hz,Hz);
			Air.Fly(Hz,Hz);
			Diagonal.Fly(Hz,Hz);
			Require(Side*Vacuum.V.y>117. && Side*Vacuum.V.y<119. && Side*Air.V.y>55. && Side*Air.V.y<58.,
				"full lateral input carries less slip under wing load");
			Require(Air.Pilot.HoldMps==277.2 && Air.V.x>271. && Air.Pilot.Wing>.99 && std::abs(Air.Travel.z)<.005,
				"speed hold remains set and level in a slip");
			Require(Diagonal.V.x>290. && Side*Diagonal.V.y>52. && Side*Diagonal.V.y<62.,
				"diagonal thrust uses spare power forward");
			Air.Input.Stick.y=-Side;
			Air.Fly(Hz/2,Hz);
			Require(Side*Air.V.y<0., "prompt counter-strafe");
			if (Hz==60 && Side>0.)
			{
				std::printf("Strafe  200ms orbital tap %.2fm, 1s lateral %.2fm/s air, %.2fm/s vacuum\n",
					Orbit.Travel.y,Diagonal.V.y,Vacuum.V.y);
			}
		}
	}


	void CheckDirectMouse()
	{
		for (double Density : {0.,.89})
		for (double Axis : {-1.,1.})
		for (bool Pitch : {false,true})
		for (double Counts : {5.,15.,22.,93.,210.})
		{
			double Baseline=0.;
			for (int Hz : {20,30,60,90,120,144})
			{
				Run Probe;
				Probe.Env.LimitMps=315.;
				Probe.Env.Gravity=Density>0. ? 9.81 : 0.;
				Probe.Env.Density=Density;
				Probe.Pilot.HoldMps=Probe.V.x=277.2;
				Probe.Frame(1./120.);
				MouseStick Pointer;
				const double Dt=1./Hz;
				const auto Send=[&](Run& Craft, MouseStick& Device, double Input)
				{
					double Yaw=Pitch ? 0. : Input;
					double Up=Pitch ? Input : 0.;
					Device.Step(Yaw,Up,Dt,Craft.Env.RateLimit.z,Craft.Env.RateLimit.y,true,false,false,false,
						Craft.Pilot.YawLimit(Craft.Env),Craft.Pilot.PitchLimit(Craft.Env));
					Craft.Input.Rates={0.,-Up/Dt,Yaw/Dt};
					Craft.Frame(Dt);
					return Pitch ? Up : Yaw;
				};
				const double Swing=Axis*Counts*.0016;
				Require(Axis*Send(Probe,Pointer,Swing)>0., "first mouse sample moves the ship");
				Run Back=Probe;
				MouseStick Reverse=Pointer;
				Require(Axis*Send(Back,Reverse,-Swing)<0., "opposite sample reverses on the same tick");
				bool Drained=true;
				for (int i=1; i<2*Hz; ++i)
				{
					const double Pulse=Send(Probe,Pointer,0.);
					Send(Back,Reverse,0.);
					if (i*Dt>=.084) { Drained &= Pulse==0.; }
				}
				Require(Drained, "no input stored beyond the pulse window");
				const auto Nose=Probe.ToWorld({1.,0.,0.});
				const double Angle=Axis*std::atan2(Pitch ? Nose.z : Nose.y,Nose.x);
				const auto Level=Back.ToWorld({1.,0.,0.});
				if (Hz==20) { Baseline=Angle; }
				Require(Angle>.007 && std::abs(Angle-Baseline)<.0003, "single-frame aim agrees at 20 to 144 Hz");
				Require(std::abs(Pitch ? Level.z : Level.y)<.001, "equal opposite flicks cancel");
				if (!Pitch && Density>0. && Axis>0. && Counts==22.)
				{
					std::printf("Direct mouse  %dHz  %.3f deg\n",Hz,Angle*180./planet::kPi);
				}
			}
		}
		for (int Hz : {20,30,60,144})
		{
			Run Turn;
			Turn.Env.Density=.89;
			Turn.Env.Gravity=9.81;
			Turn.Pilot.HoldMps=Turn.V.x=192.;
			MouseStick Mouse;
			const auto Move=[&](double Counts,bool Enable,bool Brake,bool Thumb)
			{
				double Raw=Counts*.0016, Up=0.;
				Mouse.Step(Raw,Up,1./Hz,.85,1.15,Enable,Thumb,false,Brake,Turn.Pilot.YawLimit(Turn.Env),Turn.Pilot.PitchLimit(Turn.Env));
				Turn.Input.Rates.z=Raw*Hz;
				Turn.Frame(1./Hz);
				return Raw;
			};
			for (int i=0; i<2*Hz; ++i) { Move(.85/(.0016*Hz),true,false,false); }
			Require(Turn.Pilot.AutoBank && Turn.Up.y<-.60 && Move(0.,true,false,false)==0.,
				"sustained direct drag banks fully and releases immediately");
			for (int Reset=0; Reset<4; ++Reset)
			{
				Mouse.Centre();
				Move(150.,true,false,false);
				if (Reset==3) { Mouse.Centre(); }
				else { Move(0.,Reset!=0,Reset==1,Reset==2); }
				Require(Move(0.,true,false,false)==0., "no pulse after look, brake, stick or control handover");
			}
		}
	}


	void CheckPointer()
	{
		MouseStick Stick;
		double Yaw = .18, Pitch = -.12;
		const auto Send = [&](double X, double Y, bool Thumb, bool Toggle, bool Brake, bool Free = true)
		{
			Yaw = X;
			Pitch = Y;
			Stick.Step(Yaw,Pitch,1./60.,.8,1.2,Free,Thumb,Toggle,Brake);
		};
		Send(.18,-.12,false,false,false);
		Require(Yaw==.18 && Pitch==-.12 && !Stick.Active, "direct steering leaves existing mouse calibration alone");
		for (int i=0; i<10; ++i)
		{
			Send(.002,0.,true,false,false);
			Require(Yaw==0. && Pitch==0., "quiet zone suppresses tiny movement");
		}
		Send(.009,.004,true,false,false);
		Require(Yaw>0. && Yaw<.0002 && Pitch>0., "small deltas accumulate for precision input");
		Send(0.,0.,false,false,false);
		Require(Stick.X==0. && Stick.Y==0. && !Stick.Active, "release clears both axes");
		Send(80.,60.,false,true,false);
		Require(Stick.Latched && std::abs(Stick.X-.8)<1.e-7 && std::abs(Stick.Y-.6)<1.e-7,
			"common radial limit on large diagonal swipes");
		Require(std::abs(Yaw-.8*.8/60.)<1.e-7 && std::abs(Pitch-.6*1.2/60.)<1.e-7,
			"lateral and vertical rates respect ship limits");
		Send(-.8*MouseStick::TravelRad,-.6*MouseStick::TravelRad,false,false,false);
		Require(Yaw==0. && Pitch==0., "no wound-up pointer beyond the rim");
		Send(-.2,0.,false,false,false);
		Require(Yaw<0., "reverse immediately after centring");
		Send(-.1,.1,true,false,false);
		Require(!Stick.Active && Stick.Latched && Yaw==0. && Pitch==0., "thumb clutch discards motion");
		Send(0.,0.,false,false,false);
		Require(Stick.Active && Yaw==0. && Pitch==0., "clutch release starts centred");
		Send(.26,.11,false,false,false);
		Send(0.,0.,false,false,true);
		Require(Stick.X==0. && Stick.Y==0. && Stick.Latched && !Stick.Active, "brake centres the active stick");
		Send(.18,.11,false,false,false);
		Send(0.,0.,false,false,false,false);
		Send(0.,0.,false,false,false);
		Require(Yaw==0. && Pitch==0., "no latent turning after control handover");
		Send(-.26,.11,false,true,false);
		Require(!Stick.Latched && !Stick.Active && Yaw==-.26 && Pitch==.11, "return to direct mode");

		// One measured sweep then hold still for two seconds in the atmosphere.
		double Reference = 0.;
		for (int Fps : {24, 30, 60, 144})
		{
			Run Turn;
			Turn.Env.Density = 1.;
			Turn.Env.Gravity = 9.81;
			Turn.Pilot.HoldMps = Turn.V.x = 120.;
			const double Dt = 1./Fps;
			for (int i=0; i<2*Fps; ++i)
			{
				Yaw = i==0 ? .22 : 0.;
				Pitch = 0.;
				Stick.Step(Yaw,Pitch,Dt,Turn.Env.RateLimit.z,Turn.Env.RateLimit.y,true,true,false,false);
				Turn.Input.Rates = {0.,-Pitch/Dt,Yaw/Dt};
				Turn.Frame(Dt);
			}
			Require(Turn.Up.y<-.11 && Turn.Pilot.AutoBank && Turn.Travel.y>15.,
				"one swipe sustains a banked turn without repeated mouse travel");
			const double Distance = Turn.Travel.y;
			if (Fps==24) { Reference=Distance; }
			Require(std::abs(Distance-Reference)<.16, "turning distance stable across frame rates");
			Send(0.,0.,false,false,false);
			Turn.Input.Rates = {};
			Turn.Fly(3*Fps,Fps);
			Require(std::abs(Turn.Up.y)<.005 && std::abs(Turn.Rate.z)<.005, "release returns to steady flight");
		}
	}

	void CheckFinish()
	{
		using namespace spaceflight::finish;
		for (int Fps : {24,60,144})
		{
			Surface Paint;
			Exposure Air;
			const auto FlyFor = [&](int Seconds)
			{
				for (int I=0; I<Seconds*Fps; ++I) { Paint.Tick(1./Fps,Air); }
			};
			Air.Air.Column=1.;
			Air.Downwash=.94;
			Air.Ground=lift::Medium::Pad;
			FlyFor(6);
			Require(Paint.Dust==0. && Paint.Snow==0. && Paint.Water==0., "a clean berth does not throw sand onto a wing");
			Air.Ground=lift::Medium::Sand;
			FlyFor(2);
			Require(Paint.Dust>.67 && Paint.Dust<.699, "dust buildup reflects the surface and time in ground effect");
			Air.Downwash=0.;
			Air.Air.Shower=.95;
			Air.Air.Covered=true;
			FlyFor(3);
			Require(Paint.Water==0. && Paint.Dust>.67, "a hangar protects the paint from a passing shower");
			Air.Air.Covered=false;
			FlyFor(5);
			Require(Paint.Water>.91 && Paint.Dust<.05, "rain washes loose dust away");
			Air.Air.Solid=1.;
			FlyFor(8);
			Require(Paint.Snow>.84 && Paint.Water<.06, "snow accumulates on exposed upper surfaces");
			Air.Air.Shower=0.;
			Air.Air.Wind={-195.,1.,4.};
			FlyFor(5);
			Require(Paint.Snow<.01 && Paint.Water<.001, "an air stream clears the leading edge");
			Air.Air.Column=0.;
			Air.Ground=lift::Medium::Spray;
			Air.Downwash=.74;
			FlyFor(2);
			Require(Paint.Water>.29, "surface spray wets the ship directly");
			Air.Downwash=0.;
			Air.Heat=.86;
			FlyFor(4);
			Require(Paint.Water<.001 && Paint.Heat>.58, "entry heating dries the skin and leaves heat tint");
			Air.Heat=0.;
			FlyFor(5);
			Require(Paint.Heat>.52 && Paint.Heat<.62, "heat tint fades slowly after the crossing");
			Air.Air.Column=1.;
			Air.Air.Shower=.8;
			Air.Air.Vertical.z=-1.;
			FlyFor(9);
			Require(Paint.Snow<.001, "snow does not accumulate on an inverted wing");
		}
	}

	void CheckHover()
	{
		Run Template;
		Template.Env.Gear = true;
		Template.Env.GroundGapM = 22.;
		Template.Input.GearLocked = true;
		Template.Input.Brake = true;
		Template.Env.Density = .94;
		Template.Env.Gravity = 9.81;
		Template.Env.WindMps = {2.3,-13.,0.};
		Template.Env.LimitMps = 30.;

		for (int I = 0; I < 7; ++I)
		{
			Run Off = Template;
			switch (I)
			{
			case 0: Off.Env.Gear=false; break;
			case 1: Off.Env.EnginePower=0.; break;
			case 2: Off.Env.GroundGapM=174.; break;
			case 3: Off.Env.Landed=true; break;
			case 4: Off.Input.Decoupled=true; break;
			case 5: Off.Input.GearLocked=false; break;
			case 6: Off.Up={0.,.8,.6}; break;
			}
			Off.Fly(8);
			Require(!Off.Pilot.Precision && Off.Pilot.HoverLimitMps==0., "fine hover cannot override a disallowed flight state");
		}
		Run Braking=Template;
		Braking.V={67.,2.,-1.};
		Braking.Input.Stick={1.,0.,-1.};
		Braking.Fly(180);
		Require(!Braking.Pilot.Precision && length(Braking.V)<.01, "a fast approach brakes to rest even if thrust is still held");
		Braking.Input.Stick={};
		Braking.Fly(4);
		Require(Braking.Pilot.Precision, "neutral arms fine steering after a fast stop");
		Braking.Input.Brake=false;
		Braking.Fly(4);
		Require(!Braking.Pilot.Precision && !Braking.Pilot.Braking, "release returns ordinary controls");

		// A low sideways nudge reaches rising ground sooner than level
		// ground. Steering under the same demand bends the footprint.
		State Guidance;
		Guidance.Precision = true;
		Guidance.HoverCommandMps = {1.26,0.,-.53};
		const Vec3d RunIn(1.22,.0,-.52);
		const auto Flat = PredictHover(Guidance,RunIn,1.44);
		const auto Slope = PredictHover(Guidance,RunIn,1.44,{.093,.014,0.});
		const auto Bend = PredictHover(Guidance,RunIn,1.44,{},.27);
		Require(Slope.Touchdown && Flat.Touchdown && Slope.Seconds+.28<Flat.Seconds,
			"the approach projection follows the grade of the measured plane");
		Require(Bend.Touchdown && Bend.OffsetM.y>.66 && Bend.OffsetM.x<Flat.OffsetM.x,
			"steering during a fine approach bends the predicted path");

		for (int Fps : {24,30,60,144})
		{
			Run Lateral = Template;
			Lateral.Input.Stick={1.,1.,0.};
			Lateral.Fly(Fps,Fps);
			const Vec3d Goal = Lateral.Pilot.HoverCommandMps;
			Require(Lateral.Pilot.Precision && std::abs(length(Goal)-5.2)<.001, "planar hover speed is bounded even on diagonals");
			Require(length(Lateral.V-Goal)<.06 && std::abs(Lateral.Travel.z)<.01,
				"hold the requested drift and altitude across a headwind");
			const Vec3d Stop = Lateral.Travel;
			Lateral.Input.Stick={};
			Lateral.Fly(2*Fps,Fps);
			Require(length(Lateral.V)<.003 && length(Lateral.Travel-Stop)<.90,
				"release stops within one metre");

			Run Banked = Template;
			Banked.Env.GroundGapM=52.;
			Banked.Up={0.,-.48,std::sqrt(1.-.48*.48)};
			Banked.Right={0.,Banked.Up.z,.48};
			Banked.Input.Stick={0.,.5,0.};
			Banked.Fly(3*Fps,Fps);
			Require(std::abs(Banked.Up.y)<.004 && std::abs(Banked.Travel.z)<.04 && Banked.Travel.y>6.,
				"fine translation follows the horizon as a manual bank eases back");

			Run Approach = Template;
			Approach.Input.Stick={.32,-.075,-1.};
			Approach.Env.GroundGapM=5.;
			HoverProjection Forecast;
			Vec3d PredictedAt;
			double Remaining = 0.;
			for (int FrameCount=0;FrameCount<Fps*16 && Approach.Env.GroundGapM>0.;++FrameCount)
			{
				Approach.Frame(1./Fps);
				Approach.Env.GroundGapM=5.+Approach.Travel.z;
				if (Forecast.Touchdown) { Remaining -= 1./Fps; }
				else
				{
					Forecast=PredictHover(Approach.Pilot,Approach.V,Approach.Env.GroundGapM);
					if (Forecast.Touchdown)
					{
						PredictedAt=Approach.Travel+Forecast.OffsetM;
						Remaining=Forecast.Seconds;
					}
				}
			}
			const double Error=length(Approach.Travel-PredictedAt);
			std::printf("Hover @%d Hz, touchdown %.3f m/s, projection missed %.3f m and %.3f s\n",Fps,-Approach.V.z,Error,Remaining);
			Require(Approach.Env.GroundGapM<=0. && Approach.V.z<-.45 && Approach.V.z>-.60,
				"down command automatically tapers before contact");
			Require(Forecast.Touchdown && Error<.13 && std::abs(Remaining)<.13, "predicted touchdown follows the controller");
		}
	}

	void CheckBrakingFeel()
	{
		// The brake should carry weight without turning frame rate or thin
		// air into a different ship: a fast, drifting approach stops in a
		// bounded distance, never reverses through rest, and dense air
		// helps only modestly beside the drives themselves.
		double VacuumDistance = 0.;
		for (const double Density : {0., .25, 1.})
		{
			double FirstDistance = 0.;
			double FirstSeconds = 0.;
			for (const int Fps : {24, 30, 60, 144})
			{
				Run Stop;
				Stop.Env.Density = Density;
				Stop.Env.LimitMps = 300.;
				Stop.V = {120., 18., -6.};
				Stop.Input.Brake = true;
				double Seconds = 0.;
				double SlowestForward = Stop.V.x;
				while (length(Stop.V) > .1 && Seconds < 10.)
				{
					Stop.Frame(1. / Fps);
					Seconds += 1. / Fps;
					SlowestForward = std::min(SlowestForward, Stop.V.x);
				}
				const double Distance = length(Stop.Travel);
				std::printf("Brake density %.2f @%d Hz: %.2f s, %.2f m\n", Density, Fps, Seconds, Distance);
				Require(length(Stop.V) <= .1 && Seconds > 1.4 && Seconds < 2.1,
					"braking from a fast approach takes a bounded, weighty stop");
				Require(Distance > 28. && Distance < 37. && SlowestForward >= 0.,
					"braking distance is bounded and never reverses through rest");
				if (FirstDistance == 0.)
				{
					FirstDistance = Distance;
					FirstSeconds = Seconds;
				}
				Require(std::abs(Distance / FirstDistance - 1.) < .01
					&& std::abs(Seconds - FirstSeconds) < .06,
					"braking feel does not change with frame rate");
				if (Density == 0. && Fps == 60) { VacuumDistance = Distance; }
				if (Density == 1. && Fps == 60)
				{
					Require(Distance < VacuumDistance && Distance > VacuumDistance * .9,
						"dense air shortens braking only modestly");
				}
			}
		}
	}

	void CheckSteering()
	{
		Run Turn;
		Turn.V = {110., 0., 0.};
		Turn.Env.LimitMps = 200.;
		Turn.Env.Gravity = 9.81;
		Turn.Input.Stick.x = 0.55;
		Turn.Input.Rates.x = -0.85;
		Run Vacuum = Turn;
		Turn.Env.Density = 1.;
		for (Run* Flight : {&Turn, &Vacuum})
		{
			Flight->Fly(60);
			Flight->Input.Rates.x = 0.;
			Flight->Fly(120);
		}
		std::printf("Three-second bank: air lateral %.2fm, vacuum %.2fm, altitude %.2fm\n",
			Turn.Travel.y, Vacuum.Travel.y, Turn.Travel.z);
		Require(Turn.Travel.y > 35. && std::abs(Vacuum.Travel.y) < 0.001, "a manual bank carves a turn only in atmosphere");
		Require(std::abs(Turn.Travel.z) < 10., "bank assist does not require constant pitch correction");
		Require(!Turn.Pilot.AutoBank && Turn.Up.y < -0.55, "releasing roll holds a manual bank");

		Run Mouse;
		Mouse.V.x = Mouse.Pilot.HoldMps = 130.;
		Mouse.Env.Density = 1.;
		Mouse.Env.Gravity = 9.81;
		Mouse.Input.Rates.z = 0.60;
		Mouse.Fly(60);
		Require(Mouse.Up.y < -0.20 && Mouse.Travel.y > 5., "assisted mouse steering leans into a turn");
		Mouse.Input.Rates.z = 0.;
		Mouse.Fly(180);
		Require(std::abs(Mouse.Up.y) < 0.005, "mouse-induced bank washes out");

		Run Band;
		Band.V.x = 160.;
		Run Fast = Band;
		Fast.V.x = 630.;
		Band.Input.Rates.y = Fast.Input.Rates.y = -2.;
		Band.Input.Decoupled = Fast.Input.Decoupled = true;
		Band.Fly(30);
		Fast.Fly(30);
		Require(std::abs(Band.Rate.y) > 1.45 * std::abs(Fast.Rate.y), "the manoeuvre band gives a measurable turn advantage");
	}

	void CheckEngineManagement()
	{
		Run A;
		A.Input.Stick.x = 1.;
		A.Input.Boost = true;
		A.Env.Gear = true;
		A.Fly(60);
		Require(A.Pilot.Reserve == 1. && A.Pilot.Boost == 0., "gear down inhibits boost");
		A.Env.Gear = false;
		A.Fly(180);
		Require(A.V.x > A.Env.LimitMps * 2. && A.Pilot.Reserve < 0.45, "boost spends energy and overtakes normal speed");
		A.Fly(300);
		Require(A.Pilot.Exhausted && A.Pilot.Boost < 0.001, "holding shift cannot pulse an empty reserve");
		A.Input.Boost = false;
		A.Fly(60);
		Require(!A.Pilot.Exhausted && A.Pilot.Reserve > 0.3, "release after recharge rearms");

		Run More, Less;
		More.Pilot.Reserve = Less.Pilot.Reserve = 0.;
		More.Env.EnginePips = 4.;
		Less.Env.EnginePips = 0.;
		More.Fly(180);
		Less.Fly(180);
		Require(More.Pilot.Reserve > Less.Pilot.Reserve + 0.2, "power allocation changes boost recovery");

		Run Limit;
		Limit.Pilot.SetSpeed(-5, false, 0., Limit.Env.LimitMps);
		Limit.Input.Stick.x = 1.;
		Limit.Fly(420);
		Require(std::abs(Limit.V.x - 150.) < 0.1, "wheel governor");
		Limit.Pilot.SetSpeed(0, true, Limit.V.x, Limit.Env.LimitMps);
		Limit.Input.Stick = {};
		Limit.Env.LimitMps = 3000.;
		Limit.Fly(180);
		Require(std::abs(Limit.V.x - 150.) < 0.1, "speed hold captures m/s, not percentage");
		Limit.Input.Brake = true;
		Limit.Fly(120);
		Require(length(Limit.V) < 0.1 && Limit.Pilot.HoldMps == 0., "brake overrides hold without relaunch");
		Limit.Input.Decoupled = true;
		Limit.V = {100., 100., 100.};
		Limit.Fly(120);
		Require(length(Limit.V) < 0.1, "brake arrests six-axis drift");
	}

	void Landing(const int Fps, const double Altitude, const double StartSink, const double Density, const double Gravity)
	{
		Run A;
		A.Env.Gravity = Gravity;
		A.Travel.z = Altitude;
		A.V.z = -StartSink;
		A.Input.Stick.z = -1.;
		double Gear = 0.;
		bool Lower = false;
		double ExtendAt = -1.;
		for (int i = 0; i < 120 * Fps && A.Travel.z > 0.; ++i)
		{
			const double Gap = A.Travel.z;
			A.Env.Density = RelativeDensity(Density, Gap, 30000.);
			A.Env.LimitMps = planet::clampd(25. + (Gap + 1.45) * 0.35, 25., 4000.);
			A.Env.GroundGapM = Gap;
			if (!Lower && LandingApproach(Gap, -A.V.z, 0., 6.))
			{
				Lower = true;
				ExtendAt = Gap;
			}
			if (Lower)
			{
				Gear = std::min(1., Gear + 1. / (6. * Fps));
				A.Env.Gear = Gear > 0.001;
				A.Env.LimitMps = std::min(250., A.Env.LimitMps);
			}
			A.Frame(1. / Fps);
		}
		std::printf("Gear from %.1fm, %.1f%% deployed, %.2f m/s touchdown from %.1fm @%d Hz\n",
			ExtendAt, Gear * 100., -A.V.z, Altitude, Fps);
		Require(Gear >= 0.999, "automatic gear deployment completes before contact");
		Require(A.Travel.z <= 0. && A.Pilot.Flaring && A.V.z > -1.2, "touchdown flare");
	}

	void CheckLanding()
	{
		Require(!LandingApproach(25., 23., 100., 6.), "keep gear up on low fast passes");
		const LandingPlane Plane = FitWyvernFeet(50., 50.745, 49.9375, 49.6225);
		Require(std::abs(Plane.HeightM - 50.) < 1.e-8 && std::abs(Plane.ForwardGrade - .10) < 1.e-8
			&& std::abs(Plane.RightGrade + .05) < 1.e-8, "all three feet touch a sloped landing");
		const LandingPlane Steep = FitWyvernFeet(50., 48., 55., 51.);
		Require(Steep.ForwardGrade == -.14 && Steep.RightGrade == -.14
			&& Steep.HeightM - Steep.ForwardGrade * 2.2 - Steep.RightGrade * 3.15 >= 55. - 1.e-8,
			"limit grade without burying the uphill leg");
		Landing(30, 100., 0., 1., 9.81);
		Landing(144, 1000., 55., 1., 9.81);
		Landing(30, 350., 75., 0., 2.);
		Landing(30, 2500., 200., 1., 9.81);
		Suspension Slow, Hard, Coarse;
		Slow.Contact(1.);
		Hard.Contact(50.);
		Coarse.Contact(50.);
		double Delta = 0.;
		for (int i = 0; i < 12; ++i)
		{
			Delta += Slow.Settle(1. / 120.);
			Hard.Settle(1. / 120.);
		}
		Coarse.Settle(0.1);
		Require(std::abs(Hard.StrokeM - Coarse.StrokeM) < 1.e-8, "strut stroke independent of frame rate");
		Require(Hard.StrokeM < .135 && Slow.StrokeM > .04 && Slow.StrokeM < Hard.StrokeM, "progressive impact absorption");
		double Last = Slow.StrokeM;
		bool Monotonic = true;
		for (int i = 0; i < 60; ++i)
		{
			Delta += Slow.Settle(1. / 30.);
			Monotonic &= Slow.StrokeM <= Last && Slow.StrokeM >= 0.;
			Last = Slow.StrokeM;
		}
		Require(Monotonic && Slow.StrokeM == 0. && std::abs(Delta) < 1.e-8, "settle exactly at original gear height");
	}

	// Same input profile as the Arden bank probe, over level ground. Start with
	// a known ramp position, important because ramp travel takes 7.5 seconds.
	Run BankProbe(const int Fps, const bool OpenRamp)
	{
		Run A;
		A.Env.Gravity = 9.81;
		A.Env.Agility = 1.05;
		A.Travel.z = 1.46;
		const double Dt = 1. / Fps;
		int MeasureAt = -1;
		for (int i = 0; i < 18 * Fps; ++i)
		{
			A.Env.Density = 0.95;
			A.Env.Ramp = OpenRamp && i * Dt < 7.5;
			A.Env.Gear = A.Travel.z < 60.;
			A.Env.LimitMps = A.Env.Ramp ? 25. : 1.05 * (25. + 0.35 * A.Travel.z);
			// Both observed UE traces have roughly seven seconds of streaming
			// and climb before measurement. Reduce vertical input above 160 m.
			if (MeasureAt < 0 && i * Dt >= 7. && A.Travel.z >= 160.)
			{
				MeasureAt = i;
			}
			if (MeasureAt < 0)
			{
				A.Input.Stick.z = A.Travel.z < 160. ? 1. : 0.14;
			}
			else
			{
				const double T = (i - MeasureAt) * Dt;
				if (T >= 6.5)
				{
					break;
				}
				A.Input.Stick = {0.85, 0., 0.14};
				const double RollDuration = std::max(0., std::min(T + Dt, 4.9) - std::max(T, 4.));
				A.Input.Rates.x = -0.75 * RollDuration / Dt;
			}
			A.Frame(Dt);
		}
		Require(MeasureAt > 0 && A.Pilot.Wing > 0.98, "bank probe at full wing authority");
		return A;
	}

	Run Launch(const int Fps, const double Seconds)
	{
		Run A;
		A.Env.Gravity = 9.81;
		A.Env.Landed = true;
		for (int i = 0; i < Seconds * Fps; ++i)
		{
			const double T = static_cast<double>(i) / Fps;
			A.Env.EnginePips = T > 8. ? 4. : 2.;
			A.Env.Density = RelativeDensity(1., A.Travel.z, 30000.);
			A.Env.Gear = A.Travel.z < 60.;
			A.Env.Ramp = T < 3.;
			A.Env.LimitMps = planet::clampd(25. + A.Travel.z * 0.35, 25., 4000.) * (0.7 + 0.15 * A.Env.EnginePips);
			if (A.Env.Ramp) { A.Env.LimitMps = 25.; }
			A.Input.Stick = T < 4. ? Vec3d(0., 0., 1.) : T < 7. ? Vec3d(0.5, 0., 0.5) : Vec3d(1., 0., 0.);
			A.Input.Rates.y = T >= 4. && T < 7. ? -0.16 : 0.;
			A.Input.Boost = T >= 7.;
			A.Frame(1. / Fps);
			A.Env.Landed = false;
		}
		return A;
	}
}

int main()
{
	CheckFramePacing();
	CheckHelm();
	CheckServiceAccess();
	CheckWind();
	CheckAirAndDrift();
	CheckSteering();
	CheckCoordinatedYaw();
	CheckSideJets();
	CheckDirectMouse();
	CheckPointer();
	CheckHover();
	CheckBrakingFeel();
	CheckFinish();
	CheckEngineManagement();
	CheckLanding();
	const Run Sealed = BankProbe(30, false);
	const Run SealedFast = BankProbe(144, false);
	const Run Closing = BankProbe(30, true);
	std::printf("Arden bank probe: sealed %.2fm, %.2fm/s vs closing %.2fm, %.2fm/s\n",
		Sealed.Travel.z, length(Sealed.V), Closing.Travel.z, length(Closing.V));
	Require(std::abs(length(Sealed.V) / length(SealedFast.V) - 1.) < 0.025, "30/144Hz bank exit speed");
	Require(std::abs(Sealed.Up.y - SealedFast.Up.y) < 0.001, "30/144Hz bank angle");
	Require(Sealed.Travel.z > Closing.Travel.z + 35., "open ramp limits initial ascent and retained momentum");
	const Run A = Launch(30, 32.);
	const Run B = Launch(144, 32.);
	const Run C = Launch(30, 80.);
	std::printf("Ascent: 32s @30Hz %.2fm, @144Hz %.2fm, 80s %.2fm\n", A.Travel.z, B.Travel.z, C.Travel.z);
	Require(A.Travel.z > 10000. && C.Travel.z > 75000., "existing planet-to-space input sequence");
	Require(std::abs(A.Travel.z / B.Travel.z - 1.) < 0.025, "30/144Hz ascent convergence");
	std::printf("PASS  %d handling checks\n", Checks);
}
