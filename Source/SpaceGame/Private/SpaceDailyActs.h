#pragma once

#include "SpaceDaily.h"

// The acts themselves (see SpaceDaily.h). Included once, by SpaceDaily.cpp. Written for the right hand; the left is
// given by M(), the same place on the other side, unless it does something of its own.
namespace SpaceDaily
{
	namespace Acts
	{
		inline FHand H(EFrame In, FVec At, FVec Finger, FVec Palm, double Close = .25, FVec Pole = {}) { return {In, At, Finger, Palm, Close, EPoint::Palm, Pole}; }
		/** The thing itself goes there, lying so (its X and Z axes). */
		inline FHand Thing(EFrame In, FVec At, FVec X, FVec Z, double Close = .6, FVec Pole = {}) { return {In, At, X, Z, Close, EPoint::Item, Pole}; }
		/** With the first finger held out. */
		inline FHand Pointed(FHand Hand) { Hand.Index = .04; return Hand; }
		inline FHand Rim(FVec At, FVec Finger, FVec Palm, double Close = .5) { return {EFrame::Mouth, At, Finger, Palm, Close, EPoint::Rim, {.75,-.10,-.72}}; }
		inline FHand Tip(EFrame In, FVec At, FVec Finger, FVec Palm, double Close = .6, FVec Pole = {}) { return {In, At, Finger, Palm, Close, EPoint::Tip, Pole}; }
		inline FHand M(FHand A) { return Mirror(A); }

		static const FHand Free{};
		// --- resting places on the body
		static const FHand Pocket = H(EFrame::Hip, {16.,4.,-7.}, {-.10,.34,-.93}, {-1.,0.,-.10}, .30, {.42,-.90,0.});
		static const FHand Jacket = H(EFrame::Hip, {12.5,10.5,11.}, {-.80,.30,-.52}, {-.25,-.95,0.}, .35, {.90,-.42,0.});
		static const FHand OnHip = H(EFrame::Hip, {17.5,3.,13.}, {-.40,.78,-.48}, {-.88,-.34,-.10}, .22, {1.,-.42,0.});
		static const FHand Belt = H(EFrame::Hip, {9.,13.5,8.}, {-.72,.10,-.68}, {-.10,-.99,0.}, .55, {.88,-.48,0.});
		static const FHand BackUnder = H(EFrame::Hip, {2.5,-14.5,5.}, {-.88,0.,-.45}, {0.,-1.,0.}, .30, {.75,-.62,-.1});
		static const FHand BackOver = H(EFrame::Hip, {2.5,-18.,6.}, {-.88,0.,-.45}, {0.,-1.,0.}, .40, {.75,-.66,-.1});
		static const FHand FoldOver = H(EFrame::Chest, {-14.5,19.,-22.}, {-.93,-.12,.34}, {-.10,-1.,0.}, .28, {.78,.10,-.62});
		static const FHand FoldUnder = H(EFrame::Chest, {-13.,14.5,-27.5}, {-.97,-.10,.16}, {-.05,-1.,0.}, .35, {.78,0.,-.62});
		static const FHand AtChin = H(EFrame::Mouth, {3.5,3.5,-7.}, {-.30,-.10,.95}, {-.25,-.95,0.}, .55, {.35,.35,-.88});
		static const FHand OnNeck = H(EFrame::Mouth, {6.,-15.,1.}, {-.86,-.42,.25}, {-.35,.93,0.}, .30, {.62,.74,-.10});
		static const FHand AtEar = H(EFrame::Mouth, {8.8,-8.,5.}, {-.10,-.30,.95}, {-.97,-.10,0.}, .45, {.45,.72,-.52});
		static const FHand OpenLow = H(EFrame::Chest, {15.,30.,-27.}, {-.18,.96,.14}, {-.30,-.10,.95}, .22);
		static const FHand OpenHigh = H(EFrame::Chest, {16.,31.,-16.}, {-.20,.88,.42}, {-.72,.20,.62}, .24);
		static const FHand Steeple = H(EFrame::Chest, {1.8,27.,-24.}, {-.12,.72,.68}, {-1.,0.,0.}, .18);
		// --- vessels and food
		static const FHand CupChest = Thing(EFrame::Chest, {9.,27.,-28.}, {-.80,-.60,0.}, {0.,0.,1.}, .5);
		static const FHand CupLow = Thing(EFrame::Chest, {15.,26.,-37.}, {-.86,-.50,0.}, {0.,.05,1.}, .5);
		static const FHand CupMouth = Rim({0.,.4,-.3}, {-.64,.74,.16}, {-.74,-.66,0.});
		static const FHand FlaskMouth = Rim({0.,.5,-.4}, {-.66,.70,.24}, {-.72,-.70,0.}, .6);
		static const FHand OnRest = Thing(EFrame::Rest, {0.,0.,0.}, {-.87,-.50,0.}, {0.,0.,1.}, .5);
		static const FHand RollMouth = Tip(EFrame::Mouth, {0.,.8,-.2}, {-.52,.10,.85}, {-.62,-.76,-.20}, .46, {.72,0.,-.70});
		static const FHand RollLow = H(EFrame::Chest, {8.,25.,-24.}, {-.62,.52,.58}, {-.66,-.74,0.}, .46);
		// --- a rifle: the weapon's own place, its muzzle and its top
		static const FHand GunAcross = Thing(EFrame::Chest, {12.5,17.5,-31.}, {-.80,.16,-.58}, {-.42,.54,.73}, .86);
		static const FHand GunAcrossLow = Thing(EFrame::Chest, {16.,19.,-39.}, {-.72,.34,-.60}, {-.34,.52,.78}, .86);
		static const FHand GunHung = Thing(EFrame::Chest, {8.,19.,-25.}, {-.30,.12,-.95}, {-.20,.95,.18}, .86, {.80,-.10,-.60});
		static const FHand GunAside = Thing(EFrame::Hip, {23.5,7.,-13.}, {-.05,.42,-.90}, {0.,.90,.42}, .90, {.30,-.93,-.1});
		static const FHand GunOver = Thing(EFrame::Chest, {17.1,6.3,4.5}, {0.10,-0.74,0.67}, {0.18,0.67,0.72}, .82, {0.24,-0.81,-0.54});
		static const FHand GunInArm = Thing(EFrame::Chest, {10.,17.,-31.}, {-.86,.02,.50}, {.42,.42,.80}, .82);
		/** The other hand on the weapon: along the barrel, to its right, above its grip. */
		static const FHand OnGuard = H(EFrame::Other, {17.,1.,13.5}, {.12,.97,-.16}, {.05,-.15,-1.}, .34, {-.80,-.10,-.60});
		static const FHand OnStock = H(EFrame::Other, {-9.,1.,12.}, {.22,.94,-.25}, {.10,-.25,-1.}, .34, {-.80,.05,-.60});
		static const FHand UnderArm = H(EFrame::Chest, {4.,20.,-34.}, {.93,.10,-.30}, {.10,-.94,.30}, .30, {-.70,.32,-.62});
		// --- a pad or a list in the left hand
		static const FHand PadUp = Thing(EFrame::Chest, {-3.,31.,-19.}, {-1.,0.,0.}, {0.,.78,-.62}, .20, {-.60,-.40,-.70});
		static const FHand PadLow = Thing(EFrame::Chest, {-14.,24.,-33.}, {-.94,.30,0.}, {-.14,.42,-.90}, .20, {-.60,-.55,-.70});
		static const FHand OnPad = H(EFrame::Other, {3.,1.,-10.5}, {-.10,-.72,.66}, {.10,.55,.72}, .36);
		static const FHand PadTap = Pointed(H(EFrame::Chest, {4.,28.5,-14.5}, {-.44,.76,-.48}, {-.20,-.55,-.80}, .48, {.80,-.30,-.60}));
		static const FHand BoardUp = Thing(EFrame::Chest, {-5.,29.,-21.}, {-.10,.72,.62}, {0.,-.64,.76}, .30, {-.60,-.40,-.70});
		static const FHand BoardWrite{EFrame::Chest, {6.5,27.,-17.}, {-.62,.60,-.50}, {-.42,-.30,-.86}, .60, EPoint::Palm, {.80,-.30,-.60}};
		// --- on a surface
		static const FHand Flat = H(EFrame::Work, {17.,-7.,1.6}, {-.28,.95,-.06}, {0.,-.05,-1.}, .16);
		static const FHand FlatWide = H(EFrame::Work, {27.,-3.,1.6}, {.10,.99,-.06}, {0.,-.05,-1.}, .12, {.80,-.50,-.30});
		static const FHand Forearm = H(EFrame::Work, {8.5,-3.,2.6}, {-.78,.60,-.05}, {-.12,-.05,-1.}, .30, {.88,-.35,-.40});
		static const FHand Lap = H(EFrame::Hip, {11.5,24.,10.}, {-.34,.92,-.16}, {.05,-.12,-1.}, .24, {.62,-.70,-.40});
		static const FHand LapMid = H(EFrame::Hip, {3.5,22.,11.}, {-.74,.64,-.18}, {-.20,-.35,-.92}, .35, {.72,-.60,-.40});

		static FStep S(FHand L, FHand R, FBody B, double Go, double Least, double Most, EDo Do = EDo::Still, std::uint16_t Event = 0, double Odds = 1., EWhen When = EWhen::Any, bool DoLeft = false)
		{
			return {L, R, B, Go, Least, Most, Do, DoLeft, Event, Odds, When};
		}

		// ------------------------------------------------------------------ a rifle on a quiet watch
		static const FStep GunChest[] = {
			S(OnGuard, GunAcross, {.02,.06,.45,.02,.0}, .8, 6., 14.),
			S(Free, GunAcross, {.0,.04,-.55,-.04,.38}, .8, 4., 9.),
			S(OnGuard, GunAcross, {.0,-.04,-.35,-.02,-.34}, .8, 5., 10.),
			S(M(Belt), GunAcross, {-.02,.02,.60,-.04,-.10}, .9, 5., 11.),
			S(OnStock, GunAcross, {.05,.0,.10,.16,.05}, .7, 2., 4., EDo::Still, 0, .7),
			S(M(OnNeck), GunAcross, {.0,.0,-.30,.12,.12,-.14}, .9, 1.4, 2.4, EDo::Scratch, 0, .35, EWhen::Any, true),
		};
		static const FStep GunChestLow[] = {
			S(OnGuard, GunAcrossLow, {.03,.08,-.40,.02,.10}, .8, 6., 13.),
			S(OnStock, GunAcrossLow, {-.01,.02,.55,-.05,-.36}, .8, 5., 10.),
			S(Free, GunAcrossLow, {.0,.05,.35,-.04,.30}, .8, 4., 8.),
			S(M(Pocket), GunAcrossLow, {-.02,.06,-.60,-.05,.05}, .9, 6., 12., EDo::Still, 0, .7),
		};
		static const FStep GunStacked[] = {
			S(OnStock, GunHung, {.04,.0,.30,.02,.0}, .9, 7., 15.),
			S(OnStock, GunHung, {.0,.02,-.55,-.05,.42}, .9, 5., 10.),
			S(OnStock, GunHung, {.02,-.02,.50,-.02,-.40}, .9, 5., 10.),
			S(M(Belt), GunHung, {.0,.0,-.40,-.04,.10}, .9, 5., 9., EDo::Still, 0, .6),
		};
		static const FStep GunDown[] = {
			S(Free, GunAside, {.0,.02,.50,-.02,.0}, .8, 7., 15.),
			S(Free, GunAside, {.0,-.02,-.50,-.04,.36}, .8, 5., 10.),
			S(M(OnHip), GunAside, {-.02,.03,.65,-.04,-.24}, .9, 5., 10., EDo::Still, 0, .6),
			S(M(Pocket), GunAside, {.0,.0,-.55,-.02,-.10}, .9, 6., 12., EDo::Still, 0, .6),
		};
		static const FStep GunDownBelt[] = {
			S(M(Belt), GunAside, {-.01,.02,.55,-.03,.10}, .9, 8., 16.),
			S(M(Belt), GunAside, {-.01,-.02,-.45,-.05,-.36}, .9, 5., 9.),
			S(M(AtChin), GunAside, {.02,.0,.40,.06,.08}, .9, 2.5, 5., EDo::Still, 0, .4),
		};
		static const FStep GunShoulder[] = {
			S(Free, GunOver, {-.02,.02,.45,-.02,-.10}, .9, 8., 16.),
			S(M(Pocket), GunOver, {-.02,.0,-.55,-.04,-.34}, .9, 6., 12.),
			S(M(OnHip), GunOver, {-.03,.03,.60,-.05,.10}, .9, 5., 10., EDo::Still, 0, .7),
		};
		static const FStep GunCradle[] = {
			S(UnderArm, GunInArm, {.0,.0,-.50,.0,-.06}, .9, 8., 16.),
			S(UnderArm, GunInArm, {-.02,.02,.55,-.04,.36}, .9, 5., 10.),
			S(UnderArm, GunInArm, {.02,-.02,-.30,-.02,-.38}, .9, 5., 10.),
		};

		// ------------------------------------------------------------------ strolling and standing about
		static const FStep Pockets[] = {
			S(M(Pocket), Pocket, {.0,.0,.55,.0,.0}, .9, 7., 16.),
			S(M(Pocket), Pocket, {-.02,.02,-.60,-.05,.34}, .9, 5., 10.),
			S(M(Pocket), Pocket, {.03,-.02,.30,.10,-.22}, .9, 5., 10.),
		};
		static const FStep PocketOne[] = {
			S(Free, Pocket, {.0,.02,.55,.0,.06}, .9, 8., 16.),
			S(Free, Pocket, {-.01,.0,-.50,-.04,-.34}, .9, 5., 10.),
			S(M(OnNeck), Pocket, {.0,.0,.40,.10,.10,-.12}, .9, 1.2, 2.2, EDo::Scratch, 0, .35, EWhen::Any, true),
		};
		static const FStep PocketJacket[] = {
			S(M(Jacket), Jacket, {.03,.0,-.45,.04,.0}, .9, 8., 16.),
			S(M(Jacket), Jacket, {.0,.02,.50,-.03,.34}, .9, 5., 10.),
			S(M(Jacket), Jacket, {.01,.0,.10,.0,-.32}, .9, 4., 9.),
		};
		static const FStep BehindBack[] = {
			S(M(BackUnder), BackOver, {-.02,.0,.30,.0,.0}, 1.1, 8., 18.),
			S(M(BackUnder), BackOver, {-.01,.03,-.55,-.05,.36}, 1.1, 6., 12.),
			S(M(BackUnder), BackOver, {.05,.0,.40,.12,-.20}, 1.1, 5., 9.),
		};
		static const FStep Hips[] = {
			S(M(OnHip), OnHip, {-.03,.0,.50,-.04,.10}, .9, 6., 13.),
			S(M(OnHip), OnHip, {-.02,.0,-.55,-.05,-.36}, .9, 5., 10.),
			S(M(OnHip), Free, {.0,.0,-.40,.02,.20}, .9, 4., 8.),
		};
		static const FStep HipOne[] = {
			S(Free, OnHip, {-.01,.02,.70,-.02,.0}, .9, 7., 14.),
			S(Free, OnHip, {.0,.0,.55,-.05,-.34}, .9, 5., 10.),
			S(Free, Free, {.0,.0,-.55,-.02,.22}, .9, 3., 6.),
		};
		static const FStep Crossed[] = {
			S(M(FoldUnder), FoldOver, {-.03,.0,.50,-.02,.0}, 1., 8., 18.),
			S(M(FoldUnder), FoldOver, {-.03,.02,-.55,-.05,.36}, 1., 5., 11.),
			S(M(FoldUnder), AtChin, {.0,.0,.35,.06,-.10,.05}, .9, 3., 6., EDo::Still, 0, .5),
		};
		static const FStep HoldElbow[] = {
			S(Free, H(EFrame::Chest, {-19.,12.,-26.}, {-.93,.10,-.34}, {-.10,-.98,0.}, .45, {.80,-.10,-.60}), {.01,-.02,-.60,.04,.0}, .9, 7., 14.),
			S(Free, H(EFrame::Chest, {-19.,12.,-26.}, {-.93,.10,-.34}, {-.10,-.98,0.}, .45, {.80,-.10,-.60}), {.0,.02,-.30,-.04,.32}, .9, 5., 9.),
		};
		static const FStep ReadPad[] = {
			S(PadUp, Free, {.03,-.03,.45,.30,-.10}, .8, 3., 6.),
			S(PadUp, PadTap, {.04,-.04,.20,.32,-.10}, .7, 2.5, 5., EDo::Tap),
			S(PadLow, Free, {-.01,.04,-.50,-.05,.30}, .8, 3., 6.),
			S(PadUp, Pocket, {.02,-.02,-.55,.28,-.10}, .9, 4., 8., EDo::Still, 0, .6),
		};
		static const FStep CallEar[] = {
			S(Free, AtEar, {.0,.0,.45,.02,.10,.06}, .9, 5., 10., EDo::Still, 0, 1., EWhen::Stood),
			S(M(Pocket), AtEar, {.02,.05,-.50,.10,-.20,.05}, .9, 5., 10., EDo::Still, 0, 1., EWhen::Stood),
			S(M(OpenLow), AtEar, {.0,-.03,.30,-.03,.22,.05}, .8, 2.5, 5., EDo::Speak, 0, .8, EWhen::Stood, true),
			// (On the way: a touch at the earpiece now and then, and on with it, the head up. Seven seconds of it looked like a headache.
			// HandAtEar in SpaceDailyLife.h counts these steps.)
			S(Free, AtEar, {.0,.0,.0,-.02,.08,.03}, .7, 1.6, 2.4, EDo::Still, 0, .4, EWhen::OnFoot),
			S(Free, Free, {.0,.0,.0,-.02,-.16}, .8, 7., 13., EDo::Still, 0, 1., EWhen::OnFoot),
			S(Free, Free, {.01,.0,.0,.02,.14}, .8, 5., 10., EDo::Still, 0, 1., EWhen::OnFoot),
		};
		static const FStep SipCup[] = {
			S(Free, CupChest, {.0,.0,.50,.0,.06}, .8, 5., 11.),
			S(Free, CupMouth, {-.02,.0,.35,-.06,.0}, .85, 1.7, 2.4, EDo::Sip),
			S(M(Pocket), CupChest, {.0,.03,-.55,-.03,.32}, .8, 6., 12.),
			S(Free, CupLow, {.0,-.02,.45,-.02,-.30}, .8, 5., 10., EDo::Still, 0, .7),
			S(M(Pocket), CupMouth, {-.02,.0,-.45,-.06,.0}, .85, 1.7, 2.4, EDo::Sip),
		};
		static const FStep SipFlask[] = {
			S(Free, H(EFrame::Hip, {15.,2.,2.}, {-.20,.10,-.97}, {-1.,0.,0.}, .5, {.45,-.88,0.}), {.0,.05,.40,.12,.20}, .8, .2, .4, EDo::Still, GetR),
			S(Free, FlaskMouth, {-.03,.0,.30,-.14,.0}, 1., 1.6, 2.6, EDo::Sip),
			S(Free, CupLow, {.0,.0,-.50,-.02,.26}, .8, 3., 8.),
			S(Free, FlaskMouth, {-.03,.0,-.30,-.14,.0}, .9, 1.4, 2.2, EDo::Sip, 0, .6),
			S(Free, H(EFrame::Hip, {15.,2.,2.}, {-.20,.10,-.97}, {-1.,0.,0.}, .5, {.45,-.88,0.}), {.0,.05,.30,.12,.20}, .9, .2, .4, EDo::Still, StowR),
			S(Free, Free, {.0,.0,-.50,-.03,-.20}, .8, 6., 14.),
		};
		static const FStep EatRoll[] = {
			S(Free, RollLow, {.02,.0,.45,.06,.0}, .7, 2.6, 5.),
			S(Free, RollMouth, {.06,.0,.30,.06,.0}, .75, .5, .8, EDo::Bite),
			S(Free, RollLow, {.0,.0,-.40,-.02,.30}, .7, 3., 6.),
			S(M(Pocket), RollMouth, {.05,.0,-.40,.05,.0}, .75, .5, .8, EDo::Bite),
		};
		// --- more ways to stroll
		static const FHand AtWrist = H(EFrame::Chest, {-7.,29.,-15.}, {.93,.30,.10}, {.10,-.35,-.93}, .30, {-.80,-.10,-.60});
		static const FHand TapWrist = H(EFrame::Chest, {4.,33.,-9.}, {-.72,.30,-.62}, {-.30,.25,-.92}, .45, {.82,-.10,-.56});
		static const FHand ClaspOver = H(EFrame::Hip, {3.,17.,-1.}, {-.80,.10,-.58}, {-.10,-.99,0.}, .40, {.80,-.55,-.10});
		static const FHand ClaspUnder = H(EFrame::Hip, {4.,14.5,-3.}, {-.80,.10,-.58}, {-.10,-.99,0.}, .35, {.80,-.55,-.10});
		static const FStep LookAround[] = {
			S(Free, Free, {-.03,.10,.30,-.12,.52}, 1.1, 2.5, 5.),
			S(Free, Free, {-.04,-.10,-.30,-.20,-.50}, 1.2, 2.5, 5.),
			S(Free, Pocket, {-.05,.0,.40,-.34,.10}, 1.1, 2.5, 4.5),
			S(Free, Free, {.01,.0,-.20,.02,.0}, .9, 3., 7.),
		};
		static const FStep ThumbsBelt[] = {
			S(M(Belt), Belt, {-.03,.0,.40,-.03,.0}, .9, 8., 16.),
			S(M(Belt), Belt, {-.03,.03,-.50,-.05,.36}, .9, 5., 10.),
			S(M(Belt), Free, {-.01,.0,.30,.0,-.28}, .9, 5., 9.),
		};
		static const FStep HandsFront[] = {
			S(M(ClaspUnder), ClaspOver, {.01,.0,.30,.02,.0}, 1., 8., 16.),
			S(M(ClaspUnder), ClaspOver, {.0,.03,-.50,-.04,.34}, 1., 5., 10.),
			S(M(ClaspUnder), ClaspOver, {.02,-.02,.40,.06,-.32}, 1., 4., 8.),
		};
		static const FStep WristCheck[] = { // the thing they wear on it: the time, a message, the way
			S(AtWrist, Free, {.03,-.04,.30,.28,-.14}, .7, 1.4, 2.8),
			S(AtWrist, TapWrist, {.04,-.05,.20,.30,-.12}, .55, 1.4, 3., EDo::Tap),
			S(Free, Free, {-.01,.03,-.40,-.06,.30}, .8, 4., 9.),
			S(M(Pocket), Free, {.0,.0,.40,.0,-.10}, .9, 5., 10., EDo::Still, 0, .6),
		};
		static const FHand BagLow = Thing(EFrame::Hip, {24.5,2.,-49.}, {.06,1.,0.}, {0.,0.,1.}, .9, {.25,-.95,0.});
		static const FStep BagsTwo[] = {
			S(M(BagLow), BagLow, {.03,.0,.0,.03,.0}, .8, 9., 18.),
			S(M(BagLow), BagLow, {.02,.02,.0,-.03,.28}, .8, 5., 9.),
		};
		static const FHand BagBefore = Thing(EFrame::Hip, {3.,20.,-43.}, {-1.,0.,0.}, {0.,-.06,1.}, .9, {.70,-.70,-.10});
		static const FHand OnBag = H(EFrame::Hip, {-4.,18.5,-8.}, {.35,.10,-.93}, {.10,-.99,0.}, .75, {-.72,-.68,-.10});
		static const FStep BagFront[] = { // hanging before them from both hands
			S(OnBag, BagBefore, {-.02,.0,.30,-.02,.0}, .9, 9., 18.),
			S(OnBag, BagBefore, {-.01,.03,-.40,-.03,.32}, .9, 5., 9.),
		};
		static const FStep Wave[] = {
			S(Free, H(EFrame::Chest, {25.,24.,7.}, {-.04,-.05,1.}, {-.20,.97,.04}, .10, {.86,-.20,-.46}), {-.02,.0,-.30,-.04,.0}, .5, .7, 1.1, EDo::Speak),
			S(Free, Free, {.0,.0,.20,.0,.0}, .7, 6., 9.),
		};
		// --- before a shop front or a stall
		static const FStep ShopLean[] = {
			S(M(BackUnder), BackOver, {.17,.0,.20,.16,-.30}, 1.1, 3., 6.),
			S(M(BackUnder), BackOver, {.20,.04,-.30,.20,.28,.0,.05}, 1.2, 3., 6.),
			S(M(BackUnder), BackOver, {.02,.0,.50,-.02,.05}, 1.1, 2.5, 5.),
		};
		static const FStep ShopThink[] = {
			S(M(FoldUnder), AtChin, {.03,.0,.50,.14,-.24,.05}, .9, 3., 7.),
			S(M(FoldUnder), AtChin, {.06,.04,-.40,.18,.26,-.03}, .9, 3., 6.),
			S(M(FoldUnder), FoldOver, {-.03,.0,-.50,.04,.05}, 1., 3., 6.),
		};
		static const FStep ShopPoint[] = {
			S(M(Pocket), Free, {.05,.0,.40,.14,-.20}, .9, 2.5, 5.),
			S(M(Pocket), Pointed(H(EFrame::Chest, {13.,43.,-15.}, {-.10,.97,-.20}, {-.55,-.20,-.80}, .62, {.74,-.35,-.58})), {.13,-.06,.25,.12,.08}, .8, 1.2, 2.4, EDo::Speak),
			S(M(Pocket), Pocket, {.0,.0,-.50,.08,.24}, .9, 3., 6.),
			S(M(Pocket), OnNeck, {.0,.03,.40,.10,-.10,.10}, .9, 1.2, 2.2, EDo::Scratch, 0, .4),
		};
		static const FStep ShopBag[] = {
			S(M(OnHip), BagLow, {.04,.0,-.50,.14,-.24}, .9, 3., 7.),
			S(M(AtChin), BagLow, {.08,.03,.30,.17,.22}, .9, 3., 6.),
			S(Free, BagLow, {.12,.0,.0,.20,.0}, .9, 3., 6.),
		};
		// (Whatever lies there hides how it comes into the hand, and how it goes back.)
		static const FHand AmongGoods = H(EFrame::Work, {9.,12.,7.}, {-.14,.93,-.34}, {-.80,-.20,-.56}, .42, {.80,-.44,-.42});
		static const FHand GoodsNear = M(Thing(EFrame::Chest, {-6.,28.,-21.}, {.80,-.60,0.}, {.16,.10,.98}, .44, {-.78,-.12,-.60}));
		static const FStep ShopPick[] = {
			S(M(OnHip), H(EFrame::Work, {8.,3.,15.}, {-.14,.90,-.40}, {-.80,-.20,-.56}, .22, {.80,-.44,-.42}), {.23,-.02,.15,.26,.06,.0,.03}, 1., 1.2, 2.4),
			S(M(OnHip), AmongGoods, {.33,-.06,.20,.26,.08,.0,.07}, .8, .3, .5, EDo::Still, GetR),
			S(Free, GoodsNear, {.03,.0,.35,.24,.04}, 1.1, 2.4, 4.2),
			S(Free, M(Thing(EFrame::Chest, {-8.,31.,-15.}, {.55,-.83,0.}, {.30,-.14,.94}, .44, {-.78,-.12,-.60})), {.0,.02,-.30,.18,.10,.08}, .9, 1.8, 3.2),
			S(M(Pocket), M(Thing(EFrame::Chest, {-9.,37.,-13.}, {.75,-.66,0.}, {.08,.06,1.}, .44, {-.78,-.16,-.60})), {.04,.0,.25,.02,-.06}, .9, 1.4, 2.4, EDo::Speak, 0, .7),
			S(M(OnHip), AmongGoods, {.33,-.06,.20,.26,.08,.0,.07}, 1.1, .3, .5, EDo::Still, StowR),
			S(M(FoldUnder), AtChin, {.03,.0,.50,.14,-.24,.05}, 1., 2.4, 5.),
		};
		static const FStep CarryBag[] = {
			S(Free, Thing(EFrame::Hip, {24.5,2.,-49.}, {.06,1.,0.}, {0.,0.,1.}, .9, {.25,-.95,0.}), {.0,-.02,-.45,.0,.0}, .8, 8., 18.),
			S(M(Pocket), Thing(EFrame::Hip, {24.5,2.,-49.}, {.06,1.,0.}, {0.,0.,1.}, .9, {.25,-.95,0.}), {.0,-.02,-.55,-.02,-.20}, .8, 8., 16.),
		};
		static const FStep CarryToolbox[] = {
			S(Free, Thing(EFrame::Hip, {25.5,2.,-38.}, {.06,1.,0.}, {0.,0.,1.}, .9, {.25,-.95,0.}), {.0,-.03,-.60,.0,.0}, .8, 9., 20.),
			S(Free, Thing(EFrame::Hip, {25.5,3.,-38.}, {.06,1.,0.}, {0.,0.,1.}, .9, {.25,-.95,0.}), {.0,-.02,-.50,-.04,.26}, .8, 5., 9.),
		};
		// The same loads on their feet. From hand to hand: before them, both on the handle, and only then let go.
		inline FHand Has(EItem Item, FHand A) { A.Held = Item; return A; }
		inline FHand Low(double Z) { return Thing(EFrame::Hip, {25.,2.,Z}, {.06,1.,0.}, {0.,0.,1.}, .9, {.25,-.95,0.}); }
		inline FHand Before(double Z) { return Thing(EFrame::Hip, {4.2,24.,Z}, {-1.,0.,0.}, {0.,-.04,1.}, .9, {.80,-.58,-.10}); }
		static const FStep ShiftBag[] = {
			S(Free, Low(-49.), {.0,-.02,-.45,.0,.10}, .9, 2.5, 6.),
			S(M(Has(EItem::Bag, Before(-41.))), Before(-41.), {.03,.0,.0,.14,.0}, 1.1, .35, .7, EDo::Still, Pass),
		};
		static const FStep ShiftToolbox[] = {
			S(Free, Low(-38.), {.0,-.02,-.55,.0,.10}, .9, 2.5, 6.),
			S(M(Has(EItem::Toolbox, Before(-29.))), Before(-29.), {.03,.0,.0,.14,.0}, 1.1, .35, .7, EDo::Still, Pass),
		};
		static const FHand OnFloor = Thing(EFrame::Rest, {0.,0.,0.}, {.06,1.,0.}, {0.,0.,1.}, .9, {.45,-.88,0.});
		static const FStep RestBag[] = { // stood down by their foot while they ease the arm, and taken up again
			S(Free, OnFloor, {.42,.06,.35,.0,.18,.0,.80}, 1.3, .2, .35, EDo::Still, TakeR),
			S(Free, Low(-49.), {.0,-.02,-.45,.0,.0}, 1.3, 2., 4.),
			S(Free, OnFloor, {.42,.06,.35,.0,.18,.0,.80}, 1.4, .25, .5, EDo::Still, PutR),
			S(Free, OnHip, {-.05,.0,.40,-.06,-.20}, 1.3, 2.5, 5.),
		};
		static const FStep RestToolbox[] = {
			S(Free, OnFloor, {.52,.06,.45,-.05,.18,.0,1.}, 1.4, .2, .35, EDo::Still, TakeR),
			S(Free, Low(-38.), {.0,-.03,-.55,.0,.0}, 1.3, 2., 4.),
			S(Free, OnFloor, {.52,.06,.45,-.05,.18,.0,1.}, 1.5, .25, .5, EDo::Still, PutR),
			S(M(OnHip), Free, {-.05,.0,-.40,-.05,.25}, 1.3, 2.5, 5.),
		};
		static const FStep CarryCup[] = {
			S(Free, CupChest, {.01,.0,.0,.04,.0}, .8, 8., 16.),
			S(Free, CupMouth, {-.01,.0,.0,-.03,.0}, .9, 1.3, 1.8, EDo::Sip, 0, .7),
		};
		// --- in the rain: the head down, the shoulders round
		static const FHand AtCollar = H(EFrame::Chest, {3.,14.,-3.}, {-.78,.08,.62}, {-.12,-.99,0.}, .75, {.66,-.08,-.74});
		static const FHand OverBrow = H(EFrame::Mouth, {1.5,13.,16.}, {-.96,.10,.12}, {.05,-.30,-.95}, .16, {.86,.40,-.10});
		static const FStep RainCollar[] = {
			S(Free, AtCollar, {.11,.0,.30,.24,.0}, .8, 6., 13.),
			S(M(Pocket), AtCollar, {.13,.02,-.30,.28,.14}, .9, 6., 12.),
		};
		static const FStep RainArm[] = {
			S(Free, OverBrow, {.09,.0,.30,.17,.0}, .7, 4., 9.),
			S(Free, AtCollar, {.12,.0,-.20,.26,.0}, .9, 4., 8., EDo::Still, 0, .7),
		};
		static const FStep RainHug[] = {
			S(M(FoldUnder), FoldOver, {.12,.0,.25,.22,.0}, 1., 8., 16.),
			S(M(FoldUnder), FoldOver, {.09,.03,-.40,.10,.34}, 1., 4., 8.),
		};
		static const FStep RainPalm[] = { // is it still raining?
			S(Free, H(EFrame::Chest, {18.,37.,-20.}, {.02,.99,.08}, {-.05,-.08,.99}, .12, {.70,-.40,-.60}), {-.03,.0,.30,-.24,.10}, .9, 1.6, 3.),
			S(M(Pocket), Pocket, {.05,.0,-.40,-.10,-.24}, 1., 5., 10.),
			S(M(FoldUnder), FoldOver, {.06,.0,.40,.12,.0}, 1., 6., 12.),
		};
		// --- after a load, in the cold, and other small things
		static const FHand Palms = H(EFrame::Chest, {1.6,27.5,-25.}, {-.34,.90,.26}, {-1.,-.30,0.}, .14, {.80,-.15,-.58});
		static const FHand PalmsUp = H(EFrame::Mouth, {2.6,11.5,-7.5}, {-.40,.22,.89}, {-.90,-.42,.10}, .42, {.72,.16,-.68});
		static const FStep DustHands[] = {
			S(M(Palms), Palms, {.05,.0,.10,.30,.0}, .55, .7, 1.1, EDo::Slap),
			S(M(Palms), Palms, {.02,.0,-.20,.18,.0}, .4, .7, 1.4, EDo::Rub),
			S(Free, Free, {-.03,.0,.30,-.04,.10}, .7, 4., 8.),
		};
		static const FStep WipeBrow[] = {
			S(Free, H(EFrame::Mouth, {-2.5,4.6,13.2}, {-.94,.06,.28}, {.10,.72,-.68}, .30, {.80,.42,-.42}), {.02,.0,.20,.16,-.06}, .75, .12, .25),
			S(Free, H(EFrame::Mouth, {7.5,2.4,13.6}, {-.90,.02,.40}, {.16,.72,-.68}, .34, {.86,.34,-.38}), {-.01,.03,-.10,.06,.10}, .55, .10, .2),
			S(M(OnHip), Free, {-.05,.0,-.50,-.10,.24}, .8, 2.4, 4.5),
			S(Free, Free, {.0,.0,.40,.0,-.10}, .8, 4., 8.),
		};
		static const FStep RollShoulder[] = {
			S(Free, H(EFrame::Chest, {-19.,11.,-2.}, {-.90,-.30,-.30}, {-.20,-.92,.32}, .40, {.70,.52,-.30}), {.0,-.06,-.30,.10,-.22,-.20}, .9, 1.4, 2.4, EDo::Fit),
			S(Free, Free, {-.07,.10,.40,-.10,.20,.16}, .8, .7, 1.2),
			S(Free, Free, {-.05,-.10,-.40,-.06,-.20,-.14}, .8, .7, 1.2),
			S(M(OnHip), OnHip, {-.10,.0,.30,-.12,.0}, .8, 2., 4.),
		};
		static const FStep WarmHands[] = {
			S(M(Palms), Palms, {.06,.0,.30,.16,.0}, .7, 1.8, 3.2, EDo::Rub),
			S(M(PalmsUp), PalmsUp, {.09,.0,-.20,.20,.0}, .6, 1.3, 2.4),
			S(M(Palms), Palms, {.05,.0,-.40,.06,.26}, .6, 1.4, 2.6, EDo::Rub),
			S(M(FoldUnder), FoldOver, {.07,.0,.40,.08,.0}, .9, 5., 10.),
		};
		static const FStep Yawn[] = {
			S(Free, H(EFrame::Mouth, {1.2,6.2,-1.2}, {-.62,-.06,.78}, {-.30,-.95,.0}, .34, {.62,.30,-.72}), {-.06,.0,.20,-.16,.0}, .8, 1.7, 2.6),
			S(Free, Free, {.02,.0,-.40,.08,-.12}, .8, 4., 8.),
			S(Free, OnNeck, {.01,.02,.30,.10,-.10,.12}, .9, 1.2, 2.2, EDo::Scratch, 0, .5),
		};
		static const FStep ScratchHead[] = {
			S(Free, H(EFrame::Mouth, {8.2,-6.,13.6}, {-.62,-.30,.72}, {-.74,.10,-.66}, .45, {.80,.42,-.42}), {.02,.02,.40,.12,-.08,-.10}, .8, 1.3, 2.4, EDo::Scratch),
			S(Free, AtChin, {.03,.0,-.30,.10,.20}, .8, 2.5, 5.),
			S(Free, Free, {.0,.0,.40,-.03,-.20}, .8, 4., 8.),
		};
		static const FHand EyesUp = H(EFrame::Mouth, {1.5,14.5,10.5}, {-.96,.14,.10}, {.05,-.12,-.99}, .14, {.86,.42,-.16});
		static const FStep WatchSky[] = { // something is coming down, or going up
			S(Free, EyesUp, {-.08,.0,.30,-.42,.12}, .8, 2.6, 5.),
			S(M(OnHip), EyesUp, {-.09,.06,-.40,-.46,.30}, .9, 2.5, 5.),
			S(M(OnHip), Free, {-.06,.10,.40,-.34,.36}, .9, 2.5, 5.),
		};
		static const FStep PointWay[] = {
			S(Free, Pointed(H(EFrame::Chest, {27.,40.,-3.}, {.34,.93,.08}, {-.42,.08,-.90}, .62, {.72,-.42,-.55})), {.0,.14,.30,-.03,.30}, .7, 1.1, 2., EDo::Speak),
			S(Free, OpenLow, {.0,.03,-.20,.0,.06}, .7, 1.4, 2.6, EDo::Speak),
			S(Free, Pointed(H(EFrame::Chest, {8.,42.,3.}, {-.22,.96,.16}, {-.50,-.10,-.86}, .62, {.78,-.36,-.50})), {.02,-.06,.20,-.05,-.10}, .7, 1., 1.8, EDo::Speak, 0, .8),
			S(Free, Free, {.0,.0,-.40,.0,.10}, .8, 3., 6.),
		};
		static const FHand PadBoth = Thing(EFrame::Chest, {-4.,27.,-26.}, {-1.,0.,0.}, {0.,.70,-.71}, .28, {-.68,-.45,-.58});
		static const FHand ThumbPad{EFrame::Chest, {6.5,27.5,-25.}, {-.66,.62,.42}, {-.72,-.40,.56}, .42, EPoint::Palm, {.72,-.42,-.56}};
		static const FStep TextPad[] = { // a message, with both hands to it
			S(PadBoth, ThumbPad, {.06,.0,.30,.40,-.02}, .8, 3., 6., EDo::Tap),
			S(PadBoth, ThumbPad, {.05,.0,-.30,.36,-.02}, .6, 1.5, 3.),
			S(PadLow, Free, {-.01,.03,.40,-.08,.30}, .8, 1.6, 3.4, EDo::Still, 0, .7),
		};
		static const FHand Joined = H(EFrame::Chest, {1.3,20.,-12.}, {-.16,.34,.93}, {-1.,0.,0.}, .08, {.84,-.20,-.50});
		static const FHand JoinedHigh = H(EFrame::Mouth, {1.3,12.,-7.}, {-.14,-.12,.98}, {-1.,0.,0.}, .08, {.84,-.10,-.54});
		static const FStep Pray[] = {
			S(M(Joined), Joined, {.06,.0,.10,.38,.0}, 1.1, 5., 10.),
			S(M(JoinedHigh), JoinedHigh, {.24,.0,.0,.26,.0}, 1.2, 1.6, 3.),
			S(M(ClaspUnder), ClaspOver, {.03,.0,-.20,.26,.0}, 1.1, 5., 11.),
		};
		static const FStep HandOnHeart[] = { // how one greets here
			S(Free, H(EFrame::Chest, {-4.5,13.5,-13.}, {-.92,.10,.36}, {-.10,-.99,0.}, .10, {.80,-.10,-.60}), {.14,.0,.20,.18,.0}, .55, .5, .9),
			S(Free, Free, {-.01,.0,-.20,-.03,.0}, .7, 5., 8.),
		};
		static const FStep Tidy[] = {
			S(H(EFrame::Chest, {-20.,24.,-30.}, {.55,.80,.10}, {.30,-.15,-.94}, .30), H(EFrame::Chest, {-17.,25.,-26.}, {-.86,.20,-.45}, {-.20,-.30,-.93}, .55), {.02,-.05,.40,.26,-.24}, 1.1, 1.8, 3.2, EDo::Brush),
			S(M(H(EFrame::Chest, {8.5,14.,-15.}, {-.62,-.04,-.78}, {-.10,-.99,0.}, .45, {.96,-.02,-.26})), H(EFrame::Chest, {8.5,14.,-15.}, {-.62,-.04,-.78}, {-.10,-.99,0.}, .45, {.96,-.02,-.26}), {-.01,.0,-.30,.22,.0}, 1.1, .9, 1.6, EDo::Shake),
			S(Free, Free, {.0,.0,.55,-.04,.28}, .8, 4., 8.),
			S(Free, OnNeck, {.0,.0,-.45,.12,-.10,.14}, 1.1, 1.4, 2.6, EDo::Scratch, 0, .7),
			S(Free, H(EFrame::Chest, {-14.,27.,-24.}, {-.70,.45,.55}, {.20,-.95,.0}, .3), {.0,-.02,-.50,.28,-.16}, .8, 1.4, 2.4, EDo::Still, 0, .6),
		};
		static const FStep Strap[] = { // one hand on the strap of a bag across the back
			S(Free, H(EFrame::Chest, {11.5,13.,-9.}, {-.62,-.12,.78}, {.10,-.99,0.}, .80, {.62,-.10,-.78}), {.01,.0,.45,.02,.0}, .9, 8., 16.),
			S(M(Pocket), H(EFrame::Chest, {11.5,13.,-9.}, {-.62,-.12,.78}, {.10,-.99,0.}, .80, {.62,-.10,-.78}), {.0,.02,-.55,-.04,.30}, .9, 6., 12.),
		};
		// (In this order: from the far shoulder straight to the small of the back there is no way but through them.)
		static const FStep Stretch[] = {
			S(M(H(EFrame::Hip, {9.,-15.,9.}, {-.35,.05,-.93}, {.10,.99,0.}, .20, {.92,-.38,0.})), H(EFrame::Hip, {9.,-15.,9.}, {-.35,.05,-.93}, {.10,.99,0.}, .20, {.92,-.38,0.}), {-.16,.0,.0,-.24,.0}, 1.2, 2.2, 3.4),
			S(Free, Free, {.02,.0,.55,.0,.20,.12}, 1., 3., 6.),
			S(Free, H(EFrame::Chest, {-21.,14.,-3.}, {-.88,-.30,-.36}, {-.15,-.95,.25}, .35, {.72,.55,-.20}), {.0,-.06,-.40,.06,-.16,-.18}, 1., 2., 3.4, EDo::Fit),
			S(Free, Free, {.0,.0,-.55,-.03,-.28}, .9, 5., 9.),
		};

		// ------------------------------------------------------------------ at a table
		static const FStep TableDrink[] = {
			S(M(Forearm), Flat, {.10,.0,.0,.02,.14}, .8, 3., 8.),
			S(M(Forearm), OnRest, {.12,.02,.0,.16,.10}, .7, .5, 1.6, EDo::Still, TakeR),
			S(M(Forearm), CupMouth, {.05,.0,.0,-.05,.0}, .95, 1.7, 2.5, EDo::Sip),
			S(M(Forearm), CupChest, {.08,.0,.0,-.02,-.16}, .8, 1.2, 4.),
			S(M(Forearm), CupMouth, {.05,.0,.0,-.05,.0}, .85, 1.6, 2.3, EDo::Sip, 0, .45),
			S(M(Forearm), OnRest, {.12,.02,.0,.12,.06}, .9, .35, .6, EDo::Still, PutR),
			S(M(Lap), Forearm, {.14,-.02,.0,.0,-.24}, .8, 3., 7., EDo::Still, 0, .7),
			S(M(Forearm), Flat, {.06,.02,.0,.02,.26}, .8, 2., 5., EDo::Drum, 0, .6),
		};
		static const FStep TableCoffee[] = { // (they come with it in the hand: set down first, and now and then taken up)
			S(M(Forearm), OnRest, {.12,.02,.0,.12,.06}, 1.0, .35, .6, EDo::Still, PutR),
			S(M(Forearm), Forearm, {.12,.0,.0,.02,.12}, .8, 4., 9.),
			S(M(Forearm), OnRest, {.12,.02,.0,.14,.08}, .8, .3, .7, EDo::Still, TakeR),
			S(M(Forearm), CupMouth, {.05,.0,.0,-.05,.0}, .95, 1.6, 2.4, EDo::Sip),
			S(M(Forearm), CupChest, {.08,.0,.0,-.02,-.16}, .8, 1.5, 5.),
			S(M(Forearm), CupMouth, {.05,.0,.0,-.05,.0}, .85, 1.5, 2.2, EDo::Sip, 0, .4),
		};
		static const FHand FromSide = H(EFrame::Hip, {15.5,3.,4.}, {-.15,.30,-.94}, {-1.,0.,0.}, .5, {.55,-.80,.1});
		static const FStep TableFlask[] = {
			S(M(Forearm), FromSide, {.06,.10,.0,.16,.26}, .9, .25, .5, EDo::Still, GetR),
			S(M(Forearm), CupChest, {.09,.0,.0,.10,.0}, .9, .8, 1.6),
			S(M(Forearm), FlaskMouth, {.03,.0,.0,-.14,.0}, .85, 1.8, 2.8, EDo::Sip),
			S(M(Forearm), OnRest, {.12,.02,.0,.12,.06}, .9, .4, .7, EDo::Still, PutR),
			S(M(Lap), Forearm, {.14,.0,.0,.0,.18}, .8, 4., 9.),
			S(M(Forearm), OnRest, {.12,.02,.0,.14,.10}, .8, .4, .9, EDo::Still, TakeR),
			S(M(Forearm), FlaskMouth, {.03,.0,.0,-.14,.0}, .9, 1.4, 2.4, EDo::Sip),
			S(M(Forearm), CupChest, {.08,.0,.0,-.02,-.20}, .8, 2., 5.),
			S(M(Forearm), FlaskMouth, {.03,.0,.0,-.14,.0}, .9, 1.4, 2., EDo::Sip, 0, .5),
			S(M(Forearm), FromSide, {.06,.10,.0,.16,.26}, .9, .25, .5, EDo::Still, StowR, .35),
		};
		// The bowl stays on the table with a hand round it, or comes up to the chin.
		static const FHand RoundBowl = H(EFrame::Rest, {-9.5,-3.5,3.4}, {.42,.88,.18}, {.93,-.36,0.}, .30, {-.80,-.35,-.46});
		static const FHand BowlUp = Thing(EFrame::Chest, {-3.,26.,-21.}, {.80,-.60,0.}, {0.,-.05,1.}, .32, {-.76,-.10,-.64});
		static const FHand SticksIn = Tip(EFrame::Work, {-6.,-2.,5.6}, {-.62,.60,-.42}, {-.60,-.42,-.62}, .55, {.88,-.20,-.36});
		static const FHand SticksMouth = Tip(EFrame::Mouth, {0.,.6,.2}, {-.80,-.16,.56}, {-.30,-.72,-.62}, .55, {.88,.10,-.42});
		static const FHand SticksRest = H(EFrame::Work, {14.,-5.,5.}, {-.62,.70,-.24}, {-.52,-.20,-.82}, .55, {.86,-.36,-.36});
		static const FStep TableBowl[] = {
			S(RoundBowl, SticksRest, {.14,.0,.0,.16,.0}, .8, 1.2, 4.),
			S(RoundBowl, SticksIn, {.18,-.02,.0,.24,-.04}, .7, .9, 1.7, EDo::Stir),
			S(RoundBowl, SticksMouth, {.24,.0,.0,.12,.0}, .75, .5, .8, EDo::Bite),
			S(RoundBowl, SticksIn, {.18,-.02,.0,.22,-.04}, .7, .7, 1.4, EDo::Stir, 0, .8),
			S(RoundBowl, SticksMouth, {.24,.0,.0,.12,.0}, .75, .5, .8, EDo::Bite, 0, .8),
			S(RoundBowl, SticksRest, {.10,.0,.0,-.02,.24}, .8, 2.4, 6.),
			S(M(Forearm), SticksRest, {.08,.02,.0,-.02,-.26}, .8, 2., 5., EDo::Still, 0, .5),
		};
		static const FHand ForkIn = Tip(EFrame::Work, {-1.,1.,2.6}, {-.52,.72,-.46}, {-.50,-.30,-.80}, .58, {.88,-.24,-.36});
		static const FHand ForkMouth = Tip(EFrame::Mouth, {0.,.5,.1}, {-.84,-.20,.50}, {-.22,-.70,-.66}, .58, {.88,.10,-.42});
		static const FStep TablePlate[] = {
			S(M(Forearm), ForkIn, {.16,.0,.0,.24,.0}, .75, 1., 2., EDo::Stir),
			S(M(Forearm), ForkMouth, {.20,.0,.0,.10,.0}, .8, .5, .8, EDo::Bite),
			S(M(Forearm), SticksRest, {.10,.0,.0,.0,.20}, .8, 2., 5.),
			S(M(Lap), ForkIn, {.16,.0,.0,.22,.0}, .75, .8, 1.6, EDo::Stir),
			S(M(Lap), ForkMouth, {.20,.0,.0,.10,.0}, .8, .5, .8, EDo::Bite),
			S(M(Forearm), SticksRest, {.08,.02,.0,-.03,-.24}, .8, 2., 5., EDo::Still, 0, .7),
		};
		static const FStep TableRoll[] = {
			S(M(Forearm), RollLow, {.10,.0,.0,.14,.0}, .7, 1.6, 4.),
			S(M(Forearm), RollMouth, {.15,.0,.0,.08,.0}, .8, .5, .8, EDo::Bite),
			S(M(Forearm), H(EFrame::Work, {9.,-3.,7.}, {-.72,.62,.10}, {-.50,-.50,-.70}, .46, {.86,-.36,-.36}), {.12,.0,.0,.02,.22}, .7, 3., 6.),
			S(M(RollLow), RollMouth, {.15,.0,.0,.08,.0}, .8, .5, .8, EDo::Bite, 0, .5),
			S(M(Lap), RollLow, {.06,.02,.0,-.02,-.26}, .8, 2.5, 6.),
		};
		static const FHand PadTable = Thing(EFrame::Work, {-4.,1.,8.}, {-1.,0.,0.}, {0.,.60,-.80}, .20, {-.80,-.40,-.44});
		static const FHand TapTable = H(EFrame::Work, {4.,-3.5,13.}, {-.38,.80,-.46}, {-.20,-.50,-.84}, .40, {.84,-.36,-.40});
		static const FStep TablePad[] = {
			S(PadTable, Forearm, {.13,.0,.0,.22,-.04}, .8, 3., 8.),
			S(PadTable, TapTable, {.14,.0,.0,.24,-.04}, .7, 2., 5., EDo::Tap),
			S(PadTable, AtChin, {.17,.0,.0,.20,-.02,.05}, .9, 3., 7.),
			S(PadTable, Flat, {.07,.03,.0,-.03,.30}, .8, 2., 5.),
		};
		static const FHand SayLow = H(EFrame::Chest, {12.,33.,-20.}, {-.30,.90,.30}, {-.52,-.10,.84}, .24, {.80,-.30,-.50});
		static const FStep TableTalk[] = {
			S(M(Forearm), SayLow, {.13,.0,.0,.0,.0}, .65, 1.6, 3.4, EDo::Speak, 0, 1., EWhen::Speaking),
			S(M(SayLow), SayLow, {.15,.0,.0,.02,.0}, .65, 1.4, 3., EDo::SpeakBoth, 0, .8, EWhen::Speaking),
			S(M(Forearm), Forearm, {.15,.0,.0,.02,.0}, .8, 2.5, 6., EDo::Still, 0, 1., EWhen::Listening),
			S(M(Forearm), AtChin, {.18,.0,.0,.05,.0,.06}, .9, 3., 7., EDo::Still, 0, .8, EWhen::Listening),
			S(M(Lap), Flat, {.02,.03,.0,-.03,.08}, .9, 3., 7., EDo::Still, 0, .8, EWhen::Listening),
			S(M(FoldUnder), FoldOver, {-.05,.0,.0,-.03,.0}, 1., 4., 8., EDo::Still, 0, .5, EWhen::Listening),
			S(M(Forearm), Flat, {.10,.02,.0,.02,.22}, .8, 2., 4., EDo::Drum, 0, .5, EWhen::Listening),
		};
		// The cup in one hand, the talk in the other.
		static const FStep TableTalkCup[] = {
			S(M(SayLow), OnRest, {.13,-.02,.0,.02,.0}, .7, 1.6, 3.4, EDo::Speak, 0, 1., EWhen::Speaking, true),
			S(M(Forearm), OnRest, {.14,.0,.0,.02,.0}, .7, 2., 5., EDo::Still, 0, 1., EWhen::Listening),
			S(M(Forearm), OnRest, {.12,.0,.0,.10,.04}, .6, .3, .6, EDo::Still, TakeR),
			S(M(Forearm), CupMouth, {.05,.0,.0,-.05,.0}, .95, 1.6, 2.4, EDo::Sip),
			S(M(SayLow), CupChest, {.10,.0,.0,.0,.0}, .7, 1.6, 3.2, EDo::Speak, 0, .8, EWhen::Any, true),
			S(M(Forearm), CupChest, {.10,.0,.0,.0,.04}, .7, 1.5, 4., EDo::Still, 0, .7),
			S(M(Forearm), CupMouth, {.05,.0,.0,-.05,.0}, .9, 1.4, 2.1, EDo::Sip, 0, .4),
			S(M(Forearm), OnRest, {.12,.0,.0,.10,.04}, .85, .35, .6, EDo::Still, PutR),
		};
		static const FStep TableElbows[] = {
			S(M(H(EFrame::Work, {2.,-5.,12.}, {-.35,.10,.93}, {-.90,-.10,0.}, .55, {.85,-.10,-.50})), H(EFrame::Work, {2.,-5.,14.}, {-.35,.10,.93}, {-.90,-.10,0.}, .55, {.85,-.10,-.50}), {.20,.0,.0,.02,.10}, .9, 5., 11.),
			S(M(Forearm), AtChin, {.19,.0,.0,.06,-.18,.08}, .9, 4., 9.),
			S(M(Forearm), Forearm, {.16,.0,.0,.03,.26}, .9, 4., 9.),
			S(M(Lap), OnNeck, {.06,.0,.0,.10,.10,-.10}, .9, 1.5, 2.6, EDo::Scratch, 0, .5),
		};
		static const FStep TableWait[] = {
			S(M(Forearm), Flat, {.08,.0,.0,.0,.24}, .8, 2., 5., EDo::Drum),
			S(M(Forearm), Forearm, {.14,.0,.0,.02,-.26}, .8, 4., 9.),
			S(M(FoldUnder), FoldOver, {-.05,.0,.0,-.03,.10}, 1., 5., 10.),
			S(M(Lap), Lap, {-.03,.0,.0,-.05,.30}, .9, 4., 8.),
		};

		// ------------------------------------------------------------------ at a counter
		static const FHand Elbowed = H(EFrame::Work, {9.,1.,2.8}, {-.82,.54,-.05}, {-.12,-.05,-1.}, .32, {.90,-.32,-.30});
		static const FStep BarLean[] = {
			S(M(Elbowed), Elbowed, {.24,.0,.55,-.12,.0,.0,.10}, .9, 6., 13.),
			S(M(Elbowed), Elbowed, {.22,.06,-.60,-.14,.40,.0,.10}, .9, 4., 9.),
			S(M(Elbowed), Flat, {.16,.04,.60,-.08,-.30,.0,.05}, .9, 3., 7., EDo::Drum),
			S(M(Elbowed), AtChin, {.26,.0,-.40,.0,.0,.06,.12}, .9, 4., 8., EDo::Still, 0, .7),
		};
		static const FStep BarDrink[] = {
			S(M(Elbowed), OnRest, {.18,.02,.45,.0,.10,.0,.06}, .8, 1.5, 4., EDo::Still, TakeR),
			S(M(Elbowed), CupMouth, {.10,.0,.35,-.06,.0,.0,.04}, .95, 1.7, 2.5, EDo::Sip),
			S(M(Elbowed), CupChest, {.10,.04,-.55,-.03,.32,.0,.04}, .8, 2., 6.),
			S(M(Elbowed), CupMouth, {.10,.0,-.35,-.06,.0,.0,.04}, .9, 1.6, 2.4, EDo::Sip, 0, .5),
			S(M(Elbowed), OnRest, {.18,.02,.45,.0,.06,.0,.06}, .9, .4, .7, EDo::Still, PutR),
			S(M(Elbowed), Elbowed, {.24,.0,.55,-.12,-.28,.0,.10}, .8, 4., 9.),
		};
		static const FStep BarWait[] = {
			S(M(Flat), Flat, {.08,.0,.45,-.02,.0}, .8, 3., 7., EDo::Drum),
			S(Free, Flat, {.03,.05,-.55,-.03,.36}, .8, 4., 8.),
			S(M(Pocket), Elbowed, {.10,-.05,.60,-.04,-.34,.0,.04}, .9, 4., 9.),
			S(Free, Free, {.0,.0,-.45,-.04,.10}, .8, 3., 6.),
		};
		static const FStep BarPoint[] = {
			S(M(Flat), Pointed(H(EFrame::Work, {12.,11.,20.}, {-.10,.96,-.10}, {-.60,0.,-.80}, .62, {.70,-.40,-.60})), {.12,-.02,.35,.0,.05}, .8, 1.2, 2.4, EDo::Speak),
			S(M(Flat), Flat, {.16,.02,-.40,.14,.12}, .8, 2., 5.),
			S(M(Flat), Pointed(H(EFrame::Work, {-6.,10.,17.}, {-.30,.92,-.12}, {-.60,-.10,-.80}, .62, {.70,-.40,-.60})), {.12,.02,.45,.04,-.12}, .8, 1.2, 2.2, EDo::Speak),
			S(M(Pocket), AtChin, {.06,.0,-.50,.12,.0,.05}, .9, 3., 6.),
		};
		static const FStep BarTalk[] = {
			S(M(Elbowed), SayLow, {.12,.0,.50,-.02,.0,.0,.05}, .7, 1.6, 3.4, EDo::Speak, 0, 1., EWhen::Speaking),
			S(M(Elbowed), Elbowed, {.20,.0,.55,-.08,.10,.0,.08}, .8, 3., 7., EDo::Still, 0, 1., EWhen::Listening),
			S(M(Elbowed), AtChin, {.20,.0,-.50,-.02,.0,.05,.08}, .9, 3., 7., EDo::Still, 0, .7, EWhen::Listening),
			S(M(Flat), OpenHigh, {.08,.0,-.40,-.02,.0}, .7, 1.4, 3., EDo::Speak, 0, .8, EWhen::Speaking),
		};

		// ------------------------------------------------------------------ behind one
		static const FHand WipeHand = H(EFrame::Work, {6.,3.,2.6}, {-.20,.97,-.08}, {0.,-.08,-1.}, .18, {.86,-.34,-.34});
		static const FStep Wipe[] = {
			S(M(Flat), WipeHand, {.17,.0,.20,.10,.0,.0,.04}, .7, 3., 6., EDo::Wipe),
			S(M(Flat), H(EFrame::Work, {25.,4.,2.6}, {.12,.98,-.08}, {0.,-.08,-1.}, .18, {.86,-.34,-.34}), {.19,.10,.65,.08,.10,.0,.05}, .7, 2., 4., EDo::Wipe),
			S(Free, H(EFrame::Work, {14.,-10.,4.}, {-.30,.95,-.08}, {-.20,-.08,-1.}, .30), {.0,.04,-.50,-.04,.32}, .8, 2., 5.),
			S(M(Flat), H(EFrame::Work, {-4.,11.,2.6}, {-.34,.93,-.08}, {0.,-.08,-1.}, .18, {.86,-.34,-.34}), {.23,-.06,-.30,.10,-.05,.0,.06}, .7, 1.6, 3.2, EDo::Wipe),
			S(M(Flat), Thing(EFrame::Work, {12.,-2.,9.}, {-.4,.9,0.}, {0.,0.,1.}, .3), {.10,.0,.30,.16,.0}, .7, .8, 1.4, EDo::Shake, 0, .5),
		};
		static const FHand GlassHeld = Thing(EFrame::Chest, {-6.,28.,-30.}, {.80,-.60,0.}, {.18,.12,.97}, .52, {-.76,-.30,-.58});
		static const FHand ClothRound = H(EFrame::Chest, {5.,28.5,-19.}, {-.80,.55,-.25}, {-.55,-.50,-.66}, .45, {.82,-.25,-.50});
		static const FStep PolishGlass[] = {
			S(GlassHeld, ClothRound, {.03,.0,.40,.20,-.05}, .8, 3.5, 7., EDo::Polish),
			S(Thing(EFrame::Chest, {-9.,33.,-2.}, {.80,-.60,0.}, {.10,.25,.96}, .52, {-.78,-.12,-.60}), H(EFrame::Work, {14.,-10.,5.}, {-.30,.95,-.08}, {-.20,-.08,-1.}, .30), {-.03,-.02,-.35,-.10,-.14}, .9, 1.4, 2.6),
			S(GlassHeld, ClothRound, {.02,.04,-.45,.02,.30}, .8, 3., 6., EDo::Polish),
		};
		static const FHand ByGlass = H(EFrame::Work, {-13.,1.,6.}, {.40,.90,.0}, {.92,-.38,0.}, .5, {-.80,-.30,-.50});
		static const FHand Tilted{EFrame::Rest, {-9.,3.,13.}, {-.42,.20,-.88}, {-.62,-.78,.10}, .62, EPoint::Tip, {.86,-.20,.45}};
		static const FStep PourDrink[] = {
			S(ByGlass, OnRest, {.10,.05,.35,.12,.12}, .85, .3, .6, EDo::Still, TakeR),
			S(ByGlass, Thing(EFrame::Work, {13.,3.,12.}, {-.80,-.60,0.}, {-.42,.02,.90}, .62, {.86,-.10,.60}), {.10,-.03,.10,.18,-.08}, 1., 3., 4.2, EDo::Pour),
			S(ByGlass, OnRest, {.10,.05,.35,.10,.12}, 1., .3, .6, EDo::Still, PutR),
			S(H(EFrame::Work, {-10.5,-1.,6.}, {.40,.90,.0}, {.92,-.38,0.}, .5, {-.80,-.30,-.50}), Free, {.12,-.02,-.30,.12,-.10}, .8, .8, 1.6),
			S(M(Flat), Flat, {.06,.0,.40,-.04,.10}, .8, 3., 7.),
		};
		static const FStep Serve[] = {
			S(M(Flat), OnRest, {.10,.06,.45,.14,.16}, .8, .3, .6, EDo::Still, TakeR),
			S(M(Flat), Thing(EFrame::Work, {1.,14.,.2}, {-.60,-.80,0.}, {0.,0.,1.}, .5, {.70,-.40,-.60}), {.24,-.03,.10,.02,.0,.0,.06}, 1.05, .5, .9),
			S(M(Flat), OnRest, {.12,.05,.45,.10,.12}, .9, .3, .5, EDo::Still, PutR, .9),
			S(M(FlatWide), FlatWide, {.12,.0,-.25,-.10,.0}, .8, 3., 7.),
		};
		static const FStep HandOver[] = { // out across the counter, and let go of
			S(M(Flat), OnRest, {.10,.06,.45,.14,.16}, .8, .25, .5, EDo::Still, TakeR),
			S(M(Flat), Thing(EFrame::Work, {-1.,25.,.2}, {-.60,-.80,0.}, {0.,0.,1.}, .5, {.70,-.40,-.60}), {.34,-.03,.10,-.02,.0,.0,.08}, 1.0, .25, .5, EDo::Still, StowR),
			S(M(FlatWide), FlatWide, {.12,.0,-.25,-.12,.0}, .8, 3., 6., EDo::Speak),
		};
		static const FStep Till[] = {
			S(H(EFrame::Work, {-12.,2.,3.}, {.20,.95,-.20}, {0.,-.20,-.98}, .30), H(EFrame::Work, {7.,4.,5.}, {-.16,.90,-.42}, {0.,-.42,-.90}, .34), {.09,.0,.25,.18,-.04}, .7, 2., 5., EDo::Type),
			S(M(Flat), H(EFrame::Work, {9.,7.,9.}, {-.16,.90,-.42}, {0.,-.42,-.90}, .34), {.08,.0,-.35,.16,.0}, .7, 1.2, 2.4, EDo::Press),
			S(M(Flat), Flat, {.05,.0,.40,-.06,.08}, .8, 2., 5.),
		};
		static const FHand SetDown = Thing(EFrame::Work, {20.,8.,.2}, {-.87,-.50,0.}, {0.,0.,1.}, .5);
		static const FStep Stock[] = {
			S(M(Flat), OnRest, {.12,.06,.45,.14,.16}, .75, .3, .6, EDo::Still, TakeR),
			S(Free, Thing(EFrame::Chest, {4.,28.,-24.}, {-.80,-.60,0.}, {.05,.05,1.}, .5), {.02,.0,.20,.22,.0}, .8, 1.6, 3.2),
			S(M(Flat), SetDown, {.17,.10,.60,.12,.18,.0,.05}, .85, .3, .5),
			S(M(Flat), OnRest, {.12,.06,.45,.12,.14}, .75, .3, .5, EDo::Still, PutR),
			S(M(Flat), H(EFrame::Work, {13.,-3.,12.}, {-.20,.90,-.35}, {-.30,-.35,-.88}, .55), {.12,.05,-.30,.14,.12}, .7, 1.5, 3., EDo::Fit),
			S(M(OnHip), Free, {.0,.03,-.55,.02,.26}, .8, 2., 5.),
		};
		static const FStep StaffLean[] = {
			S(M(FlatWide), FlatWide, {.15,.0,-.15,-.14,.12}, .9, 5., 11.),
			S(M(FlatWide), OnHip, {.05,.05,.65,-.05,.30}, .9, 4., 9.),
			S(M(FoldUnder), FoldOver, {-.03,.0,-.50,-.03,-.26}, 1., 5., 10.),
		};

		// ------------------------------------------------------------------ serving at tables
		// (On the left hand throughout, so that one act runs into the next. What stands on it: SpaceDailyProps.)
		static const FHand TrayUp = Thing(EFrame::Chest, {-16.,17.,3.}, {.60,.80,0.}, {0.,0.,1.}, .10, {-.40,.10,-.90});
		static const FHand TrayFront = Thing(EFrame::Chest, {1.,34.,-29.}, {.70,.70,0.}, {0.,-.02,1.}, .16, {-.72,-.55,-.42});
		static const FHand TraySteady = H(EFrame::Chest, {17.,30.,-32.}, {-.42,.90,.0}, {-.25,-.10,.96}, .30, {.72,-.55,-.42});
		static const FHand TrayLow = Thing(EFrame::Chest, {-17.,27.,-30.}, {.60,.80,0.}, {0.,0.,1.}, .14, {-.70,-.50,-.50});
		static const FHand TrayDown = Thing(EFrame::Rest, {0.,0.,0.}, {.50,.87,0.}, {0.,0.,1.}, .14, {-.75,-.50,-.42});
		static const FHand TrayEdge = H(EFrame::Work, {18.,3.,3.}, {-.55,.83,-.05}, {-.80,-.50,.30}, .40, {.80,-.45,-.40});
		static const FStep TrayTake[] = {
			S(TrayDown, TrayEdge, {.20,.0,.0,.16,.0,.0,.04}, .9, .35, .6, EDo::Still, TakeL),
			S(TrayFront, TraySteady, {-.02,.0,.0,.10,.0}, .9, 20., 30.),
		};
		static const FStep TrayCarry[] = {
			S(TrayFront, TraySteady, {-.02,.0,.0,.08,.0}, .8, 9., 20.),
		};
		static const FStep TrayHigh[] = {
			S(TrayUp, Free, {-.01,.0,.0,.0,.08}, .9, 9., 20.),
			S(TrayUp, BackUnder, {-.01,.0,.0,-.02,.20}, .9, 9., 20.),
		};
		static const FStep TraySet[] = { // held on one hand at the table's edge while the other sets things down
			S(TrayLow, Thing(EFrame::Chest, {-18.5,34.,-29.2}, {-.96,.28,0.}, {0.,0.,1.}, .5, {.62,-.10,-.76}), {.03,-.10,-.20,.16,-.24}, .85, .25, .45, EDo::Still, GetR),
			S(TrayLow, OnRest, {.16,.06,.35,.16,.12,.0,.05}, .95, .3, .5, EDo::Still, PutR),
			S(TrayLow, Free, {.04,.0,-.35,.02,.10}, .8, 20., 30.),
		};
		static const FStep TraySetBowl[] = {
			S(TrayLow, Thing(EFrame::Chest, {-7.3,27.4,-29.2}, {-.87,.50,0.}, {0.,0.,1.}, .32, {.70,-.30,-.64}), {.03,-.06,-.20,.16,-.20}, .85, .25, .45, EDo::Still, GetR),
			S(TrayLow, OnRest, {.17,.06,.35,.16,.05,.0,.05}, 1., .3, .5, EDo::Still, PutR),
			S(TrayLow, OpenLow, {.06,.0,-.35,-.06,.10}, .8, .9, 1.4, EDo::Speak),
			S(TrayLow, Free, {.02,.0,-.45,-.04,.10}, .8, 20., 30.),
		};
		static const FStep TrayUnder[] = { // an empty tray against the side on the way back
			// (Its face against the hip and the flat of the hand on its back. The other way about the fingers came out through the middle of it.)
			S(Thing(EFrame::Hip, {-22.,3.,-5.}, {0.,.62,-.78}, {1.,0.,.06}, .16, {-.5,-.86,0.}), Free, {.0,.0,.30,.0,.10}, .8, 9., 20.),
		};
		static const FStep TrayBack[] = {
			S(TrayDown, TrayEdge, {.20,.0,.0,.16,.0,.0,.04}, 1., .3, .5, EDo::Still, PutL),
			S(M(FlatWide), FlatWide, {.13,.0,.25,-.12,-.20}, .9, 3.5, 6.),
			S(M(FlatWide), OnHip, {.05,.05,.65,-.05,.30}, .9, 20., 30.),
		};
		static const FStep TrayAside[] = { // beside what stands ready there for the next table
			S(TrayDown, Free, {.12,-.42,.10,.16,-.25,.0,.02}, 1.05, .3, .5, EDo::Still, PutL),
			S(M(FlatWide), FlatWide, {.13,.0,.25,-.12,-.20}, .9, 3.5, 6.),
			S(M(FlatWide), OnHip, {.05,.05,.65,-.05,.30}, .9, 20., 30.),
		};
		static const FHand PlateFront = Thing(EFrame::Chest, {15.,33.,-25.}, {-.5,.85,0.}, {0.,-.03,1.}, .2, {.62,-.60,-.50});
		static const FHand PlateDown = Thing(EFrame::Rest, {0.,0.,0.}, {-.45,.89,0.}, {0.,0.,1.}, .2, {.75,-.50,-.42});
		static const FStep PlateTake[] = {
			S(M(PlateDown), PlateDown, {.20,.0,.0,.18,.0,.0,.05}, .9, .3, .5, EDo::Still, TakeR|TakeL),
			S(M(PlateFront), PlateFront, {-.01,.0,.0,.06,.0}, .9, 20., 30.),
		};
		static const FStep PlateCarry[] = {
			S(M(PlateFront), PlateFront, {-.01,.0,.0,.04,.0}, .8, 9., 20.),
		};
		static const FStep PlateSet[] = {
			S(M(PlateFront), PlateDown, {.17,-.04,.30,.16,.12,.0,.05}, 1., .3, .5, EDo::Still, PutR),
			S(M(PlateDown), Free, {.18,.06,-.20,.16,-.12,.0,.05}, 1., .3, .5, EDo::Still, PutL),
			S(M(OpenLow), Steeple, {.06,.0,.0,-.06,.10}, .8, 1., 1.6),
			S(Free, Free, {.0,.0,-.45,-.03,.15}, .8, 20., 30.),
		};

		// ------------------------------------------------------------------ work at a panel, a machine, a wall
		// The middle of the job is on the face of it, at the height of the breastbone: +Y goes into it.
		static const FHand Brace = H(EFrame::Work, {20.,-1.6,8.}, {-.16,.18,.97}, {0.,1.,-.10}, .10, {.80,-.30,-.52});
		static const FHand BraceLow = H(EFrame::Work, {19.,-1.6,-16.}, {-.40,.18,.90}, {0.,1.,-.10}, .14, {.80,-.40,-.44});
		static const FHand AtScrew = Tip(EFrame::Work, {4.,-.4,2.}, {-.12,.80,-.56}, {-1.,-.12,.0}, .86, {.76,-.40,-.52});
		static const FStep PanelDriver[] = {
			S(M(Brace), AtScrew, {.10,-.02,.30,.06,.0}, .8, 2.5, 5., EDo::Turn),
			S(M(BraceLow), Tip(EFrame::Work, {10.,-.4,-13.}, {-.12,.80,-.56}, {-1.,-.12,.0}, .86, {.76,-.40,-.52}), {.12,.02,-.40,.22,.05,.0,.02}, .8, 2.5, 5., EDo::Turn),
			S(M(H(EFrame::Work, {6.,-2.2,3.}, {-.55,.30,.78}, {-.20,.96,-.10}, .45)), H(EFrame::Chest, {17.,25.,-30.}, {-.40,.86,.25}, {-.90,-.30,0.}, .86), {.14,-.06,.45,.02,-.06}, .8, 1.5, 3., EDo::Fit, 0, .8, EWhen::Any, true),
			S(Free, H(EFrame::Chest, {19.,20.,-34.}, {-.30,.90,.10}, {-.95,-.20,0.}, .86), {-.02,.03,-.55,-.05,.10}, .8, 1.6, 3.4),
		};
		static const FStep PanelWrench[] = {
			S(M(Brace), Tip(EFrame::Work, {-3.,-2.,-4.}, {-.70,.62,-.20}, {-.62,-.40,-.66}, .88, {.74,-.46,-.50}), {.13,-.03,.35,.08,.0,.0,.0}, .85, 3.5, 6.5, EDo::Ratchet),
			S(M(BraceLow), Tip(EFrame::Work, {-9.,-2.,-16.}, {-.70,.62,-.20}, {-.62,-.40,-.66}, .88, {.74,-.46,-.50}), {.16,.02,-.35,.22,-.05,.0,.03}, .85, 3., 6., EDo::Ratchet),
			S(M(H(EFrame::Work, {4.,-2.2,1.}, {-.45,.30,.83}, {-.20,.96,-.10}, .40)), H(EFrame::Hip, {21.,8.,-8.}, {-.10,.60,-.78}, {-1.,0.,0.}, .88, {.3,-.95,0.}), {.16,-.05,.45,.04,-.04,.0,.0}, .8, 1.6, 3., EDo::Fit, 0, .8, EWhen::Any, true),
			S(Free, H(EFrame::Hip, {21.,8.,-8.}, {-.10,.60,-.78}, {-1.,0.,0.}, .88, {.3,-.95,0.}), {-.03,.02,-.60,-.08,.0}, .8, 2., 4.),
			S(M(OnHip), H(EFrame::Hip, {21.,8.,-8.}, {-.10,.60,-.78}, {-1.,0.,0.}, .88, {.3,-.95,0.}), {-.03,-.02,.60,-.02,.24}, .9, 2., 4., EDo::Still, 0, .5),
		};
		static const FHand Key = H(EFrame::Work, {6.,-8.,4.}, {-.12,.93,.32}, {-.15,.20,-.96}, .46, {.78,-.36,-.52});
		static const FStep PanelPress[] = {
			S(Free, Key, {.05,-.02,.35,.05,.0}, .75, 2., 4.5, EDo::Press),
			S(M(BraceLow), Key, {.10,.0,-.40,.06,.0}, .75, 2., 4., EDo::Press),
			S(M(Key), Key, {.06,.0,.10,.05,.0}, .75, 2., 4.5, EDo::Type),
			S(Free, Free, {.0,.03,-.55,-.05,.08}, .8, 2., 4.),
			S(M(FoldUnder), AtChin, {-.01,.0,.50,.0,.0,.05}, .9, 2.5, 5., EDo::Still, 0, .6),
		};
		static const FStep PanelScan[] = {
			S(Free, H(EFrame::Work, {11.,-18.,4.}, {-.12,.99,.04}, {-1.,-.12,0.}, .72, {.72,-.36,-.60}), {.04,-.02,.35,.04,.0}, .8, 3.5, 7., EDo::Scan),
			S(M(Brace), H(EFrame::Work, {14.,-15.,-18.}, {-.16,.96,-.22}, {-1.,-.14,0.}, .72, {.80,-.40,-.50}), {.12,-.06,-.40,.22,-.03,.0,.12}, .85, 3., 6., EDo::Scan),
			S(Free, H(EFrame::Chest, {6.,27.,-19.}, {-.42,.86,.25}, {-.90,-.42,0.}, .72), {.02,.0,-.50,.28,.0}, .8, 2., 4.),
		};
		static const FStep PanelWeld[] = {
			S(M(H(EFrame::Mouth, {3.,17.,7.}, {-.50,.10,.86}, {.10,.98,0.}, .20, {.80,.10,-.58})), Tip(EFrame::Work, {6.,-1.,-4.}, {-.42,.86,-.24}, {-.86,-.48,-.10}, .84, {.76,-.36,-.54}), {.16,-.03,.15,.14,.05}, .9, 4., 9., EDo::Weld),
			S(Free, H(EFrame::Chest, {17.,26.,-30.}, {-.25,.92,-.10}, {-.95,-.25,0.}, .84), {.18,.0,-.35,.02,-.05}, .8, 1.4, 2.8),
			S(M(H(EFrame::Work, {9.,-2.2,3.}, {-.35,.30,.88}, {-.20,.96,-.10}, .30)), H(EFrame::Chest, {18.,24.,-32.}, {-.25,.92,-.10}, {-.95,-.25,0.}, .84), {.16,-.05,.40,.02,-.06}, .8, 1.2, 2.4, EDo::Brush, 0, .7, EWhen::Any, true),
		};
		static const FStep PanelLamp[] = {
			S(M(Brace), H(EFrame::Mouth, {13.,10.,10.}, {-.35,.90,-.10}, {-.92,-.38,0.}, .84, {.55,.50,-.67}), {.16,-.03,.35,.12,.0,.0,.0}, .9, 3., 6., EDo::Scan),
			S(M(BraceLow), H(EFrame::Chest, {15.,30.,-10.}, {-.35,.85,-.36}, {-.92,-.38,0.}, .84, {.86,-.05,-.46}), {.26,.03,-.40,.28,.10,.10,.02}, 1., 3., 6., EDo::Scan),
			S(M(H(EFrame::Work, {6.,-2.2,0.}, {-.35,.30,.88}, {-.20,.96,-.10}, .40)), H(EFrame::Mouth, {13.,10.,10.}, {-.35,.90,-.10}, {-.92,-.38,0.}, .84, {.55,.50,-.67}), {.18,-.05,.30,.10,-.04,.0,.0}, .8, 1.6, 3.2, EDo::Fit, 0, .8, EWhen::Any, true),
		};
		static const FStep PanelList[] = {
			S(BoardUp, BoardWrite, {.03,-.02,.40,.34,-.06}, .8, 2.5, 5., EDo::Write),
			S(BoardUp, Free, {-.01,.02,-.45,-.06,.06}, .8, 2., 4.),
			S(BoardUp, H(EFrame::Work, {10.,-13.,6.}, {-.20,.94,.24}, {-.40,.10,-.90}, .62, {.72,-.40,-.56}), {.06,-.03,.40,.0,.05}, .8, 1.4, 2.8, EDo::Press),
			S(BoardUp, BoardWrite, {.04,-.02,-.30,.36,-.06}, .8, 1.4, 3., EDo::Write),
		};
		static const FStep PanelWipe[] = {
			S(M(Brace), H(EFrame::Work, {11.,-2.2,5.}, {-.30,.10,.95}, {0.,1.,-.05}, .15, {.78,-.36,-.50}), {.15,.0,.20,.02,.0}, .8, 3., 6., EDo::Scan),
			S(Free, H(EFrame::Work, {14.,-2.2,-9.}, {-.50,.10,.86}, {0.,1.,-.05}, .15, {.78,-.36,-.50}), {.20,-.04,-.40,.24,-.02,.0,.02}, .9, 2.5, 5., EDo::Scan),
			S(H(EFrame::Chest, {-4.,26.,-26.}, {.62,.74,.24}, {.40,-.30,.86}, .4), H(EFrame::Chest, {5.,27.,-24.}, {-.70,.62,-.30}, {-.40,-.20,-.88}, .4), {.02,.0,.45,.26,.0}, .8, 1.4, 2.8, EDo::Fit),
		};
		static const FStep PanelThink[] = {
			S(M(OnHip), AtChin, {.02,.0,.50,.02,.0,.05}, .9, 4., 8.),
			S(M(FoldUnder), FoldOver, {-.03,.0,-.55,-.03,.10}, 1., 4., 8.),
			S(M(OnHip), OnHip, {.10,.0,.20,.10,.0,.0,.04}, .9, 3., 6.),
			S(Free, H(EFrame::Work, {6.,-3.,8.}, {-.30,.40,.86}, {-.10,.92,-.38}, .34, {.78,-.36,-.50}), {.14,-.02,.35,.04,.0}, .9, 2., 4., EDo::Brush),
		};

		// ------------------------------------------------------------------ on the floor, one knee down
		// The middle of the job is a hand above the floor, ahead of the knee that is down: +Y ahead, +Z up.
		static const FHand OnKnee = H(EFrame::Work, {-25.,-10.,33.}, {.30,.86,-.40}, {.10,-.42,-.90}, .35, {-.80,-.30,-.50});
		static const FHand Palmed = H(EFrame::Work, {-10.,9.,3.}, {.35,.92,-.15}, {0.,-.15,-.99}, .14, {-.86,-.30,-.40});
		static const FStep FloorWrench[] = {
			S(Palmed, Tip(EFrame::Work, {0.,4.,2.}, {-.10,.80,-.60}, {-.05,-.60,-.80}, .88, {.80,-.46,-.30}), {.20,.03,.0,.02,.0}, .8, 3.6, 6.6, EDo::Ratchet),
			S(H(EFrame::Work, {-5.,4.,5.}, {.50,.72,-.48}, {.70,-.30,-.64}, .5, {-.86,-.30,-.40}), Tip(EFrame::Work, {2.,4.,2.}, {-.10,.80,-.60}, {-.05,-.60,-.80}, .88, {.80,-.46,-.30}), {.17,-.02,.0,.04,.0}, .8, 3., 5.6, EDo::Ratchet),
			S(OnKnee, H(EFrame::Work, {11.,-6.,12.}, {-.40,.76,-.50}, {-.80,-.40,-.30}, .88), {-.26,.0,.0,-.16,.10}, .9, 2., 4.),
			S(H(EFrame::Work, {-3.,6.,3.}, {.42,.72,-.54}, {.50,-.40,-.76}, .45, {-.86,-.30,-.40}), H(EFrame::Work, {15.,-8.,8.}, {-.30,.80,-.50}, {-.85,-.40,-.20}, .88), {.18,-.05,.0,.02,-.06}, .8, 1.6, 3., EDo::Fit, 0, .8, EWhen::Any, true),
		};
		static const FStep FloorFit[] = {
			S(H(EFrame::Work, {-6.,3.,5.}, {.50,.66,-.56}, {.62,-.36,-.70}, .55, {-.86,-.30,-.40}), H(EFrame::Work, {6.,3.,5.}, {-.50,.66,-.56}, {-.62,-.36,-.70}, .55, {.86,-.30,-.40}), {.17,.0,.0,.03,.0}, .8, 3., 6., EDo::Fit),
			S(H(EFrame::Work, {-6.,-2.,16.}, {.60,.70,.10}, {.76,-.30,-.40}, .55, {-.86,-.30,-.40}), H(EFrame::Work, {5.,-2.,17.}, {-.60,.70,.10}, {-.76,-.30,-.40}, .55, {.86,-.30,-.40}), {-.12,.0,.0,.06,.0}, .8, 2.5, 5., EDo::Fit),
			S(Palmed, H(EFrame::Work, {13.,14.,4.}, {-.12,.90,-.40}, {-.30,-.40,-.86}, .45, {.80,-.40,-.40}), {.22,.08,.0,-.05,.10}, .85, 1.4, 3., EDo::Press),
			S(OnKnee, H(EFrame::Work, {12.,-7.,13.}, {-.30,.80,-.40}, {-.60,-.40,-.60}, .35), {-.26,.02,.0,-.18,.14}, .9, 2., 4.),
		};
		static const FStep FloorWeld[] = {
			S(H(EFrame::Mouth, {-3.,17.,2.}, {.50,.10,.86}, {-.10,.98,0.}, .20, {-.80,.10,-.58}), Tip(EFrame::Work, {0.,5.,1.}, {-.40,.74,-.54}, {-.86,-.44,-.20}, .84, {.80,-.46,-.36}), {-.02,.0,.0,.14,.04}, .9, 4., 9., EDo::Weld),
			S(OnKnee, H(EFrame::Work, {13.,-5.,16.}, {-.25,.86,-.40}, {-.92,-.30,0.}, .84), {.08,.0,.0,.02,-.04}, .8, 1.5, 3.),
			S(H(EFrame::Work, {-5.,6.,3.}, {.35,.76,-.54}, {.30,-.50,-.80}, .30, {-.86,-.30,-.40}), H(EFrame::Work, {14.,-6.,15.}, {-.25,.86,-.40}, {-.92,-.30,0.}, .84), {.20,-.04,.0,-.02,-.04}, .8, 1.4, 2.6, EDo::Brush, 0, .7, EWhen::Any, true),
		};
		static const FStep FloorScan[] = {
			S(OnKnee, H(EFrame::Work, {5.,-3.,17.}, {-.10,.80,-.58}, {-1.,-.10,0.}, .72, {.72,-.52,-.40}), {.0,.0,.0,.06,.0}, .8, 3.5, 7., EDo::Scan),
			S(Palmed, H(EFrame::Work, {9.,4.,14.}, {-.10,.80,-.58}, {-1.,-.10,0.}, .72, {.72,-.52,-.40}), {.21,.06,.0,-.04,.10}, .85, 3., 6., EDo::Scan),
			S(OnKnee, H(EFrame::Chest, {6.,27.,-19.}, {-.42,.86,.10}, {-.90,-.42,0.}, .72), {-.22,.0,.0,.12,.0}, .8, 2., 4.),
		};
		static const FStep FloorPad[] = {
			S(Thing(EFrame::Work, {-13.,-4.,46.}, {-1.,0.,0.}, {-.10,.50,-.86}, .20, {-.97,-.10,.10}), H(EFrame::Work, {-1.,-7.,50.}, {-.50,.72,-.46}, {-.20,-.50,-.84}, .40, {.84,-.36,-.40}), {-.22,-.03,.0,.12,-.10}, .8, 2.5, 5., EDo::Tap),
			S(Thing(EFrame::Work, {-13.,-4.,46.}, {-1.,0.,0.}, {-.10,.50,-.86}, .20, {-.97,-.10,.10}), H(EFrame::Work, {9.,6.,5.}, {-.20,.80,-.56}, {-.30,-.52,-.80}, .45, {.84,-.36,-.40}), {.05,.03,.0,.06,.06}, .85, 2., 4., EDo::Press),
			S(Thing(EFrame::Work, {-13.,-4.,46.}, {-1.,0.,0.}, {-.10,.50,-.86}, .20, {-.97,-.10,.10}), H(EFrame::Work, {15.,-7.,24.}, {-.30,.86,-.40}, {-.40,-.40,-.80}, .30, {.90,-.20,-.36}), {-.26,.0,.0,-.10,.20}, .8, 2., 4.),
		};
		static const FStep FloorBrush[] = {
			S(Palmed, H(EFrame::Work, {5.,8.,2.8}, {-.30,.90,-.20}, {0.,-.20,-.98}, .20, {.84,-.40,-.34}), {.21,.02,.0,.02,.0}, .8, 3., 6., EDo::Wipe),
			S(OnKnee, H(EFrame::Work, {12.,12.,2.8}, {.05,.95,-.20}, {0.,-.20,-.98}, .20, {.84,-.40,-.34}), {.10,.10,.0,.04,.08}, .8, 2., 4., EDo::Wipe),
			S(OnKnee, H(EFrame::Work, {13.,-9.,16.}, {-.30,.86,-.40}, {-.40,-.40,-.80}, .30), {-.24,.0,.0,-.14,.16}, .9, 1.8, 3.6),
		};
		static const FStep FloorLamp[] = {
			S(Palmed, H(EFrame::Mouth, {14.,9.,6.}, {-.30,.80,-.52}, {-.92,-.38,0.}, .84, {.55,.50,-.67}), {.21,.03,.0,.03,.04,.10}, .9, 3., 6., EDo::Scan),
			S(H(EFrame::Work, {-3.,8.,3.}, {.35,.80,-.50}, {.40,-.45,-.80}, .45, {-.86,-.30,-.40}), H(EFrame::Mouth, {14.,9.,6.}, {-.30,.80,-.52}, {-.92,-.38,0.}, .84, {.55,.50,-.67}), {.20,-.05,.0,.04,-.06}, .8, 2., 4., EDo::Fit, 0, .9, EWhen::Any, true),
			S(OnKnee, H(EFrame::Work, {12.,-6.,14.}, {-.30,.86,-.40}, {-.90,-.30,0.}, .84), {-.24,.0,.0,-.12,-.12}, .9, 1.8, 3.6),
		};
		static const FStep FloorBox[] = { // rummaging in a case, and holding something up to the light
			S(H(EFrame::Work, {-14.,3.,16.}, {.20,.84,-.50}, {.60,-.30,-.74}, .45, {-.86,-.30,-.40}), H(EFrame::Work, {4.,6.,9.}, {-.20,.62,-.76}, {-.40,-.60,-.70}, .50, {.84,-.40,-.34}), {.08,.02,.0,.10,.0}, .8, 2., 4.5, EDo::Stir),
			S(H(EFrame::Work, {-14.,3.,16.}, {.20,.84,-.50}, {.60,-.30,-.74}, .45, {-.86,-.30,-.40}), H(EFrame::Chest, {7.,28.,-9.}, {-.45,.50,.74}, {-.60,-.74,0.}, .60), {-.14,.0,.0,.02,.05}, .85, 1.6, 3., EDo::Fit),
			S(Palmed, H(EFrame::Work, {15.,-2.,3.}, {-.20,.88,-.42}, {-.20,-.42,-.88}, .40, {.84,-.40,-.34}), {.12,.10,.0,.06,.14}, .8, .8, 1.6),
		};

		// ------------------------------------------------------------------ about the place
		// The broom goes from the right hand near its top, across to the left lower down.
		static const FHand BroomTop = Thing(EFrame::Hip, {-15.,66.5,-90.}, {.98,.17,0.}, {.17,-.36,.92}, .86, {.97,-.05,-.24});
		static const FHand BroomLow = H(EFrame::Other, {1.5,-1.,99.}, {.62,-.78,.10}, {.78,.62,0.}, .86, {-.94,-.05,-.34});
		static const FStep Sweep[] = {
			S(BroomLow, BroomTop, {.16,.0,.20,.20,.0,.0,.12}, 1., 5., 10., EDo::Sweep),
			S(BroomLow, Thing(EFrame::Hip, {4.,60.5,-90.}, {.98,.17,0.}, {.03,-.31,.95}, .86, {.97,-.05,-.24}), {.12,.12,.50,.18,.10,.0,.08}, .9, 4., 8., EDo::Sweep),
			S(BroomLow, Thing(EFrame::Hip, {0.,34.,-90.}, {.98,.17,0.}, {.06,-.10,.99}, .86, {.97,-.05,-.24}), {.02,.04,-.50,-.06,.32}, 1., 2.5, 5.),
		};
		// On the shoulder, its head up behind.
		static const FStep BroomCarry[] = {
			S(Free, Thing(EFrame::Hip, {28.,-45.50,122.}, {1.00,0.04,-0.05}, {-0.06,0.61,-0.79}, .86, {.72,-.66,-.24}), {.0,-.02,-.35,.0,.04}, .9, 9., 20.),
			S(Free, Thing(EFrame::Hip, {28.6,-45.30,121.}, {1.00,0.04,-0.05}, {-0.06,0.60,-0.80}, .86, {.72,-.66,-.24}), {.0,-.01,-.45,-.04,.28}, .9, 4., 8.),
		};
		static const FStep CheckList[] = {
			S(BoardUp, BoardWrite, {.03,-.02,.45,.36,-.06}, .8, 2.5, 5.5, EDo::Write),
			S(BoardUp, Free, {-.02,.04,-.50,-.08,.40}, .8, 2., 4.),
			S(BoardUp, Free, {-.02,-.04,.35,-.06,-.36}, .8, 1.8, 3.6),
			S(BoardUp, H(EFrame::Chest, {15.,38.,-6.}, {.10,.98,.12}, {-.50,.10,-.86}, .62, {.72,-.40,-.56}), {.0,.02,.45,-.06,.10}, .8, 1.4, 2.8, EDo::Speak),
			S(M(H(EFrame::Hip, {21.,6.,-9.}, {-.05,.42,-.90}, {-1.,0.,0.}, .4, {.3,-.95,0.})), OnHip, {-.02,.0,-.55,-.05,.20}, .9, 3., 6., EDo::Still, 0, .0),
		};
		static const FStep CountCrates[] = {
			S(PadUp, H(EFrame::Chest, {14.,40.,-7.}, {.05,.98,.10}, {-.50,.10,-.86}, .62, {.72,-.40,-.56}), {.0,.02,.45,-.05,.06}, .8, 2., 4., EDo::Press),
			S(PadUp, PadTap, {.03,-.03,-.40,.32,-.08}, .75, 1.4, 3., EDo::Tap),
			S(PadLow, Free, {-.02,.03,.50,-.06,.36}, .8, 2., 4.),
			S(PadLow, H(EFrame::Chest, {20.,38.,-12.}, {.20,.95,.05}, {-.50,.10,-.86}, .62, {.72,-.40,-.56}), {.0,.06,-.50,-.02,.26}, .8, 1.6, 3.2, EDo::Press),
		};
		static const FHand CrateRest = Thing(EFrame::Rest, {0.,0.,0.}, {-1.,0.,0.}, {0.,0.,1.}, .16, {.80,-.50,-.30});
		static const FHand CrateHeld = Thing(EFrame::Chest, {0.,34.,-52.}, {-1.,0.,0.}, {0.,-.03,1.}, .16, {.80,-.50,-.30});
		static const FHand CrateSide = H(EFrame::Other, {-21.5,-3.,20.}, {-.06,-.80,-.60}, {1.,0.,0.}, .16, {-.80,-.50,-.30});
		static const FStep PadReport[] = {
			S(PadUp, Free, {.02,-.02,.45,.26,-.08}, .8, 2., 4.),
			S(PadLow, OpenLow, {.0,.02,-.40,-.05,.10}, .7, 1.6, 3.4, EDo::Speak),
			S(PadUp, PadTap, {.04,-.02,.30,.30,-.08}, .75, 1.4, 3., EDo::Tap),
		};

		// ------------------------------------------------------------------ sitting with nothing in front of them
		static const FStep BenchRest[] = {
			S(M(Lap), Lap, {-.02,.0,.0,-.02,.24}, .9, 6., 13.),
			S(M(LapMid), LapMid, {.10,.0,.0,.06,-.10}, .9, 5., 11.),
			S(M(Lap), Lap, {.0,.0,.0,-.04,-.34}, .9, 5., 10.),
			S(M(Lap), AtChin, {.12,.0,.0,.06,.10,.06}, 1., 3., 7., EDo::Still, 0, .6),
		};
		static const FHand PadLap = Thing(EFrame::Hip, {-3.,27.,22.}, {-1.,0.,0.}, {0.,.42,-.90}, .20, {-.70,-.55,-.45});
		static const FStep BenchPad[] = {
			S(PadLap, Lap, {.12,.0,.0,.28,-.04}, .8, 4., 9.),
			S(PadLap, H(EFrame::Hip, {7.,21.,27.}, {-.52,.66,-.52}, {-.20,-.60,-.78}, .40, {.84,-.36,-.40}), {.13,.0,.0,.30,-.04}, .7, 2., 5., EDo::Tap),
			S(PadLap, Lap, {-.02,.03,.0,-.05,.36}, .9, 3., 6.),
		};
		static const FStep BenchFlask[] = {
			S(M(Lap), FromSide, {.04,.10,.0,.14,.26}, .9, .25, .5, EDo::Still, GetR),
			S(M(Lap), CupChest, {.04,.0,.0,.06,.0}, .9, 1., 2.4),
			S(M(Lap), FlaskMouth, {.0,.0,.0,-.14,.0}, .85, 1.7, 2.8, EDo::Sip),
			S(M(LapMid), Thing(EFrame::Hip, {8.,25.,14.}, {-.80,-.60,0.}, {0.,0.,1.}, .6), {.10,.0,.0,.0,-.24}, .9, 4., 9.),
			S(M(Lap), FlaskMouth, {.0,.0,.0,-.14,.0}, .95, 1.4, 2.2, EDo::Sip),
			S(M(Lap), FromSide, {.04,.10,.0,.14,.26}, .9, .25, .5, EDo::Still, StowR, .6),
		};
		static const FHand Knees = H(EFrame::Hip, {4.,36.,17.}, {-.66,.55,-.50}, {-.50,-.45,-.74}, .40, {.86,-.05,-.50});
		static const FStep BenchLean[] = { // elbows on the knees
			S(M(Knees), Knees, {.42,.0,.0,-.20,.08}, 1.1, 6., 13.),
			S(M(Knees), Knees, {.44,.03,.0,.0,-.10}, 1.1, 5., 9.),
			S(M(Knees), AtChin, {.40,.0,.0,-.10,.14,.06}, 1., 4., 8., EDo::Still, 0, .7),
		};
		static const FStep BenchBack[] = {
			S(M(FoldUnder), FoldOver, {-.09,.0,.0,-.02,.0}, 1., 7., 15.),
			S(M(FoldUnder), FoldOver, {-.08,.02,.0,-.04,.34}, 1., 5., 10.),
			S(M(Lap), Lap, {-.09,.0,.0,-.08,-.26}, 1., 5., 10.),
		};
		static const FStep BenchRoll[] = {
			S(M(Lap), RollLow, {.06,.0,.0,.10,.0}, .7, 2., 5.),
			S(M(Lap), RollMouth, {.08,.0,.0,.06,.0}, .8, .5, .8, EDo::Bite),
			S(M(LapMid), Thing(EFrame::Hip, {7.,24.,17.}, {-.40,.50,.76}, {-.70,-.70,.10}, .46), {.05,.0,.0,-.03,.30}, .8, 3., 7.),
			S(M(Lap), RollMouth, {.08,.0,.0,.06,.0}, .8, .5, .8, EDo::Bite),
		};

		// ------------------------------------------------------------------ in talk, on their feet
		static const FStep TalkHands[] = {
			S(M(OpenLow), OpenLow, {.04,.0,.35,.0,.0}, .65, 1.6, 3.4, EDo::SpeakBoth, 0, 1., EWhen::Speaking),
			S(Free, OpenHigh, {.03,-.02,-.40,.0,.0}, .65, 1.4, 3., EDo::Speak, 0, 1., EWhen::Speaking),
			S(M(Steeple), Steeple, {.04,.0,.30,.03,.0}, .75, 1.6, 3.4, EDo::Speak, 0, .7, EWhen::Speaking),
			S(Free, Free, {.0,.0,.55,.02,.0,.05}, .8, 3., 6., EDo::Still, 0, 1., EWhen::Listening),
			S(M(FoldUnder), FoldOver, {-.02,.0,-.50,.02,.0,.06}, 1., 4., 9., EDo::Still, 0, .7, EWhen::Listening),
			S(M(Pocket), Pocket, {-.01,.0,.50,.02,.0,-.04}, .9, 4., 8., EDo::Still, 0, .6, EWhen::Listening),
		};
		static const FStep TalkOne[] = {
			S(Free, OpenLow, {.03,.0,.50,.0,.0}, .65, 1.6, 3.6, EDo::Speak, 0, 1., EWhen::Speaking),
			S(M(OnHip), OpenHigh, {.02,.0,-.45,-.02,.0}, .7, 1.6, 3.2, EDo::Speak, 0, .8, EWhen::Speaking),
			S(M(OnHip), Free, {-.01,.0,-.55,.02,.0,.05}, .8, 3., 7., EDo::Still, 0, 1., EWhen::Listening),
			S(Free, OnHip, {-.01,.0,.60,.03,.0,-.05}, .8, 3., 7., EDo::Still, 0, .8, EWhen::Listening),
			S(Free, AtChin, {.01,.0,.40,.05,.0,.07}, .9, 2.5, 5., EDo::Still, 0, .5, EWhen::Listening),
		};
		static const FStep TalkPocket[] = {
			S(M(Pocket), OpenLow, {.03,.02,.50,.0,.0}, .65, 1.6, 3.6, EDo::Speak, 0, 1., EWhen::Speaking),
			S(M(Pocket), OpenHigh, {.02,-.02,-.45,-.02,.0}, .7, 1.4, 3., EDo::Speak, 0, .7, EWhen::Speaking),
			S(M(Pocket), Pocket, {.0,.0,-.55,.03,.0,.06}, .9, 4., 9., EDo::Still, 0, 1., EWhen::Listening),
			S(M(Pocket), Free, {.0,.0,.50,.02,.0,-.05}, .8, 3., 7., EDo::Still, 0, .8, EWhen::Listening),
		};
		static const FStep TalkCrossed[] = {
			S(M(FoldUnder), FoldOver, {-.02,.0,.50,.03,.0,.05}, 1., 5., 10., EDo::Still, 0, 1., EWhen::Listening),
			S(M(FoldUnder), OpenHigh, {.02,.0,-.40,-.02,.0}, .75, 1.6, 3.2, EDo::Speak, 0, 1., EWhen::Speaking),
			S(M(FoldUnder), AtChin, {.0,.0,-.45,.06,.0,-.05}, .9, 3., 6., EDo::Still, 0, .7, EWhen::Listening),
			S(M(OpenLow), OpenLow, {.03,.0,.35,.0,.0}, .7, 1.4, 3., EDo::SpeakBoth, 0, .5, EWhen::Speaking),
		};
		static const FStep TalkHip[] = {
			S(M(OnHip), OpenLow, {.02,.0,.55,-.01,.0}, .7, 1.6, 3.4, EDo::Speak, 0, 1., EWhen::Speaking),
			S(M(OnHip), OnHip, {-.02,.0,-.45,.02,.0,.05}, .9, 4., 8., EDo::Still, 0, 1., EWhen::Listening),
			S(M(OnHip), Free, {-.01,.0,.60,.03,.0,-.06}, .8, 3., 7., EDo::Still, 0, .8, EWhen::Listening),
		};
		static const FStep TalkCup[] = {
			S(M(OpenLow), CupChest, {.03,.0,.50,.0,.0}, .7, 1.6, 3.6, EDo::Speak, 0, 1., EWhen::Speaking, true),
			S(Free, CupChest, {.0,.0,-.55,.02,.0,.05}, .8, 3., 7., EDo::Still, 0, 1., EWhen::Listening),
			S(Free, CupMouth, {-.02,.0,-.40,-.06,.0}, .9, 1.6, 2.4, EDo::Sip, 0, .7, EWhen::Listening),
			S(M(Pocket), CupLow, {.0,.0,.55,.02,.0,-.04}, .8, 4., 8., EDo::Still, 0, .8, EWhen::Listening),
		};

		#include "SpaceDailyActsMore.h"
	}

	template <int N> constexpr int Size(const FStep (&)[N]) { return N; }

	const FAct& ActOf(EAct Id)
	{
		using namespace Acts;
		const auto Make = [](EAct Name, const char* Words, std::uint8_t Postures, EItem R, EItem L, bool Shuffle, bool Mirrors, const FStep* Steps, int Count)
		{
			FAct Out;
			Out.Id = Name; Out.Words = Words; Out.Postures = Postures; Out.R = R; Out.L = L; Out.Shuffle = Shuffle; Out.Mirrors = Mirrors; Out.Steps = Steps; Out.Count = Count;
			return Out;
		};
		constexpr std::uint8_t Up = Standing, On = Standing|Walking;
		#define SPACE_ACT(Name, Words, Post, R, L, Shuffle, Mirrors) Make(EAct::Name, Words, Post, EItem::R, EItem::L, Shuffle, Mirrors, Acts::Name, Size(Acts::Name))
		static const FAct List[] = {
			SPACE_ACT(GunChest, "rifle across the chest, a hand on it", On, Gun, None, true, false),
			SPACE_ACT(GunChestLow, "rifle hung low across the front", On, Gun, None, true, false),
			SPACE_ACT(GunStacked, "rifle hanging, both hands on the stock", On, Gun, None, true, false),
			SPACE_ACT(GunDown, "rifle at the side, muzzle down", On, Gun, None, true, false),
			SPACE_ACT(GunDownBelt, "rifle at the side, a thumb in the belt", On, Gun, None, true, false),
			SPACE_ACT(GunShoulder, "rifle over the shoulder", On, Gun, None, true, false),
			SPACE_ACT(GunCradle, "rifle in the crook of the arm", On, Gun, None, true, false),
			SPACE_ACT(Pockets, "hands in their pockets", On, None, None, true, false),
			SPACE_ACT(PocketOne, "a hand in a pocket", On, None, None, true, true),
			SPACE_ACT(PocketJacket, "hands in the jacket", On, None, None, true, false),
			SPACE_ACT(BehindBack, "hands behind the back", On, None, None, true, true),
			SPACE_ACT(Hips, "hands on the hips", Up, None, None, true, true),
			SPACE_ACT(HipOne, "a hand on the hip", Up, None, None, true, true),
			SPACE_ACT(Crossed, "arms crossed", On, None, None, true, true),
			SPACE_ACT(HoldElbow, "holding an elbow", Up, None, None, true, true),
			SPACE_ACT(ReadPad, "reading a pad", On, None, Pad, true, false),
			SPACE_ACT(CallEar, "on a call", On, None, None, true, true),
			SPACE_ACT(SipCup, "drinking on their feet", On, Coffee, None, false, true),
			SPACE_ACT(SipFlask, "a swig from a flask", Up, Flask, None, false, true),
			SPACE_ACT(EatRoll, "eating a roll", On, Roll, None, false, true),
			SPACE_ACT(CarryBag, "carrying a bag", On, Bag, None, true, true),
			SPACE_ACT(CarryToolbox, "carrying a tool box", On, Toolbox, None, true, true),
			SPACE_ACT(CarryCup, "carrying a cup", On, Coffee, None, true, true),
			SPACE_ACT(Tidy, "straightening their clothes", Up, None, None, true, true),
			SPACE_ACT(Strap, "a hand on a strap", On, None, None, true, true),
			SPACE_ACT(Stretch, "easing their back", Up, None, None, false, true),
			SPACE_ACT(TableDrink, "a drink at the table", Seated, Mug, None, false, true),
			SPACE_ACT(TableFlask, "their own flask at the table", Seated, Flask, None, false, true),
			SPACE_ACT(TableBowl, "a bowl of noodles", Seated, Sticks, Bowl, false, false),
			SPACE_ACT(TablePlate, "a plate of food", Seated, Fork, Plate, false, false),
			SPACE_ACT(TableRoll, "a roll at the table", Seated, Roll, None, false, true),
			SPACE_ACT(TablePad, "a pad at the table", Seated, None, Pad, true, false),
			SPACE_ACT(TableTalk, "talk across the table", Seated, None, None, true, true),
			SPACE_ACT(TableTalkCup, "talk over a drink", Seated, Mug, None, false, true),
			SPACE_ACT(TableElbows, "elbows on the table", Seated, None, None, true, true),
			SPACE_ACT(TableWait, "waiting at the table", Seated, None, None, true, true),
			SPACE_ACT(BarLean, "leaning on the counter", Up, None, None, true, true),
			SPACE_ACT(BarDrink, "a drink at the counter", Up, Glass, None, false, true),
			SPACE_ACT(BarWait, "waiting at the counter", Up, None, None, true, true),
			SPACE_ACT(BarPoint, "choosing at the counter", Up, None, None, true, true),
			SPACE_ACT(BarTalk, "talk at the counter", Up, None, None, true, true),
			SPACE_ACT(Wipe, "wiping the counter", Up, Cloth, None, true, true),
			SPACE_ACT(PolishGlass, "polishing a glass", Up, Cloth, Glass, true, false),
			SPACE_ACT(PourDrink, "pouring", Up, Bottle, Glass, false, false),
			SPACE_ACT(Serve, "putting a drink out", Up, Mug, None, false, true),
			SPACE_ACT(HandOver, "handing a drink across", Up, Glass, None, false, true),
			SPACE_ACT(Till, "at the till", Up, None, None, true, true),
			SPACE_ACT(Stock, "setting out stock", Up, Tea, None, false, true),
			SPACE_ACT(StaffLean, "waiting for custom", Up, None, None, true, true),
			SPACE_ACT(LookAround, "looking about", On, None, None, true, true),
			SPACE_ACT(ThumbsBelt, "thumbs in the belt", On, None, None, true, true),
			SPACE_ACT(HandsFront, "hands clasped in front", On, None, None, true, true),
			SPACE_ACT(WristCheck, "a look at the wrist", On, None, None, true, false),
			SPACE_ACT(BagsTwo, "a bag in each hand", On, Bag, Bag, true, false),
			SPACE_ACT(BagFront, "a bag before them in both hands", On, Bag, None, true, false),
			SPACE_ACT(Wave, "a wave", On, None, None, false, true),
			SPACE_ACT(ShopLean, "leaning in to look", Up, None, None, true, true),
			SPACE_ACT(ShopThink, "making up their mind", Up, None, None, true, true),
			SPACE_ACT(ShopPoint, "pointing at the goods", Up, None, None, true, true),
			SPACE_ACT(ShopBag, "looking, a bag in hand", Up, Bag, None, true, true),
			SPACE_ACT(ShopPick, "taking up one of the goods", Up, Pack, None, false, true),
			SPACE_ACT(TrayTake, "taking up a tray", Up, None, Tray, false, false),
			SPACE_ACT(TrayCarry, "carrying a tray", On, None, Tray, true, false),
			SPACE_ACT(TrayHigh, "a tray at the shoulder", On, None, Tray, true, false),
			SPACE_ACT(TraySet, "setting a mug on a table", Up, Mug, Tray, false, false),
			SPACE_ACT(TraySetBowl, "setting a bowl on a table", Up, Bowl, Tray, false, false),
			SPACE_ACT(TrayUnder, "an empty tray", On, None, Tray, true, false),
			SPACE_ACT(TrayBack, "putting a tray back", Up, None, Tray, false, false),
			SPACE_ACT(TrayAside, "putting a tray aside", Up, None, Tray, false, false),
			SPACE_ACT(PlateTake, "taking up two plates", Up, Plate, Plate, false, false),
			SPACE_ACT(PlateCarry, "two plates", On, Plate, Plate, true, false),
			SPACE_ACT(PlateSet, "setting two plates down", Up, Plate, Plate, false, false),
			SPACE_ACT(PanelDriver, "a screw in a panel", Up, Driver, None, true, true),
			SPACE_ACT(PanelWrench, "a bolt on a machine", Up, Wrench, None, true, true),
			SPACE_ACT(PanelPress, "at the controls", Up, None, None, true, true),
			SPACE_ACT(PanelScan, "scanning a machine", Up, Scanner, None, true, true),
			SPACE_ACT(PanelWeld, "welding a seam", Up, Torch, None, false, false),
			SPACE_ACT(PanelLamp, "looking in with a lamp", Up, Lamp, None, true, true),
			SPACE_ACT(PanelList, "checking a list against it", Up, Stylus, Board, true, false),
			SPACE_ACT(PanelWipe, "wiping it down", Up, Cloth, None, true, true),
			SPACE_ACT(PanelThink, "thinking about it", Up, None, None, true, true),
			SPACE_ACT(FloorWrench, "a bolt in the floor", Kneeling, Wrench, None, true, false),
			SPACE_ACT(FloorFit, "fitting something in the floor", Kneeling, None, None, true, false),
			SPACE_ACT(FloorWeld, "welding at the floor", Kneeling, Torch, None, false, false),
			SPACE_ACT(FloorScan, "scanning at the floor", Kneeling, Scanner, None, true, false),
			SPACE_ACT(FloorPad, "a pad on the knee", Kneeling, None, Pad, true, false),
			SPACE_ACT(FloorBrush, "cleaning the floor", Kneeling, Cloth, None, true, false),
			SPACE_ACT(FloorLamp, "a lamp in the hatch", Kneeling, Lamp, None, true, false),
			SPACE_ACT(FloorBox, "looking through a tool box", Kneeling, None, None, false, false),
			SPACE_ACT(Sweep, "sweeping", Up, Broom, None, true, false),
			SPACE_ACT(CheckList, "checking a list", On, Stylus, Board, true, false),
			SPACE_ACT(CountCrates, "counting what is there", Up, None, Pad, true, false),
			SPACE_ACT(PadReport, "going over a report", Up, None, Pad, true, false),
			SPACE_ACT(BenchRest, "sitting", Seated, None, None, true, true),
			SPACE_ACT(BenchPad, "reading on a bench", Seated, None, Pad, true, false),
			SPACE_ACT(BenchFlask, "a flask on a bench", Seated, Flask, None, false, true),
			SPACE_ACT(BenchLean, "elbows on the knees", Seated, None, None, true, true),
			SPACE_ACT(BenchBack, "leaning back", Seated, None, None, true, true),
			SPACE_ACT(BenchRoll, "a roll on a bench", Seated, Roll, None, false, true),
			SPACE_ACT(TalkHands, "talking with their hands", On, None, None, true, true),
			SPACE_ACT(TalkOne, "talking, a hand on the hip", On, None, None, true, true),
			SPACE_ACT(TalkPocket, "talking, a hand in a pocket", On, None, None, true, true),
			SPACE_ACT(TalkCrossed, "talking, arms crossed", Up, None, None, true, true),
			SPACE_ACT(TalkHip, "talking, hands on the hips", Up, None, None, true, true),
			SPACE_ACT(TalkCup, "talking over a cup", On, Coffee, None, true, true),
			SPACE_ACT(BroomCarry, "a broom on the shoulder", On, Broom, None, true, false),
			Make(EAct::BarMug, "a mug at the counter", Up, EItem::Mug, EItem::None, false, true, Acts::BarDrink, Size(Acts::BarDrink)),
			Make(EAct::BarTea, "tea at the counter", Up, EItem::Tea, EItem::None, false, true, Acts::BarDrink, Size(Acts::BarDrink)),
			Make(EAct::TableTea, "tea at the table", Seated, EItem::Tea, EItem::None, false, true, Acts::TableDrink, Size(Acts::TableDrink)),
			Make(EAct::TableGlass, "a glass at the table", Seated, EItem::Glass, EItem::None, false, true, Acts::TableTalkCup, Size(Acts::TableTalkCup)),
			SPACE_ACT(TableCoffee, "their own cup at the table", Seated, Coffee, None, false, true),
			SPACE_ACT(ShiftBag, "a bag from hand to hand", Up, Bag, None, false, true),
			SPACE_ACT(ShiftToolbox, "a tool box from hand to hand", Up, Toolbox, None, false, true),
			SPACE_ACT(RestBag, "a bag stood down for a moment", Up, Bag, None, false, true),
			SPACE_ACT(RestToolbox, "a tool box stood down for a moment", Up, Toolbox, None, false, true),
			SPACE_ACT(RainCollar, "collar held shut in the rain", On, None, None, true, true),
			SPACE_ACT(RainArm, "a hand over the brow in the rain", On, None, None, false, true),
			SPACE_ACT(RainHug, "arms wrapped, head down", On, None, None, true, true),
			SPACE_ACT(RainPalm, "a palm out for the rain", Up, None, None, false, true),
			SPACE_ACT(DustHands, "dust off the hands", On, None, None, false, true),
			SPACE_ACT(WipeBrow, "a wipe of the brow", On, None, None, false, true),
			SPACE_ACT(RollShoulder, "easing a shoulder", Up, None, None, false, true),
			SPACE_ACT(WarmHands, "warming their hands", On, None, None, false, true),
			SPACE_ACT(Yawn, "a yawn", On, None, None, false, true),
			SPACE_ACT(ScratchHead, "scratching their head", Up, None, None, false, true),
			SPACE_ACT(WatchSky, "a hand over the eyes, looking up", Up, None, None, true, true),
			SPACE_ACT(PointWay, "pointing the way", Up, None, None, false, true),
			SPACE_ACT(TextPad, "writing a message", On, None, Pad, false, false),
			SPACE_ACT(Pray, "a moment at the shrine", Up, None, None, false, false),
			SPACE_ACT(HandOnHeart, "a hand to the heart", On, None, None, false, true),
			SPACE_ACT(PanelGrind, "grinding a seam", Up, Grinder, None, true, false),
			SPACE_ACT(PanelShield, "welding behind a dark glass", Up, Torch, Shield, true, false),
			SPACE_ACT(PanelHeave, "their weight on a stuck bolt", Up, Wrench, None, true, false),
			SPACE_ACT(PanelPaint, "painting a panel", Up, Roller, None, true, true),
			SPACE_ACT(PanelBuff, "polishing a panel", Up, Cloth, None, true, true),
			SPACE_ACT(HoseCoil, "coiling a hose", Up, None, Hose, true, false),
			SPACE_ACT(Mop, "mopping", Up, Mop, None, true, false),
			SPACE_ACT(TallyWalk, "counting along a row", On, None, Pad, true, false),
			SPACE_ACT(CookPan, "at the pan", Up, Spatula, Pan, true, false),
			SPACE_ACT(Chop, "chopping", Up, Knife, None, true, false),
			SPACE_ACT(PolishRow, "polishing a row of glasses", Up, Cloth, Glass, false, false),
			SPACE_ACT(ShelfSort, "sorting goods into a row", Up, Pack, Pack, false, false),
			SPACE_ACT(RailLean, "both forearms on a rail", Leaning, None, None, true, true),
			SPACE_ACT(RailElbow, "an elbow on a rail", Leaning, None, None, true, true),
			SPACE_ACT(WallFoot, "a foot up against the wall", Leaning, None, None, true, true),
			SPACE_ACT(WallArms, "their back to a wall", Leaning, None, None, true, true),
			SPACE_ACT(SquatHeels, "down on their heels", Squatting, None, None, true, true),
			SPACE_ACT(SquatPad, "a pad, down on their heels", Squatting, None, Pad, true, false),
			SPACE_ACT(BenchEdge, "hands on the edge of a seat", Seated, None, None, true, true),
			SPACE_ACT(LedgeEdge, "sitting on the edge of something", Perched, None, None, true, true),
			SPACE_ACT(LedgeKnees, "sitting on it, elbows on their knees", Perched, None, None, true, true),
			SPACE_ACT(LedgeArms, "sitting on it, arms crossed", Perched, None, None, true, true),
			SPACE_ACT(LedgeRoll, "a roll, sitting on it", Perched, Roll, None, false, true),
			SPACE_ACT(LedgePad, "a pad, sitting on it", Perched, None, Pad, true, false),
			SPACE_ACT(StretchUp, "a long stretch", Up, None, None, false, true),
			SPACE_ACT(StretchTwist, "easing the hips", Up, None, None, false, true),
			SPACE_ACT(EatBox, "eating from a box", On, Sticks, Takeout, false, false),
			SPACE_ACT(Clasp, "a clasp of the forearm", Up, None, None, false, false),
			SPACE_ACT(ClaspBoth, "a clasp and a hand on the shoulder", Up, None, None, false, false),
			SPACE_ACT(GiveOut, "giving something", Up, Roll, None, false, false),
			SPACE_ACT(GiveTake, "being given something", Up, Roll, None, false, false),
			SPACE_ACT(ShowPad, "showing a pad", Up, None, Pad, true, false),
			SPACE_ACT(LookPad, "looking at somebody's pad", Up, None, None, true, false),
			SPACE_ACT(ArgueJab, "making their point", Up, None, None, true, true),
			SPACE_ACT(ArguePalms, "having none of it", Up, None, None, true, true),
			SPACE_ACT(LaughBelly, "bent over laughing", Up, None, None, false, true),
			SPACE_ACT(LaughBack, "head back laughing", Up, None, None, false, true),
			SPACE_ACT(KneelFriend, "down beside a friend", Kneeling, None, None, true, false),
			SPACE_ACT(NodTo, "a nod", Up|Squatting|Perched, None, None, false, false),
			SPACE_ACT(NodHand, "a nod and a hand", Up|Squatting|Perched, None, None, false, true),
			SPACE_ACT(Pardon, "a hand up, out of the way", Up, None, None, false, true),
			SPACE_ACT(BackOff, "both palms shown, backing off", On, None, None, false, false),
			SPACE_ACT(BackOffOne, "a hand out before them, backing off", On, None, None, false, true),
			Make(EAct::HoldMug, "up, the mug still in the hand", On, EItem::Mug, EItem::None, true, true, Acts::CarryCup, Size(Acts::CarryCup)),
			Make(EAct::HoldGlass, "up, the glass still in the hand", On, EItem::Glass, EItem::None, true, true, Acts::CarryCup, Size(Acts::CarryCup)),
			Make(EAct::HoldTea, "up, the tea still in the hand", On, EItem::Tea, EItem::None, true, true, Acts::CarryCup, Size(Acts::CarryCup)),
		};
		#undef SPACE_ACT
		static const auto Table = []
		{
			struct FTable { FAct Of[static_cast<int>(EAct::Count)]; } Out;
			for (const FAct& Each : List) { Out.Of[static_cast<int>(Each.Id)] = Each; }
			const auto At = [&Out](EAct Id) -> FAct& { return Out.Of[static_cast<int>(Id)]; };
			// Things that stand on the table or the counter until they are taken up.
			for (const EAct Id : {EAct::TableDrink, EAct::TableTalkCup, EAct::BarDrink, EAct::BarMug, EAct::BarTea, EAct::TableTea, EAct::TableGlass, EAct::TableCoffee}) { At(Id).RestR = true; At(Id).PlaceR = {12.5,2.,0.}; }
			// (Each kind of drink on a spot of its own: two stood one inside the other.)
			for (const EAct Id : {EAct::BarTea, EAct::TableTea}) { At(Id).PlaceR = {19.,9.,0.}; }
			for (const EAct Id : {EAct::BarDrink, EAct::TableGlass}) { At(Id).PlaceR = {10.,11.,0.}; }
			At(EAct::TableFlask).PlaceR = {13.,3.,0.};
			At(EAct::TableBowl).RestL = true; At(EAct::TableBowl).PlaceL = {-6.,-2.,0.};
			At(EAct::TablePlate).RestL = true; At(EAct::TablePlate).PlaceL = {-1.,1.,0.};
			At(EAct::PourDrink).RestR = true; At(EAct::PourDrink).PlaceR = {24.,8.,0.}; At(EAct::PourDrink).RestL = true; At(EAct::PourDrink).PlaceL = {-8.,3.,0.};
			At(EAct::Serve).RestR = true; At(EAct::Serve).PlaceR = {25.,-2.,0.};
			At(EAct::HandOver).RestR = true; At(EAct::HandOver).PlaceR = {22.,-1.,0.};
			At(EAct::Stock).RestR = true; At(EAct::Stock).PlaceR = {14.,-4.,0.};
			At(EAct::TraySet).PlaceR = {13.,6.,0.}; At(EAct::TraySetBowl).PlaceR = {-4.,7.,0.};
			At(EAct::TrayTake).RestL = true; At(EAct::TrayTake).PlaceL = At(EAct::TrayBack).PlaceL = {-2.,6.,0.};
			At(EAct::TrayAside).PlaceL = {-43.,0.,0.};
			At(EAct::PlateTake).RestL = At(EAct::PlateTake).RestR = true;
			At(EAct::PlateTake).PlaceR = At(EAct::PlateSet).PlaceR = {13.,4.,0.}; At(EAct::PlateTake).PlaceL = At(EAct::PlateSet).PlaceL = {-13.,4.,0.};
			for (const EAct Id : {EAct::RestBag, EAct::RestToolbox}) { At(Id).RestR = true; At(Id).PlaceR = {40.,12.,0.}; } // (clear of the knee they squat with, which is 29 to 33 out)
			At(EAct::PolishRow).RestL = true; At(EAct::PolishRow).PlaceL = {-19.,9.,0.};
			At(EAct::ShelfSort).PlaceR = {6.5,9.,0.}; At(EAct::ShelfSort).PlaceL = {-6.5,9.,0.};
			At(EAct::CookPan).Second = EItem::Hob; At(EAct::CookPan).PlaceSecond = {-5.,8.,0.};
			At(EAct::Chop).Second = EItem::Slab; At(EAct::Chop).PlaceSecond = {-3.,7.,0.};
			for (const EAct Id : {EAct::PanelGrind, EAct::PanelShield, EAct::PanelHeave, EAct::PanelPaint, EAct::PanelBuff}) { At(Id).Usual = {0.,50.,127.}; }
			for (const EAct Id : {EAct::CookPan, EAct::Chop, EAct::PolishRow, EAct::ShelfSort, EAct::ShopPick}) { At(Id).Usual = {0.,42.,98.}; }
			for (const EAct Id : {EAct::RailLean, EAct::RailElbow}) { At(Id).Usual = {0.,36.,104.}; }
			for (const EAct Id : {EAct::Clasp, EAct::ClaspBoth, EAct::GiveOut, EAct::GiveTake, EAct::ShowPad, EAct::LookPad}) { At(Id).Usual = {0.,52.,106.}; }
			return Out;
		}();
		const int At = static_cast<int>(Id);
		return Table.Of[At > 0 && At < static_cast<int>(EAct::Count) ? At : 0];
	}
}

#include "SpaceDailyTakes.h"
