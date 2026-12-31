// Second half: how dense is the cloud at this point, and how much of the sky's light reaches it?
// In: PlaceM, EyeM, Found (from cloud_weather), SunDir, LightM (length along a shadow ray, 0 on the view ray), parameters.
// Out: Extinction (per metre), CloudAlbedo, SkyOpen, Glow (light made here, per metre: lightning inside the cloud).
float Rad = max(length(PlaceM), 1.);
float Alt = Rad - SeaM;
float3 Up = PlaceM / Rad;
float3 Air = float3(Up.x * MapTurn.x + Up.y * MapTurn.y, Up.y * MapTurn.x - Up.x * MapTurn.y, Up.z);
float3 AirM = Air * Rad;
float FarM = length(PlaceM - EyeM);
float FarG = max(FarM, 2.4 * max(0., length(EyeM) - SeaM - 30000.));
float Cover = Found.r > 3.5 ? Found.r - 4. : Found.r > 1.5 ? Found.r - 2. : Found.r;
float Build = Found.g;
float Rain = Found.a;
Extinction = 0.;
SkyOpen = 1.;
// Where the clouds are ash, so are their ice and their anvils; white worlds stay as they are.
float3 IceTint = lerp(CloudTint, float3(1., 1., 1.), smoothstep(.3, .7, CloudTint.g));
CloudAlbedo = CloudTint;

// The one great storm nearest to the viewer (Hero: its middle, axes of the map; length = strength 0..1) is built on the distance from
// that middle, as the storms of Nubis are (Schneider 2022): x tower, y clear air round it, z rain, all 0..1.
float3 Great = float3(0., 0., 0.);
float2 GreatKm = float2(900., 900.); // along the wind, across it
float HeroK = length(Hero), HeadMelt = 0.;
// The shelf that a storm pushes along in front of its rain: how much of one there is here, and how far from the middle of the rain, km.
float2 Shelf = float2(0., 99.);
if (HeroK > .01)
{
    float3 Off = (Air - Hero / HeroK) * (SeaM / 1000.);
    float3 LeeH = normalize(cross(float3(0., 0., 1.), Hero) + 1.e-4), SideH = normalize(cross(Hero, LeeH));
    GreatKm = float2(dot(Off, LeeH), dot(Off, SideH));
    float AwayKm = length(Off);
    if (AwayKm < 160.)
    {
        // Above the foot the outline changes with height as well: no wall stands straight up.
        float4 Warp = SKY_VOLUME(ShapeMap, Air * ((SeaM + .25 * max(0., Alt - CloudBaseM)) / 29000.) + .13, 1.);
        float Climb = saturate((Alt - CloudBaseM) / max(1., CloudTopM * .84 - CloudBaseM));
        // One tower leads, broad at its foot and slimmer above, and leans with the wind aloft until its head spreads under the ice. Younger ones
        // stand in a line on its flank, each lower than the last. (One round trunk of eighteen kilometres looked like a block.)
        float2 Stand = GreatKm - float2(.76, .65) * (10. * Climb * sqrt(Climb));
        float TrunkKm = length(Stand) - lerp(8.6, 4.3 + 1.6 * Climb, smoothstep(.09, .37, Climb)) - 5. * smoothstep(.60, 1., Climb);
        float3 Young = float3(length(Stand - float2(-3.6, -8.4)), length(Stand - float2(-6.2, -14.)), length(Stand - float2(-8.6, -19.)))
            - float3(3.7, 2.9, 2.1) * sqrt(saturate(1. - Climb / float3(.74, .50, .30))) + 30. * max(0., Climb - float3(.74, .50, .30));
        TrunkKm = min(TrunkKm, min(Young.x, min(Young.y, Young.z)));
        // The outline is made of heads as well: drawn by the slow noise alone it was smooth like a hill.
        if (TowerForm > 0. && abs(TrunkKm) < 9.)
        {
            float4 Knobs = SKY_VOLUME(DetailMap, Air * (Rad / 13000.) + .27, 1.), Small = SKY_VOLUME(DetailMap, Air * (Rad / 4700.) + .61, 1.);
            TrunkKm -= TowerForm * smoothstep(.0, .12, Climb) * ((Knobs.b - .30) * 3.4 + (Small.b - .30) * 1.7);
        }
        float Round = AwayKm + (Warp.r - .5) * 9. + (Warp.g - .5) * 5.;
        Great.x = HeroK * smoothstep(2.7, -2.7, TrunkKm + (Warp.r - .5) * 6. + (Warp.g - .5) * 4.);
        // Near the ice it dissolves outwards into the plate that it feeds: ending sharply there it stood under it as a dark star.
        HeadMelt = max(smoothstep(.55, .86, Climb) * smoothstep(-5., 4., TrunkKm + (Warp.r - .5) * 6. + (Warp.g - .5) * 4.), .75 * smoothstep(.30, .47, Climb) * smoothstep(-.4, 1.9, TrunkKm + (Warp.r - .5) * 6. + (Warp.g - .5) * 4.));
        Great.y = HeroK * smoothstep(1., 5., TrunkKm + (Warp.r - .5) * 6. + (Warp.g - .5) * 4.) * smoothstep(70., 34., Round);
        // Rain falls through slower air: it trails behind its cloud, frays the further it falls, and its rim dries up on the way.
        float FallKm = max(0., CloudBaseM - Alt) * .001, FrayKm = 0.;
        if (FallKm > 0. && AwayKm < 20.)
        {
            float3 Lean = Air * SeaM + (LeeH * .95 - SideH * .85) * (FallKm * 1000.);
            float4 Fray = SKY_VOLUME(ShapeMap, Lean / 7300. + .29, 1.), Wisp = SKY_VOLUME(ShapeMap, Lean / 2300. + .57, 1.);
            FrayKm = smoothstep(0., .5, FallKm) * ((Fray.r - .5) * 5.5 + (Wisp.g - .5) * 2.6) + .7 * FallKm;
        }
        Great.z = HeroK * smoothstep(8.8, 3.4, length(GreatKm - float2(-1., 1.) + float2(.95, -.85) * FallKm) + (Warp.b - .5) * 5. + FrayKm);
        Shelf.y = length(GreatKm - float2(-1., 1.)) + (Warp.b - .5) * 2.4;
        Shelf.x = HeroK * smoothstep(-.30, .62, (GreatKm.x + 1. + (Warp.g - .5) * 9.) / max(.5, Shelf.y)) * smoothstep(14.5, 13., Shelf.y) * smoothstep(3.2, 7., Shelf.y);
    }
}
// How much of the storm form there is here: all of it round a great storm, in a hurricane, over a dusty world and from high up. Everywhere
// else stand the plain clouds; both are made of the same weather and the same great heads, so one passes into the other.
float Grand = 0.;
{
    float CycloneAt = length(Cyclone) > .01 ? length(Air - normalize(Cyclone)) * SeaM / (length(Cyclone) * 1.e6) : 9.;
    Grand = max(smoothstep(0., .3, HeroK) * smoothstep(118., 90., length(GreatKm)), smoothstep(1.45, 1.2, CycloneAt));
    Grand = max(Grand, max(step(.5, DustOn), smoothstep(16000., 48000., length(EyeM) - SeaM)));
}
// Noise finer than a pixel (or than the stride along the ray) only makes grain: fade to coarser mips.
float SeeM = max(max(FarM * PixelRad, lerp(6.75 + FarM * .0027, StrideM + FarM * StrideRad, Grand)), LightM * .22);
float Gloom = HeroK * smoothstep(17., 9., length(GreatKm)); // under its shield
float3 Drift = float3(-.62, .47, .21) * (AirTime * 6.);
float4 Broad = SKY_VOLUME(ShapeMap, AirM.yzx / 41300. + .37, clamp(log2(SeeM / 322.), 0., 5.));
float Base = CloudBaseM + (Broad.b - .5) * 520. - 160. * Rain;
float Flat = 1. - smoothstep(.12, .30, Build);
float Deep = smoothstep(.34, .92, Build);
float Thick = lerp(lerp(CloudFairM * .85, CloudFairM * .36, Flat), CloudTowerM, Deep);
// A cloud is tallest over its middle: heaps come to a dome, not to a cliff, and every tower stops at its own height.
float Heave = lerp(saturate((Broad.r - .22) * 1.9), 1.02 + .10 * (Broad.g - .5), Great.x);
Thick *= lerp(.42 + .74 * smoothstep(.18, .85, Cover), .8 + .3 * Cover, Flat);
Thick *= lerp(.72 + .5 * Heave, lerp(.38, 1.12, Heave), Deep) * lerp(1., lerp(.30, 1., smoothstep(.34, .90, Cover)), smoothstep(40000., 130000., FarG) * Grand * (1. - Great.x));
float RimFar = smoothstep(40000., 130000., FarG) * Grand * (1. - Great.x) * Deep;
if (RimFar > .01)
{
    float Wide = .5 * (SKY_CUBE(WeatherMap, Air, 5.2 + MapSoft).r + SKY_CUBE(WeatherMap, Air, 6.3 + MapSoft).r);
    Thick *= lerp(1., lerp(.24, 1., smoothstep(.22, .72, Wide + (Broad.r - .5) * .30)), RimFar);
}
// Heads flatten against the warm air above instead of being cut off by the end of the layer.
float RoomM = CloudTopM - Base - 250.;
Thick = Thick < RoomM * .6 ? Thick : RoomM * (1. - .4 * exp(-(Thick / RoomM - .6) / .4));
float Hn = (Alt - Base) / max(60., Thick);

// ---- The plain clouds (cloud_density.hlsl).
if (Grand < 1. && Hn > 0. && Hn < 1.2)
{
    float Lod = clamp(log2(SeeM / 92.), 0., 6.);
    float3 At = AirM + Drift;
    // Wind is faster aloft: heaps lean.
    float3 Lean = cross(float3(0., 0., 1.), Air) * (Hn * Thick * .28);
    float4 Shape = SKY_VOLUME(ShapeMap, (At - Lean) / 11800., Lod);
    // The higher up, the more only the big heads count: no crumbs floating over the tops.
    float Crown = smoothstep(.45, 1., Hn);
    float Lumps = lerp(.56, .74, Crown) * Shape.r + lerp(.29, .18, Crown) * Shape.g + lerp(.15, .08, Crown) * Shape.a;
    Lumps = saturate((Lumps - .20) / .58);
    // A great weather system is one thick sheet with rolling tops, and only here and there a tower stands out of it.
    float Sheet = smoothstep(.60, .86, Cover) * smoothstep(.36, .50, Build) * (1. - smoothstep(.78, .95, Build)) * smoothstep(.78, .52, Broad.g);
    Lumps = lerp(Lumps, .56 + .44 * Lumps, Sheet);
    // Flat foot at the condensation level, round heads. Decks stay full to the top.
    // The foot hangs in shallow pouches, some hundred metres across, so an underside is never one smooth sheet.
    float HangM = (1. - saturate((.6 * Shape.g + .4 * Shape.a - .25) * 2.)) * lerp(lerp(95., 190., Deep), 170., Flat);
    float Foot = smoothstep(0., lerp(lerp(.075, .02, Deep), .16, Flat), Hn - HangM / max(60., Thick));
    float HeadHeap = 1. - .84 * smoothstep(.15, 1.10, Hn) - .42 * smoothstep(.95, 1.17, Hn);
    float HeadDeck = 1. - smoothstep(.62, 1.05, Hn);
    float Anvil = smoothstep(.86, .97, Build);
    float HeadDeep = 1. - .74 * smoothstep(.04, 1., Hn) + Anvil * .55 * smoothstep(.72, .90, Hn) - 1.1 * smoothstep(1., 1.14, Hn);
    float Head = lerp(lerp(lerp(HeadHeap, HeadDeck, Flat), HeadDeep, Deep), HeadDeck, .8 * Sheet);
    // Never quite full: the noise always has its say, so a storm is made of heads and not of a slab.
    float Full = lerp(lerp(lerp(.80, .83, Flat), .84, Deep), .97, Sheet);
    float Bulge = (Broad.g - .5) * .30 * (1. - Flat);
    float Fill = saturate(min(Cover * 1.12, Full) + Bulge * Cover) * Foot * Head;
    float Mass = Lumps - (1. - Fill);
    // Noise lost to coarse mips still covers its share of the sky.
    float Blur = .20 * smoothstep(.5, 4.5, Lod);
    if (Mass > -Blur - .10)
    {
        float Rim = 1. - saturate(Mass * 2.4);
        float LodFine = clamp(log2(SeeM / 34.), 0., 5.);
        float Eat = .5, Knob = 0.;
        if (LodFine < 4.5)
        {
            float3 Curl = (float3(Shape.g, Shape.a, Shape.b) - .5) * 260.;
            float4 Fine = SKY_VOLUME(PlainMap, (At + Curl) / 2170., LodFine);
            // Curdled heads, torn undersides.
            float Heads = 1. - (.64 * Fine.r + .36 * Fine.b);
            float Rags = 1. - Fine.g;
            Eat = lerp(Rags * .9, Heads, saturate(Hn * lerp(5., 14., Deep) - .3));
            Eat = lerp(Eat, .5, smoothstep(3., 4.5, LodFine));
            // The big heads are made of smaller ones all over, not only along their outline.
            Knob = (.62 * Fine.r + .38 * Fine.b - .52) * .30 * lerp(.55, 1., saturate(Hn * 3.)) * (1. - smoothstep(2., 4., LodFine));
            // Close by: the finest curds, some ten metres across.
            if (SeeM < 26.)
            {
                float4 Curds = SKY_VOLUME(PlainMap, (At + Curl) / 431., clamp(log2(SeeM / 6.7), 0., 3.));
                float Near = 1. - smoothstep(12., 26., SeeM);
                float Curd = .6 * Curds.r + .4 * Curds.g - .5;
                Eat -= Curd * .62 * Near;
                Knob += Curd * .13 * Near;
            }
        }
        Mass += Knob * saturate(1.6 - Mass * 2.) - Eat * Rim * .42 * CloudErode;
        float Body = saturate((Mass + Blur) / (1. / CloudEdge + 2.2 * Blur));
        // The rim thins out into nothing: a veil of damp air around the solid part, most of it on the lee side and underneath.
        float Haze = saturate((Mass + Blur + .10) / .34);
        Body = max(Body * Body * (3. - 2. * Body), .055 * Haze * Haze * (1. - .6 * saturate(Hn * 2.)) + .02 * Haze);
        // Droplets grow on the way up.
        Extinction = CloudThick * Body * lerp(.55, 1.15, saturate(Hn * 1.4)) * lerp(1., .50, Flat);
        // Far off a pixel holds many small clouds and the gaps between them: let through what the gaps would.
        float Share = saturate(Body * lerp(.55, 1.15, Cover));
        Extinction = lerp(Extinction, -log(1. - .992 * Share) / max(300., Thick * .8), smoothstep(2.4, 5., Lod) * (1. - .6 * Deep));
        // The open sky reaches the tops and the skin; the inside and the foot see little of it.
        float Inside = saturate(Mass * 3.2);
        // Thin parts of a cloud glow from below, the thick middle is dark.
        float Column = saturate(Lumps * 1.15 - .12) * saturate(.35 + .9 * Cover);
        float Under = SkyFoot * lerp(1.65, .62, Column) * (1. - .30 * Deep) * (1. - .35 * saturate(Rain * 1.3));
        SkyOpen = lerp(Under, 1., smoothstep(.0, .85, Hn)) * lerp(1., .62, Inside);
        CloudAlbedo = CloudTint * lerp(1., .955, saturate(Rain * 1.2) * (1. - saturate(Hn * 1.6)));
    }
}
float PlainExt = Extinction, PlainOpen = SkyOpen;
float3 PlainAlbedo = CloudAlbedo;
Extinction = 0.;
SkyOpen = 1.;
CloudAlbedo = CloudTint;
// ---- The storm form.
if (Grand > 0. && Hn > 0. && Hn < 1.2)
{
    float Lod = clamp(log2(SeeM / 92.), 0., 6.);
    float3 At = AirM + Drift;
    // Wind is faster aloft: heaps lean.
    float3 Lean = cross(float3(0., 0., 1.), Air) * (Hn * Thick * .28);
    float4 Shape = SKY_VOLUME(ShapeMap, (At - Lean) / 11800., Lod);
    // The higher up, the more only the big heads count: no crumbs floating over the tops.
    float Crown = smoothstep(.45, 1., Hn);
    float Lumps = lerp(.56, .74, Crown) * Shape.r + lerp(.29, .18, Crown) * Shape.g + lerp(.15, .08, Crown) * Shape.a;
    Lumps = saturate((Lumps - .20) / .58);
    // A great weather system is one thick sheet with rolling tops, and only here and there a tower stands out of it.
    float Sheet = smoothstep(.60, .86, Cover) * smoothstep(.36, .50, Build) * (1. - smoothstep(.78, .95, Build)) * smoothstep(.78, .52, Broad.g);
    Lumps = lerp(Lumps, .56 + .44 * Lumps, Sheet);
    // From far above one sees no single heaps but the grain of whole fields of them, finer than the great heads near by.
    float Grain = smoothstep(70000., 240000., FarG) * (1. - Sheet) * (1. - .55 * Deep);
    if (Grain > 0.)
    {
        float4 Small = SKY_VOLUME(ShapeMap, At / 3700. + .37, clamp(log2(SeeM / 29.), 0., 6.));
        Lumps = lerp(Lumps, saturate(.42 * Lumps + .58 * saturate((.6 * Small.r + .4 * Small.g - .26) * 2.1)), Grain);
    }
    // Flat foot at the condensation level, round heads. Decks stay full to the top.
    // The foot hangs in shallow pouches, some hundred metres across, so an underside is never one smooth sheet.
    float HangM = (1. - saturate((.6 * Shape.g + .4 * Shape.a - .25) * 2.)) * lerp(lerp(95., 190., Deep), 170., Flat) * lerp(1., 2.4, Great.x);
    float Foot = smoothstep(0., lerp(lerp(.075, .02, Deep), .16, Flat), Hn - HangM / max(60., Thick));
    float HeadHeap = 1. - .84 * smoothstep(.15, 1.10, Hn) - .42 * smoothstep(.95, 1.17, Hn);
    float HeadDeck = 1. - smoothstep(.62, 1.05, Hn);
    float Anvil = smoothstep(.86, .97, Build);
    float HeadDeep = 1. - lerp(.74, .46, Great.x) * smoothstep(.04, 1., Hn) + Anvil * .55 * smoothstep(.72, .90, Hn) - 1.1 * smoothstep(1., 1.14, Hn);
    float Head = lerp(lerp(lerp(HeadHeap, HeadDeck, Flat), HeadDeep, Deep), HeadDeck, .8 * Sheet);
    // Never quite full: the noise always has its say, so a storm is made of heads and not of a slab.
    float Full = lerp(lerp(lerp(.80, .83, Flat), .84 + .10 * Great.x, Deep), .97, Sheet);
    float Bulge = (Broad.g - .5) * .30 * (1. - Flat);
    float Fill = saturate(min(Cover * 1.12, Full) + Bulge * Cover) * Foot * Head;
    // A deck lies in rolls, a mile or so from one to the next, bent and broken by the slow noise.
    if (Flat > 0.)
    {
        float3 East = normalize(cross(float3(0., 0., 1.), Air) + 1.e-4);
        float Along = dot(AirM, East * .8 + cross(Air, East) * .6) / 1900. + (Broad.g - .5) * 9. + (Shape.b - .5) * 3.;
        Lumps += smoothstep(.75, 1., Flat) * smoothstep(.45, .75, Cover) * (.5 * sin(Along * 6.2832) * smoothstep(.3, .7, Broad.r) - .1) * .6 * smoothstep(.1, .7, Hn);
    }
    float Mass = Lumps - (1. - Fill);
    // Noise lost to coarse mips still covers its share of the sky.
    // From high up a small cloud is no pellet: thin at the rim, with others too small to see around it.
    float Soft = smoothstep(22000., 120000., FarG) * (1. - Deep) * (1. - Sheet);
    float Blur = .20 * max(smoothstep(.5, 4.5, Lod), 1.15 * Soft);
    if (Mass > -Blur - .10 - .4 * .5)
    {
        // ---- Detail after Nubis (Schneider 2022/2023), formulas second-hand, to be checked against the decks. ----
        // How deep inside the cloud: 0 on its outline, 1 well within. The noise eats into that, so it carves the skin and leaves the core.
        // A ray towards the sun only asks how much cloud there is on the way: beyond its first steps the great heads are enough.
        bool Shade = LightM > 260.;
        float LodFine = clamp(log2(SeeM / (1300. / 128.)), 0., 6.);
        float3 Curl = (float3(Shape.g, Shape.a, Shape.b) - .5) * 260.;
        // The great heads first: they push the outline itself in and out, over the whole cloud.
        float4 Bulk = SKY_VOLUME(DetailMap, (At + Curl * .5) / (1300. * 2.3) + .29, clamp(log2(SeeM / (1300. * 2.3 / 128.)), 0., 6.));
        float4 Fine = Bulk;
        if (!Shade) { Fine = SKY_VOLUME(DetailMap, (At + Curl) / 1300., LodFine); }
        Mass += ((1. - Bulk.b) - .67) * -.4 * lerp(.35, 1., saturate(Hn * 3.)) * lerp(1., .55, Deep) * lerp(1., .5, Crown) * (1. - .7 * smoothstep(2., 5., Lod)) * smoothstep(-.02, .16, Mass);
        // The flanks of the great tower are heaped up of heads two or three kilometres wide, each made of smaller ones, with dark folds between them.
        float Pile = 0., Crease = .33, Facing = 1.;
        float Skirt = TowerForm * max(smoothstep(.01, .20, Great.x), .85 * HeroK * smoothstep(46., 34., length(GreatKm)) * max(smoothstep(.22, .34, Build), smoothstep(25., 14., length(GreatKm))));
        if (Skirt > .01)
        {
            float4 Boss = SKY_VOLUME(DetailMap, (At + Curl * 3.) / 21000. + .43, clamp(log2(SeeM / 164.), 0., 6.));
            Pile = Skirt * saturate(Hn * 5. - .3) * saturate((CloudTopM * .84 - 700. - Alt) / 1500.);
            Crease = .72 * Boss.b + .28 * Bulk.b;
            // The side turned away from the sun looks at the dark half of the sky: a storm against the light is a dark shape.
            float3 LeeT = normalize(cross(float3(0., 0., 1.), Hero) + 1.e-4), SunT = float3(SunDir.x * MapTurn.x + SunDir.y * MapTurn.y, SunDir.y * MapTurn.x - SunDir.x * MapTurn.y, SunDir.z);
            float2 SunAt = float2(dot(SunT, LeeT), dot(SunT, normalize(cross(Hero, LeeT))));
            Facing = lerp(1., smoothstep(-.75, .65, dot(SunAt, GreatKm - float2(2., 1.7)) / max(1., length(GreatKm - float2(2., 1.7)))), smoothstep(.15, .5, length(SunAt)));
            float Outside = 1. - smoothstep(.01, .20, Great.x);
            float Push = ((Boss.b - .33) * .7 + (Bulk.b - .33) * lerp(.32, .75, Outside)) * (1. + 1.6 * Crown * Outside);
            // (Round its foot they only carve: pushed out as well, thin air there grew floating rings.)
            Mass += Pile * lerp(Push, min(Push - .06, 0.), Outside) * smoothstep(lerp(-.12, -.30, Outside), lerp(.10, -.05, Outside), Mass);
        }
        float Profile = saturate((Mass + Blur) * 3. / (1. + 6. * Blur));
        // r, g wisps, coarse and fine; b, a heads, coarse and fine. Wisps are fine at the skin, heads coarse.
        float Wisp = lerp(Fine.g, Fine.r, Profile);
        float Heads = lerp((1. - Fine.b), (1. - Fine.a), pow(Profile, .25)) * .6;
        // Rising air heaps up in heads, sinking and drying air tears into wisps: underneath, on the lee side, in thin clouds.
        float Heaping = saturate(Hn * lerp(3.5, 9., Deep) - .15) * lerp(.35, 1., smoothstep(.10, .45, Cover)) * lerp(1., .55, Flat);
        // A storm's heads are as much larger as the storm is: the coarser read shapes them, the fine one only roughens them.
        float Large = max(Deep, smoothstep(1.5, 4., LodFine));
        Heads = lerp(Heads, (lerp((1. - Bulk.b), (1. - Bulk.a), pow(Profile, .25)) * .8 + .2 * (1. - Fine.b)) * .6, Large);
        float Eat = lerp(Wisp * .62, Heads, Heaping);
        // Close by, the same noise folded over twice gives the next finer size without another read.
        float Near = 1. - smoothstep(9., 26., SeeM);
        if (Near > 0. && !Shade)
        {
            float4 Fold = SKY_VOLUME(DetailMap, (At + Curl) / (1300. * .31), clamp(log2(SeeM / (1300. * .31 / 128.)), 0., 6.));
            float FoldWisp = abs(abs(Fold.g * 2. - 1.) * 2. - 1.), FoldHead = abs(abs(Fold.a * 2. - 1.) * 2. - 1.);
            Eat = lerp(Eat, saturate(Eat + (lerp(1. - pow(FoldWisp, 4.), FoldHead * FoldHead, Heaping) - .5) * .30), Near);
        }
        Eat = lerp(Eat, lerp(.5 * .62, .5 * .6, Heaping), smoothstep(4., 6., LodFine)) * CloudErode * (1. - .72 * Soft);
        float Body = saturate((Profile - Eat) / max(.05, 1. - Eat));
        Body = pow(Body, .5);
        // Water condenses from nothing at the foot and thickens on the way up, faster in some places than in others: shreds and hollows underneath.
        float RiseM = Hn * Thick - HangM;
        float Ragged = saturate(.55 * Bulk.r + .45 * Fine.g - .28) * 1.5;
        Body *= lerp(1., smoothstep(0., 1., RiseM / (40. + 450. * Ragged)), 1. - smoothstep(3., 5., LodFine));
        // -----------------------------------------------------------------------------------------------------------
        // Droplets grow on the way up.
        Extinction = CloudThick * Body * lerp(.55, 1.15, saturate(Hn * 1.4)) * lerp(1., .50, Flat);
        // Far off a pixel holds many small clouds and the gaps between them: let through what the gaps would.
        float Share = saturate(lerp(Body, .9 * Body * Body * (1.5 - .5 * Body), Soft) * lerp(lerp(.55, 1.15, Cover), 1., Soft));
        Extinction = lerp(Extinction, -log(1. - .992 * Share) / max(300., Thick * .8), max(smoothstep(2.4, 5., Lod), Soft) * (1. - .6 * Deep));
        // The open sky reaches the tops and the skin; the inside and the foot see little of it.
        float Inside = saturate(Mass * 3.2);
        // Thin parts of a cloud glow from below, the thick middle is dark.
        float Column = saturate(Lumps * 1.15 - .12) * saturate(.35 + .9 * Cover);
        float Under = SkyFoot * lerp(1.65, .62, Column) * (1. - .30 * Deep) * (1. - .35 * saturate(Rain * 1.3));
        Under *= lerp(1., .62 + .9 * Ragged, 1.);
        SkyOpen = lerp(Under, 1., smoothstep(.0, .85, Hn)) * lerp(1., .62, Inside);
        // Twelve kilometres of cloud stand on the foot of a great storm: hardly any sky comes through to it.
        SkyOpen *= lerp(1., lerp(.24, 1., smoothstep(.02, .34, Hn)), Gloom);
        float Belly = smoothstep(.30, .72, .45 * Shape.g + .30 * Shape.r + .25 * Bulk.r);
        SkyOpen *= lerp(1., .30 + 1.75 * (1. - Belly), Gloom * smoothstep(.30, .04, Hn));
        // Its flanks see half of the sky at most, the other half is the storm itself.
        SkyOpen *= lerp(1., lerp(.45, 1., smoothstep(.72, 1., Hn)), Great.x);
        SkyOpen *= lerp(1., lerp(.5, 1.3, smoothstep(.14, .52, Crease)) * lerp(.55, 1.08, smoothstep(.08, .75, Hn)) * lerp(.48, 1.05, Facing), Pile);
        CloudAlbedo = CloudTint * lerp(1., .955, saturate(Rain * 1.2) * (1. - saturate(Hn * 1.6)));
    }
}

// Heaps of some 900 m that are only a few pixels wide are crumbs, whatever their form: they melt into a veil of the same mean cover.
float SmallPx = 900. / max(1., FarM * PixelRad); // (towers are some four times as wide, and at the limb they were crumbs in their turn)
float Melt = Grand * max(smoothstep(18., 7., SmallPx) * (1. - smoothstep(.40, .95, Deep)), .85 * smoothstep(3.6, 1.7, SmallPx)) * (1. - Great.x) * step(DustOn, .5) * step(LightM, 0.);
if (Melt > .02 && Hn > 0. && Hn < 1.1)
{
    float4 Herd = SKY_VOLUME(ShapeMap, AirM / 17000. + .83, clamp(log2(SeeM / 133.), 0., 5.));
    float Mean = pow(saturate(Cover * 1.15), 1.5) * saturate((.6 * Herd.r + .4 * Broad.r - .24) * 2.3);
    float Even = -log(1. - .93 * Mean) / max(300., .6 * Thick) * smoothstep(0., .15, Hn) * smoothstep(1., .45, Hn);
    SkyOpen = lerp(SkyOpen, .92, Melt * saturate(Even / max(1.e-7, Even + Extinction)));
    Extinction = lerp(Extinction, Even, Melt);
}
float Veiled = Grand * smoothstep(70000., 240000., FarG) * smoothstep(.20, .62, Cover) * step(DustOn, .5);
if (Veiled > 0. && Hn > .02 && Hn < .75)
{
    float4 Fleece = SKY_VOLUME(ShapeMap, AirM / 21000. + .83, clamp(log2(SeeM / 164.), 0., 5.));
    float4 Flock = SKY_VOLUME(ShapeMap, AirM / 6100. + .11, clamp(log2(SeeM / 48.), 0., 5.));
    float Between = Veiled * saturate((.5 * Fleece.r + .3 * Flock.r + .2 * Flock.g - .30) * 2.2) * (.30 + .5 * Cover);
    float VeilExt = -log(1. - .85 * Between) / max(300., .73 * Thick) * smoothstep(.02, .12, Hn) * smoothstep(.75, .55, Hn);
    if (VeilExt > Extinction)
    {
        SkyOpen = lerp(.9, SkyOpen, saturate(Extinction / VeilExt));
        Extinction = VeilExt;
    }
}
if (Grand < 1.)
{
    float Share = Grand * Extinction / max(1.e-7, Grand * Extinction + (1. - Grand) * PlainExt);
    Extinction = lerp(PlainExt, Extinction, Grand);
    SkyOpen = lerp(PlainOpen, SkyOpen, Share);
    CloudAlbedo = lerp(PlainAlbedo, CloudAlbedo, Share);
}

// Few samples lie on the long way to a low sun, and they step over a base that is thin or torn: a pale patch of sunlit rain deep under
// the storm. For light the foot of the storm and all the air under it are closed.
// The same all under its shield: the rain beside the tower stood in full sun, and half the sky was cream in the middle of a downpour.
if (LightM > 0. && Gloom > 0.)
    Extinction = max(Extinction, .006 * max(smoothstep(.25, .8, Great.x), smoothstep(.30, .70, Gloom)) * smoothstep(CloudBaseM + 3200., CloudBaseM + 1800., Alt));

// The shelf cloud: a wedge under the front of the storm, its lip lowest and foremost, stepped in tiers, ragged and dark underneath.
if (Shelf.x > .01 && abs(Alt - CloudBaseM) < 1250.)
{
    float3 Slow = AirM + Drift;
    // Combed along the front: long bands that sweep round the storm, where the folds were as long as they were high.
    float2 Out = GreatKm - float2(-1., 1.);
    float3 Swept = float3(atan2(Out.y, Out.x) * (11000. / 2.7) + AirTime * 3., length(Out) * 1000., Alt * 1.25);
    Slow = lerp(Slow, Swept, step(.5, TowerForm));
    float4 Torn = SKY_VOLUME(ShapeMap, float3(Slow.xy, Slow.z) / 5200. + .19, clamp(log2(SeeM / 41.), 0., 6.));
    float4 Shred = float4(.5, .5, .5, .5);
    if (LightM < 260.) { Shred = SKY_VOLUME(DetailMap, Slow / 1500., clamp(log2(SeeM / 12.), 0., 6.)); }
    // Tiers of uneven height that run into one another and die out along the front.
    float4 Wide = SKY_VOLUME(ShapeMap, float3(Slow.xy, Slow.z) / 17000. + .61, clamp(log2(SeeM / 133.), 0., 6.));
    float TierM = Alt - CloudBaseM + (Torn.b - .5) * 230. + (Wide.r - .5) * 1100.;
    float Tier = TierM / 760. + .35 * sin(TierM / 390. + 7. * Wide.g);
    float Ledge = smoothstep(.22, .50, .6 * Wide.b + .4 * Torn.a);
    float Rise = Tier - floor(Tier); // 0 at the foot of a tier, 1 at its upper edge
    float Step = lerp(.5, abs(Rise * 2. - 1.), Ledge);
    float Lift = saturate((Alt - (CloudBaseM - 950.)) / 1700.);
    float Arm = smoothstep(0., .85, Shelf.x);
    float Edge = Shelf.y + 2.6 * (1. - Arm) + 2.3 * Lift + lerp(lerp(.1, 1.3, smoothstep(.35, .65, Wide.a)), lerp(2.2 * .4, 2.2, smoothstep(.30, .60, Wide.a)), TowerForm) * Step * Step * smoothstep(60., 20., SeeM) + (Wide.r - .5) * 1.6 + (Torn.r - .5) * lerp(1.2, 1.7, TowerForm) + (Shred.r - .5) * lerp(.6, lerp(1.1, .25, smoothstep(.15, .55, Lift)), TowerForm);
    float FloorM = CloudBaseM - 930. * smoothstep(4.5, 11., Shelf.y) + 1700. * (1. - Arm) + (Torn.g - .5) * 760. + (Wide.g - .5) * 500. + (Shred.g - .5) * 240.;
    float Fill = smoothstep(12.6, 12.1, Edge) * smoothstep(FloorM, FloorM + 190., Alt) * smoothstep(CloudBaseM + 1100., CloudBaseM + 500., Alt) * smoothstep(0., .12, Shelf.x);
    // Towards its ends it breaks up into rags.
    Fill *= smoothstep(.10, .34, Arm + (Wide.a - .5) * .9 + (Torn.g - .5) * .6);
    float ShelfExt = CloudThick * .6 * Fill;
    if (ShelfExt > Extinction)
    {
        // Its front has the open sky before it; underneath only what comes in from the side.
        float Outer = smoothstep(9.6, 12.4, Edge);
        SkyOpen = lerp(SkyOpen, lerp(lerp(.07, .33, Outer) * (.80 + .40 * Torn.g) * lerp(1., lerp(.62, 1.18, smoothstep(.10, .85, Rise)), Ledge) * lerp(.7, 1.15, Lift),
            // Tier over tier: each has a pale lip that catches the sky and a dark groove under it, and the whole darkens towards its ragged foot.
            lerp(.05, .28, Outer * smoothstep(.62, .22, Lift)) * lerp(.40, 1.45, smoothstep(.05, .80, Rise) * smoothstep(1., .90, Rise) * lerp(.55, 1., Ledge)) * (.55 + .90 * smoothstep(.28, .66, lerp(.30, .70, smoothstep(.15, .6, Lift)) * (Torn.g - Shred.g) + Shred.g)) * lerp(.55, 1., smoothstep(0., .25, Lift)), TowerForm), saturate(1. - Extinction / max(ShelfExt, 1.e-7)));
        CloudAlbedo = CloudTint * .975;
        Extinction = ShelfExt;
    }
}

// The anvil: a broad sheet of ice, dense and smooth over its towers, drawn out into fibres at its rim, with soft pouches underneath.
float AnvilM = CloudTopM * .84;
Extinction *= exp(-8. * HeadMelt);
if (Grand > 0. && DustOn < .5 && Alt - AnvilM < 2300. && Alt - AnvilM > -1900. - 1200. * HeroK * step(length(GreatKm), 34.))
{
    float3 Lee = normalize(cross(float3(0., 0., 1.), Air) + 1.e-4);
    float4 Wide = .5 * (SKY_CUBE(WeatherMap, Air - Lee * (14000. / SeaM), 3.6 + MapSoft) + SKY_CUBE(WeatherMap, Air - Lee * (30000. / SeaM), 4.8 + MapSoft));
    // (Two widths of the same picture: the wide one thins out over a hundred kilometres, the closer one still knows the rain bands.)
    float4 Band = SKY_CUBE(WeatherMap, Air - Lee * (6000. / SeaM), max(1.6, log2(max(1., FarM * PixelRad / 1100.))) + MapSoft);
    float Reach = smoothstep(.04, .60, Wide.a * smoothstep(.2, .5, Wide.g) * .75 + Band.a * smoothstep(.3, .6, Band.g) * .25);
    // Over the great storm: a plate that ends in the wind and trails off far down it.
    float2 Plate = float2(dot(GreatKm, float2(.76, .65)) - 22., dot(GreatKm, float2(-.65, .76))) / float2(1.5, .95);
    Reach = max(Reach, HeroK * smoothstep(35., 9., length(Plate) + (Broad.r - .5) * 17.));
    // Over a hurricane (Cyclone: its middle, axes of the map; length = its radius in thousands of kilometres) the ice flows out in one
    // great shield: open at the eye, highest round it, falling and thinning outwards, combed along the spiral of its bands.
    float Whirl = 0., Dome = 0., Streak = .5, Closed = 0., Out = 0., WhirlM = 0., WhirlOd = 0.;
    float4 Wisps = float4(.5, .5, .5, .5);
    float CycloneR = length(Cyclone) > .01 ? length(Air - normalize(Cyclone)) * SeaM / (length(Cyclone) * 1.e6) : 9.;
    if (CycloneR < 1.2)
    {
        float3 EastC = normalize(cross(float3(0., 0., 1.), Cyclone) + 1.e-4), NorthC = normalize(cross(Cyclone, EastC));
        float3 OffC = Air - normalize(Cyclone);
        float Bend = atan2(dot(OffC, NorthC), dot(OffC, EastC)) * (Cyclone.z < 0. ? -1. : 1.), Turn = Bend + 3.1 * log(CycloneR + .06);
        // The wall of the eye is no circle: small whirls run round it and dent it (the same line in PlanetCloudMap.cpp).
        float EyeR = CycloneR / (1. + .080 * sin(2. * Bend + .6) + .060 * sin(3. * Bend + 2.1) + .040 * sin(5. * Bend + .9) + .025 * sin(8. * Bend + 4.));
        float2 Round = float2(cos(Turn), sin(Turn));
        float Fine = clamp(log2(SeeM / max(30., CycloneR * 1100.)), 0., 5.);
        // Few broad arms, bent by the slow noise and strong only in places: even grooves looked raked.
        float4 Slow = SKY_VOLUME(ShapeMap, AirM / 310000. + .47, 0.);
        Wisps = SKY_VOLUME(ShapeMap, float3(Round * .42, CycloneR * .75) + (Slow.gbr - .5) * .34 + (Broad.gbr - .5) * .05, Fine);
        float4 Hairs = SKY_VOLUME(ShapeMap, float3(Round * 1.7, CycloneR * 1.9 + .4) + (Slow.brg - .5) * .5, min(5., Fine + 1.));
        // The ice streams out of the storm: near its rim the fibres turn away from the middle, long and fine, and curl the other way.
        float Away = Bend - 1.5 * CycloneR;
        float4 Comb2 = SKY_VOLUME(ShapeMap, float3(cos(Away) * 2.6, sin(Away) * 2.6, CycloneR * .13 + .2) + (Slow.gbr - .5) * .20, Fine + .6);
        float4 Comb3 = SKY_VOLUME(ShapeMap, float3(cos(Away) * 6.1, sin(Away) * 6.1, CycloneR * .55 + .6) + (Slow.brg - .5) * .55 + (Broad.grb - .5) * .09, min(6., Fine + 1.7));
        Out = smoothstep(.42, .74, CycloneR + (Slow.r - .5) * .35);
        Streak = lerp(.5 + (saturate((.70 * Wisps.r + .30 * Hairs.r - .28) * 2.1) - .5) * lerp(.45, 1.1, smoothstep(.35, .65, Slow.a)), saturate(.54 + (.62 * Comb2.r + .38 * Comb3.r - .47) * lerp(.5, 2.2, smoothstep(.38, .66, Slow.a)) + .60 * (Broad.g - .5) + .50 * (Broad.b - .5)), Out);
        Whirl = smoothstep(1.2, 1., CycloneR);
        Dome = smoothstep(.06, .13, EyeR) * smoothstep(1., .16, CycloneR);
        float Shield = smoothstep(.040, .088, EyeR + (Broad.r - .5) * .045 + (Wisps.b - .5) * .03 - .032 * saturate((Alt - AnvilM + 1500.) / 3200.)) * smoothstep(1.10, .46, CycloneR + (Broad.b - .5) * .30 - (Streak - .5) * lerp(.10, .85, Out)) * lerp(1., .50, smoothstep(.55, .95, CycloneR));
        Closed = smoothstep(.44, .17, CycloneR + (Streak - .5) * .30 + (Broad.g - .5) * .16);
        // (WhirlForm.) From orbit that was a flat white disc with an even rim, and loose slabs round it. Now the ice thins out over a hundred kilometres
        // and more, in fibres that stream away, the arms stand up from it as broad swells with shade between them, and towers break through in packs.
        if (WhirlForm > .5)
        {
            float4 Pack = SKY_VOLUME(ShapeMap, AirM / 118000. + .37, clamp(log2(SeeM / 920.), 0., 5.)), Boil = SKY_VOLUME(ShapeMap, AirM / 39000. + .71, clamp(log2(SeeM / 305.), 0., 5.)), Heap = SKY_VOLUME(ShapeMap, AirM / 13000. + .23, clamp(log2(SeeM / 101.), 0., 5.));
            // Two broad arms wind in to the wall of the eye and stand one to two kilometres above the lanes between them. Close round the eye all is one smooth shield.
            float Wind2 = 2. * Turn + 2.2 * (Slow.g - .5) + 1.5 * (Pack.r - .5), Arm = .5 + .5 * sin(Wind2), Apart = smoothstep(.13, .27, CycloneR);
            float Strand2 = .5 + .5 * sin(7. * Turn + 5. * (Slow.r - .5) + 3.2 * (Pack.g - .5) + 1.6 * (Boil.r - .5));
            Arm = smoothstep(-.05, .95, Arm + .34 * (Wisps.r - .5) + .20 * (Boil.g - .5) + .16 * (Strand2 - .5));
            float Bent = Bend - 1.5 * CycloneR + .34 * (Pack.b - .5) + .06 * (Boil.b - .5);
            float Fib = SKY_VOLUME(ShapeMap, float3(cos(Bent) * 1.7, sin(Bent) * 1.7, CycloneR * .35 + .2) + (Slow.gbr - .5) * .30, Fine).r * .6 + .4 * SKY_VOLUME(ShapeMap, float3(cos(Bent) * 5.3, sin(Bent) * 5.3, CycloneR * .9 + .6) + (Pack.brg - .5) * .5, min(6., Fine + 1.5)).r - .5;
            Fib *= smoothstep(.22, .46, CycloneR); // (further in they were straight lines into the eye)
            float Far = CycloneR + .22 * (Slow.r - .5) + .12 * (Pack.b - .5) + .08 * (Boil.b - .5);
            float High = saturate((Alt - AnvilM + 1850.) / 3300.), Round3 = lerp(CycloneR, EyeR, .25) + .010 * (Wisps.g - .5);
            float Hole = smoothstep(.056 + .034 * High * High, .076 + .038 * High * High, Round3 + .030 * (Broad.r - .5));
            float Core = 1. - smoothstep(.14, .84, Far - .42 * Fib - .30 * (Arm - .35) * Apart - .10 * (Boil.r - .5)), Veil = 1. - smoothstep(.40, 1.04, Far - .45 * Fib);
            float Blown = smoothstep(.36, .62, Slow.b * .6 + Pack.g * .4), Solid = Core * Core * Core * Core;
            WhirlOd = Hole * smoothstep(1.2, 1.05, CycloneR) * (16. * Solid * lerp(1., (.07 + .93 * Arm * Arm) * (.45 + .75 * Strand2), Apart) + Veil * Veil * (.08 + .55 * Arm * smoothstep(.42, .60, Boil.r) + 1.3 * Blown * saturate(.25 + 1.6 * Fib) * saturate(.25 + 1.6 * Fib)));
            float Hot = smoothstep(.55, .95, Arm) * smoothstep(.52, .64, Pack.g) * smoothstep(.16, .26, CycloneR) * smoothstep(.74, .50, CycloneR);
            WhirlM = 900. - 700. * smoothstep(.12, .9, CycloneR) - 500. * smoothstep(.14, .085, CycloneR) - 1700. * Apart * (1. - Arm) + 800. * (.8 * Wisps.r + .2 * Hairs.r - .5) * lerp(.4, 1., Apart) + 750. * (Strand2 - .5) * lerp(.18, 1., Apart) + (260. + 500. * Apart * Arm) * (Boil.g - .5) + 220. * Apart * Arm * (Heap.r - .5) + 400. * (1. - Core) * Fib;
            // Near by a shield without its fine swells was polished china.
            WhirlM += smoothstep(190000., 110000., FarG) * (1. - .7 * Apart * (1. - Arm)) * (700. * (Wisps.g - .5) + 760. * (Broad.r - .5) + 380. * (Heap.r - .5) + 420. * (Boil.b - .5));
            WhirlM += 1300. * Hot * smoothstep(.46, .72, .74 * Boil.r + .26 * Heap.r);
        }
        Reach = lerp(Reach, Shield * saturate(lerp(.26 + .66 * Band.a + .85 * (Streak - .38), .92 + .16 * (Streak - .5), Closed)), Whirl);
    }
    // (The bounds of its top and foot, as in cloud_weather.hlsl: outside them nothing below is worth reading.)
    float NearKm = length(GreatKm - float2(7.6, 6.5)) - 3.5;
    float Lowest = AnvilM + 350. - 1550. * Reach * saturate(Reach * 1.25 - .12 + .42 * lerp(2.1, .5, Reach)) - 1700. * HeroK * smoothstep(15., 4., NearKm);
    float Highest = AnvilM + 1010. + 495. * Band.a + 1150. * HeroK * smoothstep(7.5, .5, NearKm);
    if (Reach > 0. && (Whirl > 0. || (Alt > Lowest && Alt < Highest)))
    {
        float3 Side = cross(Air, Lee);
        // Drawn along the wind: six times as long as wide, and bent by the slow noise.
        float3 Bow = (Broad.gbr - .5) * .28;
        float4 Comb = SKY_VOLUME(ShapeMap, float3(dot(AirM, Side) / 15000., dot(AirM, Lee) / 90000., .4) + Bow, clamp(log2(SeeM / 117.), 0., 5.));
        float4 Thin = SKY_VOLUME(ShapeMap, float3(dot(AirM, Side) / 5200., dot(AirM, Lee) / 38000., .7) + Bow * 1.4, clamp(log2(SeeM / 41.), 0., 6.));
        float4 Pouch = SKY_VOLUME(ShapeMap, AirM / 13000. + .23, clamp(log2(SeeM / 101.), 0., 5.));
        float Fibre = .6 * Comb.r + .4 * Thin.r;
        Fibre = lerp(Fibre, lerp(lerp(.22 + .6 * Streak, .16 + .60 * Streak, Out), .74 + .22 * Streak, Closed), Whirl);
        float Sheet = saturate(Reach * 1.25 - .12 + (Fibre - .52) * lerp(2.1, .5, Reach));
        // Its top ripples and heaves over the strongest towers; underneath it is lower towards them and hangs in pouches.
        // Seen from space the shield of a front was one field of even heads. Fields of heads come and go in it now between smooth ice, long
        // furrows run with the band, and the whole swells and sinks over a hundred kilometres.
        float Aloft = smoothstep(20000., 90000., FarG) * (1. - HeroK * smoothstep(60., 30., length(GreatKm))) * saturate(1. - 2. * Whirl), Heads = 1., SwellM = 0.;
        if (Aloft > 0.)
        {
            float3 Run = normalize(cross(Air, float3(.35, .20, .92)));
            float4 Furrow = SKY_VOLUME(ShapeMap, (AirM - Run * dot(AirM, Run) * .78) / 66000. + .23, clamp(log2(SeeM / 515.), 0., 5.));
            float4 Swell = SKY_VOLUME(ShapeMap, AirM.zxy / 310000. + .51, 1.);
            Heads = lerp(1., lerp(.08, 1.25, smoothstep(.38, .62, .55 * Swell.g + .45 * Furrow.b)), Aloft);
            SwellM = Aloft * (1500. * (Furrow.r - .5) + 1500. * (Swell.r - .5));
        }
        float TopAt = AnvilM + 700. + 900. * (Pouch.r - .45) * (.35 + Band.a) * (1. - .6 * Whirl) * Heads + SwellM + 260. * (Thin.g - .5);
        TopAt += Whirl * (1500. * Dome - 900. - 650. * Closed + lerp(600., 420., Closed) * (Streak - .5) + 1300. * Closed * ((Wisps.g - .5) * .7 + (Pouch.r - .5) * .30 + (Broad.r - .5) * .55));
        // The strongest towers break through round the eye and along the arms, some kilometres wide, and throw their shadows over the ice.
        if (Whirl > 0.)
        {
            float4 Boil = SKY_VOLUME(ShapeMap, AirM / 46000. + .71, clamp(log2(SeeM / 360.), 0., 5.));
            float Hot = smoothstep(.085, .12, CycloneR) * lerp(smoothstep(.40, .20, CycloneR), .75 * smoothstep(.62, .80, Wisps.r) * smoothstep(.85, .5, CycloneR), .5);
            TopAt += Whirl * 2700. * Hot * smoothstep(.50, .78, .65 * Boil.r + .35 * Pouch.r) * (.7 + .6 * Pouch.g);
            // They round off below the end of the layer: cut there they stood as flat white islands.
            float RoofM = CloudTopM - AnvilM - 40., RiseM = TopAt - AnvilM;
            TopAt = RiseM < RoofM * .6 ? TopAt : AnvilM + RoofM * (1. - .4 * exp(-(RiseM / RoofM - .6) / .4));
        }
        float FootAt = AnvilM + 350. - (1300. * Reach + 500. * (Pouch.g - .5) * Reach) * Sheet;
        float CoreKm = length(GreatKm - float2(7.6, 6.5)) + (Pouch.b - .5) * 7.;
        FootAt -= HeroK * 1700. * smoothstep(15., 4., CoreKm);
        TopAt += HeroK * (1150. * smoothstep(7.5, .5, CoreKm) - 750. * smoothstep(10., 50., CoreKm));
        if (WhirlForm > .5 && Whirl > 0.)
        {
            float RoofM = CloudTopM - AnvilM - 60.;
            WhirlM = WhirlM < RoofM * .6 ? WhirlM : RoofM * (1. - .4 * exp(-(WhirlM / RoofM - .6) / .4));
            TopAt = lerp(TopAt, AnvilM + WhirlM, Whirl);
            FootAt = lerp(FootAt, max(AnvilM - 1850., TopAt - lerp(450., 2300., saturate(WhirlOd * .12))), Whirl);
        }
        float Within = saturate((TopAt - Alt) / 300.) * saturate((Alt - FootAt) / lerp(900., 300., Reach));
        float AnvilExt = Grand * AnvilThick * Sheet * Sheet * Sheet * Within * (1. - .88 * Out * Whirl);
        if (WhirlForm > .5) AnvilExt = lerp(AnvilExt, WhirlOd / max(300., TopAt - FootAt) * saturate((TopAt - Alt) / lerp(400., 160., saturate(WhirlOd * .3))) * saturate((Alt - FootAt) / 300.), Whirl);
        float Share = AnvilExt / max(1.e-7, Extinction + AnvilExt);
        Extinction += AnvilExt;
        SkyOpen = lerp(SkyOpen, lerp(.42, 1., saturate((Alt - FootAt) / 1500.)), Share);
        CloudAlbedo = lerp(CloudAlbedo, IceTint, Share);
    }
}

// Ice, high up and thin: long fibres combed out along the wind.
// Seen edge-on on the rim of the globe a sheet of two hundred metres is far thinner than a pixel and broke into dashes: there it is spread over the height of
// two pixels, with as much ice in it as before.
float RimIce = RimSoft * smoothstep(.30, .08, abs(dot(Up, (PlaceM - EyeM) / max(FarM, 1.)))) * smoothstep(150000., 450000., FarM) * smoothstep(16000., 48000., length(EyeM) - SeaM);
if (Found.b > .08 && abs(Alt - IceM - (Broad.r - .5) * 900.) < 420. + 730. * RimIce)
{
    float Lat = asin(clamp(Air.z, -1., 1.)) * SeaM;
    float Lon = atan2(Air.y, Air.x) * SeaM;
    // Two winds aloft at different heights: each combs its own set of fibres, and they are strong in different places.
    float4 Jet = SKY_VOLUME(ShapeMap, AirM / 163000. + .19, 2.);
    float4 Eddy = SKY_VOLUME(ShapeMap, AirM / 37000. + .57, 1.);
    float2 Bend = float2(Jet.b - .5, Jet.g - .5) * float2(15000., 9000.) + float2(Eddy.b - .5, Eddy.g - .5) * float2(2600., 5000.);
    float2 Flow = float2(Lat + Bend.x, Lon + Bend.y);
    // (By the size of a pixel rather than by the stride: with the stride's a feathered sky came out as soft white ribbons.)
    float IceSee = max(max(FarM * PixelRad * 1.2, SeeM * .35), LightM * .22), LodIce = clamp(log2(IceSee / 74.), 0., 5.);
    float4 Comb = SKY_VOLUME(ShapeMap, float3(Flow.x / 15500., Flow.y / 47000., .31 + Jet.r * .22), LodIce);
    float4 Hair = float4(.5, .5, .5, .5), Tuft = Hair; // the way of the light does not know single hairs
    if (LightM < 260.)
    {
        Hair = SKY_VOLUME(ShapeMap, float3(Flow.x / 5200., Flow.y / 23000., .77 + Eddy.r * .2), clamp(log2(IceSee / 23.), 0., 5.));
        Tuft = SKY_VOLUME(DetailMap, float3((Lat + Bend.x * .6) / 5100., (Lon - Bend.y) / 17000., .4), LodIce);
    }
    // Single hairs, a few hundred metres apart, combed a little across the bundles that they make up.
    float Thread = .5;
    if (LightM < 260.)
        Thread = SKY_VOLUME(ShapeMap, float3((Flow.x + .16 * Flow.y) / 1650., (Flow.y - .16 * Flow.x) / 17000., .13 + Eddy.g * .5), clamp(log2(IceSee / 9.), 0., 6.)).r;
    float Patch = saturate((Eddy.r * .6 + Jet.g * .6 - .38) * 2.6);
    float Strand = saturate((.70 * Comb.r + .30 * (.6 * Hair.r + .4 * Hair.g) - .30) * 2.1);
    Strand = pow(Strand, 1.35) * (.62 + .38 * saturate(Hair.g * 1.9 - .35)) * (.15 + 1.4 * Patch) * (.70 + .6 * Tuft.b) * (1. + 2.6 * (Thread - .45));
    // Not one flat sheet: every bundle of fibres hangs at its own height, thin, and trails off downwards where its crystals fall.
    float HalfM = lerp(95., 210., Comb.g), Off = Alt - IceM - (Broad.r - .5) * 900. - (Comb.b - .5) * 420. - (Hair.b - .5) * 130.;
    float RimM = RimIce * clamp(FarM * PixelRad * 1.6, 0., 1100.); HalfM = max(HalfM, RimM);
    float Layer = saturate(1. - (Off > 0. ? Off / (HalfM * lerp(.6, .8, RimIce)) : -Off / (HalfM * lerp(1.4, 1.1, RimIce)))) * min(3.2, 420. / HalfM) * saturate((420. + 730. * RimIce - abs(Alt - IceM - (Broad.r - .5) * 900.)) / lerp(60., 400., RimIce));
    // Over a weather system the fibres close up into a milky shield.
    float Shield = smoothstep(.55, .95, Found.b);
    float IceExt = CloudIce * Layer * saturate(Found.b * 1.5 - .12) * lerp(lerp(Strand, .42, smoothstep(3.5, 5., LodIce)), .9 + 1.3 * Strand, Shield);
    float Share = IceExt / max(1.e-7, Extinction + IceExt);
    Extinction += IceExt;
    SkyOpen = lerp(SkyOpen, 1., Share);
    CloudAlbedo = lerp(CloudAlbedo, IceTint, Share);
}

// Below: rain hanging under the cloud in slanted curtains, or on dry worlds dust raised off the ground.
if (ShaftOn > 0. && Rain > .02)
{
    float3 East = cross(float3(0., 0., 1.), Air);
    float ShaftExt = 0.;
    if (DustOn > 0.)
    {
        // Its front boils: heaped up steeply, rolls within rolls. Behind the front the dust only sinks and is drawn out by the wind, a smooth
        // sheet in long streaks, thinner and lower the further back. The weather map tells which (its height has no other use on a dry world).
        float Front = smoothstep(.15, .85, Build);
        float LayerM = max(200., ShaftTopM - ShaftFootM);
        // Counted from the desert floor, which on a dry world lies well above the datum.
        float Aloft = (Alt - ShaftFootM) / LayerM;
        float Sheet = 0., Wall = 0.;
        float4 Boil = SKY_VOLUME(ShapeMap, (AirM + Drift * 2.6) / 8900., clamp(log2(SeeM / 70.), 0., 5.));
        if (Front < 1.)
        {
            float3 Along = float3((AirM.xy + Drift.xy) / 61000., Alt / 9000.), Fine = float3((AirM.xy + Drift.xy) / 23000., Alt / 5200. + .37);
            float Side = asin(clamp(Air.z, -1., 1.)) * SeaM + (Boil.a - .5) * 900.;
            float4 Streak = SKY_VOLUME(ShapeMap, float3(Along.x + Along.y, Side / 14500., Along.z), clamp(log2(SeeM / 113.), 0., 5.));
            float4 Thread = SKY_VOLUME(ShapeMap, float3(Fine.x - Fine.y, Side / 4300., Fine.z), clamp(log2(SeeM / 34.), 0., 5.));
            float Comb = .62 * Streak.r + .38 * Thread.r;
            float TopAt = (.22 + .50 * Rain) * (.62 + .76 * Comb) + .10 * (Boil.r - .5);
            Sheet = RainThick * pow(Rain, 1.4) * smoothstep(TopAt, TopAt * .15, Aloft) * (.10 + 1.5 * smoothstep(.22, .80, Comb));
        }
        if (Front > 0.)
        {
            float4 Puff = SKY_VOLUME(DetailMap, (AirM + Drift * 3.4) / 2900., clamp(log2(SeeM / 45.), 0., 5.));
            float Lift = saturate(1. - Aloft / (.30 + .85 * Rain));
            float Heap = .56 * Boil.r + .28 * Boil.g + .16 * Boil.a;
            float Mass = saturate(Rain * 1.25 - .06) * (.35 + .65 * Lift) + Heap - 1.02 + .34 * Lift;
            // No loose puffs over the crest: the thin top belongs to the wall below it.
            Mass -= .5 * smoothstep(.22, .0, Lift);
            // Rolls within rolls, eaten out of the skin only.
            Mass -= (.62 * Puff.r + .38 * Puff.b) * .34 * (1. - saturate(Mass * 2.2));
            Wall = RainThick * saturate(Mass * 4.2) * (.35 + .9 * Lift) * smoothstep(0., .10, Lift);
            // Its foot runs out over the ground: sand torn along ahead of it, knee-high at first and thicker towards the wall, never a clean edge.
            float RunM = 60. + 520. * smoothstep(.02, .40, Rain) * (.35 + 1.1 * Boil.g);
            Wall = max(Wall, RainThick * .8 * smoothstep(.02, .24, Rain) * smoothstep(RunM, .15 * RunM, Alt - ShaftFootM - (Boil.b - .5) * 60.) * (.35 + 1.1 * Puff.r));
        }
        ShaftExt = lerp(Sheet, Wall, Front);
        float Lift = saturate(1. - Aloft / (.30 + .85 * Rain));
        // In the thick of it, near the ground, one sees a hundred paces.
        ShaftExt *= 1. + 5. * smoothstep(.55, .9, Rain) * smoothstep(.62, .95, Lift);
    }
    else if (Hn < .25)
    {
        float FallM = max(0., Base - Alt);
        float3 Post = Air * SeaM + Drift + (East * .95 - cross(Air, East) * .85) * FallM;
        float4 Veil = SKY_VOLUME(ShapeMap, Post / 9300., clamp(log2(SeeM / 73.), 1., 5.));
        // It falls from separate cores, with clear air between them, and in finer strands within each.
        float4 Core = SKY_VOLUME(ShapeMap, Post / 27000. + .43, clamp(log2(SeeM / 210.), 0., 5.));
        float4 Thread = SKY_VOLUME(DetailMap, Post / 2600., clamp(log2(SeeM / 41.), 0., 5.));
        // A shaft is a few kilometres wide and has edges; between shafts there is only drizzle, and one sees the light beyond.
        float Shafts = max(smoothstep(.0, .22, Core.r * .8 + Veil.r * .3 + Rain * .55 - 1.), smoothstep(.15, .7, Great.z));
        // In the thick of a storm it comes down in shafts too, a kilometre or two from one to the next, each denser in its middle.
        float4 Fall = SKY_VOLUME(ShapeMap, Post / 17500. + .71, clamp(log2(SeeM / 137.), 0., 5.));
        Shafts *= .16 + 1.9 * smoothstep(.36, .72, .7 * Fall.r + .3 * Veil.r);
        float Curtain = (Shafts + lerp(.05, .24, smoothstep(22000., 70000., FarM)) * saturate(Rain * 1.4 - .3)) * smoothstep(.05, .3, Rain) * (.45 + 1.1 * Thread.r * Veil.g + .25 * Veil.b);
        float Plain = saturate((Rain * 1.1 + .75 * Core.r + .35 * Veil.r - 1.02) * 2.3) * (.55 + .9 * Thread.r * Veil.g + .25 * Veil.b);
        Curtain = lerp(Plain, Curtain, Grand);
        ShaftExt = RainThick * Curtain * (1. - .45 * saturate(FallM / 1700.)) * smoothstep(.25, 0., Hn);
        if (LightM <= 0.) ShaftExt *= lerp(1., lerp(.15, 1., smoothstep(700., 6500., FarM)), Grand);
    }
    if (ShaftExt > 0.)
    {
        float Share = ShaftExt / max(1.e-7, Extinction + ShaftExt);
        Extinction += ShaftExt;
        // Coarse sand stays low and drinks more light than the fine dust above it, and hardly any sky reaches the foot of the wall.
        float Low = DustOn > 0. ? saturate(1. - (Alt - ShaftFootM) / max(200., (ShaftTopM - ShaftFootM) * .85)) : 0.;
        SkyOpen = lerp(SkyOpen, DustOn > 0. ? lerp(.80, .26, smoothstep(.05, .85, Low)) : lerp(.55, .26, saturate(Cover * Deep * 1.6)) * lerp(1., .16, Gloom), Share);
        float3 DustTint = ShaftTint * lerp(float3(1., 1., 1.), float3(.80, .63, .45), smoothstep(.0, .9, Low));
        // Who stands in it sees no blue sky through it: yellow dust in blue light would be olive. The dust near the eye is ochre and brown.
        if (DustOn > 0.) DustTint *= lerp(float3(1., 1., 1.), float3(1., .94, 1.10), smoothstep(4200., 900., FarM) * smoothstep(.3, .7, Rain));
        CloudAlbedo = lerp(CloudAlbedo, DustTint, Share);
    }
}

// From high up the sky's light is that of one hour, but the clouds in sight have many: it goes out past their own sunset.
SkyOpen *= lerp(1., smoothstep(-.12, .45, dot(PlaceM / SeaM, SunDir)), SkyWide);

// Lightning lights its own cloud from within. The length of each vector is the strength of the flash.
Glow = float3(0., 0., 0.);
float2 Bolt = float2(length(FlashA), length(FlashB));
if (Bolt.x + Bolt.y > 0. && Extinction > 0.)
{
    // Who looks down on the storm sees the flashes high in its tower, spread wide by all the cloud between. (FlashDeep: one flash each, 1 for one
    // that is as deep in the great tower for everybody: it glows from within.)
    float Above = smoothstep(12000., 60000., length(EyeM) - SeaM);
    float2 Over = float2(max(Above, FlashDeep.x), max(Above, FlashDeep.y));
    float3 FromA = PlaceM - FlashA / max(Bolt.x, 1.e-6) * (SeaM + CloudBaseM + lerp(2300., 6200., Over.x));
    float3 FromB = PlaceM - FlashB / max(Bolt.y, 1.e-6) * (SeaM + CloudBaseM + lerp(3400., 7000., Over.y));
    float2 Gone = float2(length(FromA), length(FromB)) / 1000.;
    // (Thick and thin places in the cloud: the light comes through in patches, never as a ball.)
    Gone *= 1. + (.9 * SKY_VOLUME(ShapeMap, PlaceM / 47000., 2.).r + .5 * SKY_VOLUME(ShapeMap, PlaceM / 21000., 2.).g - .45) * Over;
    float2 Reach = Bolt * (1. - .90 * Over) * exp(-Gone / (2.4 + 3.6 * Over)) / (1. + Gone * Gone * (.8 - .70 * Over));
    Glow = (float3(.66, .76, 1.) * Reach.x + float3(.80, .78, 1.) * Reach.y) * Extinction * (.35 + .65 * SkyOpen);
}

// Mist in the valleys: a lake of it with a slowly heaving top, thin over the rises, torn at its edge.
if (MistThick > 1.e-7 && Alt < MistTopM + 420. && FarM < 60000.)
{
    // The layer is thin against a step of the march: take its mean over the height that one step covers.
    float StepM = LightM > 0. ? LightM * .3 : (StrideM + FarM * StrideRad) * 6.7;
    float Half = 42. + .75 * StepM * abs(dot(Up, LightM > 0. ? SunDir : (PlaceM - EyeM) / max(FarM, 1.)));
    float4 Roll = SKY_VOLUME(ShapeMap, (AirM + Drift * .7) / 6100., clamp(log2(SeeM / 48.), 0., 5.));
    float Lake = saturate((Broad.r * .7 + Roll.b * .5 - .30) * 2.4);
    float Top = MistTopM + (Roll.r - .55) * 130.;
    float MistExt = MistThick * Lake * smoothstep(Top - 42. + Half, Top - 42. - Half, Alt) * (.55 + .9 * Roll.g) * (1. - smoothstep(38000., 60000., FarM));
    float Share = MistExt / max(1.e-7, Extinction + MistExt);
    Extinction += MistExt;
    SkyOpen = lerp(SkyOpen, lerp(.75, 1., smoothstep(Top - 140., Top, Alt)), Share);
    // (Through this deep air a low sun is orange, and a white mist in it was khaki, like dust. Morning mist is white-grey and warm only towards the
    // sun: it takes more of its light from the sky than the renderer gives it.)
    float SunUp = dot(Up, SunDir);
    float Dawn = PaleMist * smoothstep(-.02, .05, SunUp) * (1. - smoothstep(.10, .32, SunUp)) * (1. - smoothstep(.45, .97, dot((PlaceM - EyeM) / max(FarM, 1.), SunDir)));
    CloudAlbedo = lerp(CloudAlbedo, lerp(float3(.66, .83, 1.), float3(.47, .65, 1.), Dawn), Share);
}

// The renderer lights the whole view with the sky over the camera. Seen from space that would light the night side too.
float Low = sqrt(saturate(1. - (SeaM / Rad) * (SeaM / Rad)));
float Dusk = smoothstep(-.17, .09, dot(Up, SunDir) + Low);
float High = smoothstep(12000., 90000., length(EyeM) - SeaM);
SkyOpen *= lerp(1., Dusk, High);
// A small lit side would glow orange over land that is dark already: from up there a deck takes the slant light as the ground does, and only the sky is left on it.
float Slant = lerp(1., smoothstep(-.12, .30, dot(Up, SunDir) + Low), High);
CloudAlbedo *= lerp(1., Slant, .85);
SkyOpen = saturate(SkyOpen / max(.12, Slant));

// A light ray ends after a few kilometres, long before the ice of the great storm eight kilometres up: small clouds under its shield stood in
// full sun before a dark wall. (Numbers fitted to light rays of 25 km in a hundred steps.) Where the sun's ray passes that shield, or the tower itself, only the light of the sky is left.
if (LightM <= 0. && HeroK > .01 && DustOn < .5 && Alt < AnvilM - 1500. && Extinction > 0.)
{
    float3 ToSun = float3(SunDir.x * MapTurn.x + SunDir.y * MapTurn.y, SunDir.y * MapTurn.x - SunDir.x * MapTurn.y, SunDir.z), LeeS = normalize(cross(float3(0., 0., 1.), Hero) + 1.e-4);
    float2 Along = float2(dot(ToSun, LeeS), dot(ToSun, normalize(cross(Hero, LeeS))));
    float RayKm = (AnvilM - 700. - Alt) * .001 / max(.12, dot(Up, SunDir));
    float2 Through = GreatKm + Along * RayKm, Lies = float2(dot(Through, float2(.76, .65)) - 22., dot(Through, float2(-.65, .76))) / float2(1.5, .95);
    float Under = smoothstep(27., 9., length(Lies) + (Broad.r - .5) * 10.) * smoothstep(3., 6., RayKm);
    // The tower: how near does the ray pass its middle, further on than its own light samples reach?
    float NearestKm = clamp(-dot(GreatKm, Along) / max(1.e-4, dot(Along, Along)), 0., RayKm);
    Under = max(Under, smoothstep(9.5, 5.5, length(GreatKm + Along * NearestKm)) * smoothstep(4., 8., NearestKm) * smoothstep(9., 14., length(GreatKm)));
    float Left = lerp(1., .25, ShieldShade * HeroK * Under * smoothstep(-.02, .06, dot(Up, SunDir)));
    // (The tower is thick enough to stand in its own shade: with this on it, the ends of the rule stood in its flank as a slab with a straight top.)
    Left = lerp(Left, 1., TowerForm * smoothstep(.25, .75, Deep));
    CloudAlbedo *= Left;
    // The sky's light comes out nearly as it was, over a soft shoulder: cut off at its limit, every fold had the same light.
    SkyOpen = lerp(saturate(SkyOpen / max(.35, Left)), lerp(SkyOpen, 1. - exp(-2.7 * SkyOpen), (1. - Left) / .75), TowerForm);
}
