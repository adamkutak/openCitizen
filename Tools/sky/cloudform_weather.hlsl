// First, cheap half of the cloud material: is there any weather here at all, and which? (UE: conservative density)
// Shared with the offline renderer, which defines SKY_VOLUME and SKY_CUBE its own way.
// In: PlaceM (from the planet's centre, planet axes), EyeM, LightM, MapTurn and the parameters. Out: Found (cover, build, ice, rain),
// .x > 0 where something may be.
float Rad = max(length(PlaceM), 1.);
float Alt = Rad - SeaM;
float3 Up = PlaceM / Rad;
float3 Air = float3(Up.x * MapTurn.x + Up.y * MapTurn.y, Up.y * MapTurn.x - Up.x * MapTurn.y, Up.z);
Found = float4(0., 0., 0., 0.);
float ShelfHere = 0.;
if (Alt < CloudTopM && Alt > -900.)
{
    float FarM = length(PlaceM - EyeM);
    float FarG = max(FarM, 2.4 * max(0., length(EyeM) - SeaM - 30000.));
    // Near by the map only says what kind of sky this is, the shapes are the noise's. From orbit the map is the picture.
    float MapLod = max(lerp(1.2, 0., smoothstep(80000., 300000., FarM)), min(6., log2(max(1., FarM * PixelRad / 1100.))));
    // A texel of the map is a kilometre or two: stir the lookup so its grid never shows.
    float4 Stir = SKY_VOLUME(ShapeMap, Air * (SeaM / 23700.), 0.);
    float4 Fret = SKY_VOLUME(ShapeMap, Air * (SeaM / 7900.) + .61, 1.);
    float4 Map = SKY_CUBE(WeatherMap, Air + ((float3(Stir.b, Stir.r, Stir.g) - .5) * 2600. + (float3(Fret.g, Fret.b, Fret.r) - .5) * 1100.) / SeaM, MapLod + MapSoft);
    Map.r *= CoverScale;
    Map.ba *= min(1., CoverScale);
    // Weather asked for by the story: a rain front over one place.
    float Front = StormOverride;
    if (Front > 0. && dot(ShowerCentre, ShowerCentre) > .5)
        Front *= 1. - smoothstep(52000., 118000., length(Up - ShowerCentre) * SeaM + (Stir.b - .5) * 40000.);
    Map = lerp(Map, float4(.95, .70 + .3 * (Stir.r - .5), .5, .85), Front);
    // The one great storm nearest to the viewer (Hero: its middle, axes of the map; length = strength 0..1) is built on the distance from
    // that middle, as the storms of Nubis are (Schneider 2022): x tower, y clear air round it, z rain, all 0..1.
    float3 Great = float3(0., 0., 0.);
    float2 GreatKm = float2(900., 900.); // along the wind, across it
    float HeroK = length(Hero);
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
    // How much of the storm form there is here (cloud_density.hlsl).
    float Grand = 0.;
    float CycloneAt = length(Cyclone) > .01 ? length(Air - normalize(Cyclone)) * SeaM / (length(Cyclone) * 1.e6) : 9.;
    Grand = max(smoothstep(0., .3, HeroK) * smoothstep(118., 90., length(GreatKm)), smoothstep(1.45, 1.2, CycloneAt));
    Grand = max(Grand, max(step(.5, DustOn), smoothstep(16000., 48000., length(EyeM) - SeaM)));
    // Air sinks round a great storm: the heaps there are few and low, but for the line that feeds it.
    float Feeds = smoothstep(9., 3., abs(GreatKm.x * .88 - GreatKm.y * .47)) * smoothstep(5., -7., GreatKm.x * .47 + GreatKm.y * .88);
    Map = lerp(Map, float4(Map.r * lerp(lerp(.45, .15, TowerForm * smoothstep(25., 14., length(GreatKm))), .9, Feeds), min(Map.g, lerp(.22, .5, Feeds)), Map.b, 0.), Great.y);
    Map.a = max(Map.a * (1. - Great.x), Great.z);
    Map = lerp(Map, float4(.95, .97, Map.b, Map.a), Great.x);
    // At the foot of a hurricane's eye lies a broken swirl of low cloud.
    if (CycloneAt < .13)
    {
        // (Only where nothing stands yet: blended into the wall it cut its towers down in terraces.)
        float Bare = smoothstep(.072, .052, CycloneAt) * (1. - smoothstep(.0, .06, Map.r));
        Map.r = max(Map.r, .50 * smoothstep(.40, .72, .7 * Fret.r + .3 * Stir.g) * Bare);
        Map.gb = lerp(Map.gb, float2(.06, .02), Bare);
    }
    float Deep = smoothstep(.34, .92, Map.g);
    // Small heaps do not stand evenly over a country: they gather in streets along the wind and in cells, with clear lanes between.
    float Fair = Grand * (1. - Deep) * smoothstep(.72, .45, Map.r);
    if (Grand > .01 && Fair > .01 && Map.r > .02)
    {
        float3 Down = normalize(cross(float3(0., 0., 1.), Air) + 1.e-4), Beside = cross(Air, Down);
        float3 GroundM = Air * SeaM;
        float4 Street = SKY_VOLUME(ShapeMap, float3(dot(GroundM, Down) / 150000., dot(GroundM, Beside) / 43000., Air.z * SeaM / 210000. + .3) + (Stir.rgb - .5) * .10, 1.);
        float4 Cell = SKY_VOLUME(ShapeMap, GroundM / 67000. + .53, 1.);
        float Town = smoothstep(.26, .72, .5 * Street.r + .3 * Cell.r + .2 * Fret.g);
        // Seen from below a lane is only a thinner stretch of sky; from far above it is what one sees of the weather.
        float Afar = smoothstep(18000., 130000., FarM) * smoothstep(16000., 48000., length(EyeM) - SeaM);
        Map.r *= lerp(1., lerp(.90 + .20 * Town, .12 + 1.75 * Town * Town, Afar), Fair);
        Map.g *= lerp(1., lerp(.96 + .10 * Town, .72 + .55 * Town, Afar), Fair);
    }
    float Roof = min(CloudTopM, CloudBaseM + 620. + lerp(CloudFairM * (.55 + .9 * smoothstep(.06, .36, Map.g)), CloudTowerM * 1.2, Deep));
    float Body = step(CloudBaseM - 420., Alt) * step(Alt, Roof) * step(.02, Map.r);
    // Ice lies in thin sheets that the slow noise lifts and lowers. The bounds are those of cloud_density.hlsl: a slab of two kilometres
    // tested as a whole was nine tenths of all the work, and empty. IceOffM: how far to the nearest sheet, as height tells it.
    float SeeAll = max(max(FarM * PixelRad, lerp(6.75 + FarM * .0027, StrideM + FarM * StrideRad, Grand)), LightM * .22);
    float LiftR = .5, IceOffM = 1.e6, Ice = 0.;
    if (Alt > CloudTopM * .84 - 2700.)
        LiftR = SKY_VOLUME(ShapeMap, Air.yzx * Rad / 41300. + .37, clamp(log2(SeeAll / 322.), 0., 5.)).r;
    if (abs(Alt - IceM) < 1150.)
    {
        // (On the edge of the globe the sheet fills the height of a pixel: cloud_density.)
        float RimIceM = 730. * RimSoft * smoothstep(.30, .08, abs(dot(Up, (PlaceM - EyeM) / max(FarM, 1.)))) * smoothstep(150000., 450000., FarM) * smoothstep(16000., 48000., length(EyeM) - SeaM);
        IceOffM = max(abs(Alt - IceM - (LiftR - .5) * 900.) - 420. - RimIceM, Map.b > .08 ? -1.e6 : 700.);
        Ice = step(IceOffM, 2.);
    }
    // Where towers stand their ice spreads out under the warm air above: far beyond them, and further on the lee side.
    float AnvilM = CloudTopM * .84;
    if (Grand > 0. && DustOn < .5 && Alt - AnvilM < 2300. && Alt - AnvilM > -1900. - 1200. * HeroK * step(length(GreatKm), 34.))
    {
        float3 Lee = normalize(cross(float3(0., 0., 1.), Air) + 1.e-4);
        float4 Wide = .5 * (SKY_CUBE(WeatherMap, Air - Lee * (14000. / SeaM), 3.6 + MapSoft) + SKY_CUBE(WeatherMap, Air - Lee * (30000. / SeaM), 4.8 + MapSoft));
        float4 Band = SKY_CUBE(WeatherMap, Air - Lee * (6000. / SeaM), max(1.6, log2(max(1., FarM * PixelRad / 1100.))) + MapSoft);
        float Reach = smoothstep(.04, .60, Wide.a * smoothstep(.2, .5, Wide.g) * .75 + Band.a * smoothstep(.3, .6, Band.g) * .25);
        Reach = max(Reach, HeroK * smoothstep(35., 9., length(float2(dot(GreatKm, float2(.76, .65)) - 22., dot(GreatKm, float2(-.65, .76))) / float2(1.5, .95)) + (LiftR - .5) * 17.));
        float CoreKm = length(GreatKm - float2(7.6, 6.5)) - 3.5;
        float Lowest = AnvilM + 350. - 1550. * Reach * saturate(Reach * 1.25 - .12 + .42 * lerp(2.1, .5, Reach)) - 1700. * HeroK * smoothstep(15., 4., CoreKm);
        float Highest = AnvilM + 1010. + 495. * Band.a + 1150. * HeroK * smoothstep(7.5, .5, CoreKm);
        float SheetOffM = Reach > 0. ? max(Lowest - Alt, Alt - Highest) : 700.;
        IceOffM = min(IceOffM, SheetOffM);
        Ice = max(Ice, step(SheetOffM, 2.));
        // A hurricane has a shield of its own, open over its eye (cloud_density.hlsl).
        float CycloneR = length(Cyclone) > .01 ? length(Air - normalize(Cyclone)) * SeaM / (length(Cyclone) * 1.e6) : 9.;
        Ice = lerp(max(Ice, step(CycloneR, 1.2)) * step(.030, CycloneR), Ice, step(1.2, CycloneR));
        if (CycloneR < 1.2) IceOffM = min(IceOffM, 300.);
    }
    float Under = step(.01, Shelf.x) * step(CloudBaseM - 1250., Alt) * step(Alt, CloudBaseM + 1100.), ShelfOffM = 1.e6;
    if (Under > 0. && LightM <= 0.)
    {
        // The widest the wedge can be in cloud_density.hlsl. The whole band under the storm taken for cloud was a third of the work, and empty.
        float ArmLess = 1. - smoothstep(0., .85, Shelf.x);
        ShelfOffM = max(CloudBaseM - 930. * smoothstep(4.5, 11., Shelf.y) + 1700. * ArmLess - 400. - Alt,
            (Shelf.y + 2.6 * ArmLess + 2.3 * saturate((Alt - (CloudBaseM - 950.)) / 1700.) - 13.35 - .6 * TowerForm) * 700.);
        Under = max(Under * step(CloudBaseM - 460., Alt), step(ShelfOffM, 0.));
    }
    float Shaft = ShaftOn * step(Alt, ShaftTopM) * step(.02, Map.a);
    // Morning mist lies in the low ground near the viewer, up to one height above the sea. Counted from well above it, so that
    // the long strides through empty air are over before the thin layer begins.
    float Mist = step(1.e-7, MistThick) * step(Alt, MistTopM + 420.) * step(FarM, 60000.);
    ShelfHere = Under;
    if (Body + Ice + Shaft + Mist + Under > 0.)
        Found = float4(max(Map.r, .0005), Map.g, Map.b, Map.a);
    // Clear air: how far is it at least to the next cloud? Told as minus so many metres, which the march may stride over
    // (sphere tracing). The edge is then met at the same place every frame, where long blind steps met it by chance: that was the grain.
    if (LightM <= 0. && Ice + Shaft + Mist + Under < .5 && Body > 0.)
    {
        // The same form as in cloud_density.hlsl, without its foot and its fine noise. Keep the two alike.
        float SeeM = max(FarM * PixelRad, lerp(6.75 + FarM * .0027, StrideM + FarM * StrideRad, step(1., Grand)));
        float3 AirM = Air * Rad, Drift = float3(-.62, .47, .21) * (AirTime * 6.);
        float4 Broad = SKY_VOLUME(ShapeMap, AirM.yzx / 41300. + .37, clamp(log2(SeeM / 322.), 0., 5.));
        float Base = CloudBaseM + (Broad.b - .5) * 520. - 160. * Map.a;
        float Flat = 1. - smoothstep(.12, .30, Map.g);
        float Thick = lerp(lerp(CloudFairM * .85, CloudFairM * .36, Flat), CloudTowerM, Deep);
        float Heave = lerp(saturate((Broad.r - .22) * 1.9), 1.02 + .10 * (Broad.g - .5), Great.x);
        Thick *= lerp(.42 + .74 * smoothstep(.18, .85, Map.r), .8 + .3 * Map.r, Flat);
        Thick *= lerp(.72 + .5 * Heave, lerp(.38, 1.12, Heave), Deep) * lerp(1., lerp(.30, 1., smoothstep(.34, .90, Map.r)), smoothstep(40000., 130000., FarG) * Grand * (1. - Great.x));
        float RimFar = smoothstep(40000., 130000., FarG) * Grand * (1. - Great.x) * Deep;
        if (RimFar > .01)
        {
            float Wide = .5 * (SKY_CUBE(WeatherMap, Air, 5.2 + MapSoft).r + SKY_CUBE(WeatherMap, Air, 6.3 + MapSoft).r);
            Thick *= lerp(1., lerp(.24, 1., smoothstep(.22, .72, Wide + (Broad.r - .5) * .30)), RimFar);
        }
        float RoomM = CloudTopM - Base - 250.;
        Thick = Thick < RoomM * .6 ? Thick : RoomM * (1. - .4 * exp(-(Thick / RoomM - .6) / .4));
        float Hn = (Alt - Base) / max(60., Thick);
        float Clear = max(-Hn, Hn - 1.2) * max(60., Thick);
        if (Clear <= 0.)
        {
            float Lod = clamp(log2(SeeM / 92.), 0., 6.);
            float4 Shape = SKY_VOLUME(ShapeMap, (AirM + Drift - cross(float3(0., 0., 1.), Air) * (Hn * Thick * .28)) / 11800., Lod);
            float Crown = smoothstep(.45, 1., Hn);
            float Lumps = lerp(.56, .74, Crown) * Shape.r + lerp(.29, .18, Crown) * Shape.g + lerp(.15, .08, Crown) * Shape.a;
            Lumps = saturate((Lumps - .20) / .58);
            float Sheet = smoothstep(.60, .86, Map.r) * smoothstep(.36, .50, Map.g) * (1. - smoothstep(.78, .95, Map.g)) * smoothstep(.78, .52, Broad.g);
            Lumps = lerp(Lumps, .56 + .44 * Lumps, Sheet);
            Lumps = lerp(Lumps, .42 * Lumps + .52, smoothstep(70000., 240000., FarG) * (1. - Sheet) * (1. - .55 * Deep) * Grand); // the grain may fill it
            float HeadHeap = 1. - .84 * smoothstep(.15, 1.10, Hn) - .42 * smoothstep(.95, 1.17, Hn), HeadDeck = 1. - smoothstep(.62, 1.05, Hn);
            float HeadDeep = 1. - lerp(.74, .46, Great.x) * smoothstep(.04, 1., Hn) + smoothstep(.86, .97, Map.g) * .55 * smoothstep(.72, .90, Hn) - 1.1 * smoothstep(1., 1.14, Hn);
            float Head = lerp(lerp(lerp(HeadHeap, HeadDeck, Flat), HeadDeep, Deep), HeadDeck, .8 * Sheet);
            float Full = lerp(lerp(lerp(.80, .83, Flat), .84 + .10 * Great.x, Deep), .97, Sheet);
            float Fill = saturate(min(Map.r * 1.12, Full) + (Broad.g - .5) * .30 * (1. - Flat) * Map.r) * Head;
            // The form never rises faster than some two and a half in a kilometre.
            float Soft = smoothstep(22000., 120000., FarG) * (1. - Deep) * (1. - Sheet);
            float Veiled = Grand * smoothstep(70000., 240000., FarG) * smoothstep(.20, .62, Map.r) * step(DustOn, .5) * step(Hn, .75);
            Veiled = max(Veiled, Grand * smoothstep(18., 7., 900. / max(1., FarM * PixelRad)) * (1. - smoothstep(.40, .95, Deep)) * (1. - Great.x) * step(DustOn, .5) * step(Hn, 1.1) * step(.03, Map.r));
            Clear = (1. - Fill - Lumps - 2. * step(.02, Veiled) - .10 - .16 * Soft - .20 * smoothstep(.5, 4.5, Lod) - .24 * smoothstep(.75, 1., Flat)) * ClearM;
        }
        // It knows the heaps only. The ice above them, the shelf and the rain begin where they like: no leap may end inside them.
        float IceFootM = min(IceM - 1150., Grand > 0. && DustOn < .5 ? CloudTopM * .84 - 1900. - 1200. * HeroK * step(length(GreatKm), 45.) : IceM - 1150.);
        Clear = min(Clear, Alt < IceFootM ? max(IceFootM - Alt, 250.) : max(min(IceOffM, 700.), 40.));
        if (HeroK > .01) Clear = min(Clear, max(500., (length(GreatKm) - 27.) * 700.));
        if (Shelf.y < 22. || (ShaftOn > 0. && Alt < ShaftTopM)) Clear = min(Clear, 450.);
        Clear = min(Clear, max(ShelfOffM * .6, 40.));
        if (Clear > 3.)
            Found.r = -Clear;
    }
    // Air with nothing in it at all: up to the next height where something may begin, or as far as the weather around allows.
    else if (LightM <= 0. && DustOn < .5 && Body + Ice + Shaft + Mist + Under < .5)
    {
        float4 Around = SKY_CUBE(WeatherMap, Air, 4. + MapSoft); // some ten kilometres each way
        float FootM = CloudBaseM - 420., Clear;
        if (Alt < FootM)
        {
            Clear = max(FootM - Alt, 60.);
            if (ShaftOn > 0. && Alt < ShaftTopM) Clear = min(Clear, Around.a < .004 ? 7000. : 500.);
            if (MistThick > 1.e-7) Clear = min(Clear, max(Alt - MistTopM - 420., 250.));
        }
        else
        {
            float IceFootM = min(IceM - 1150., CloudTopM * .84 - 2700.);
            Clear = Alt < IceFootM ? max(IceFootM - Alt, 250.) : max(min(IceOffM, 700.), 40.);
            Clear = min(Clear, Around.r < .004 ? 7000. : 700.);
        }
        if (HeroK > .01) Clear = min(Clear, max(500., (length(GreatKm) - 27.) * 700.));
        Clear = min(Clear, max(ShelfOffM * .6, 40.));
        if (StormOverride > 0.) Clear = min(Clear, 500.);
        Found.r = -Clear;
    }
}
// In thin rain well under the clouds the march may take long steps: told as 2 added to the cover (cloud_density.hlsl takes it off again).
if (LightM <= 0. && Found.r > 0. && DustOn < .5 && ShelfHere < .5 && Alt < CloudBaseM + 100.)
{
    // The foot of the cloud as cloud_density.hlsl has it, lowered by what may hang from it.
    float SeeM = length(PlaceM - EyeM) * PixelRad;
    float4 Broad = SKY_VOLUME(ShapeMap, Air.yzx * Rad / 41300. + .37, clamp(log2(max(SeeM, 1.) / 322.), 0., 5.));
    float FootM = CloudBaseM + (Broad.b - .5) * 520. - 160. * Found.a - 60.;
    float NextM = length(PlaceM + (PlaceM - EyeM) * (.045 + 45. / max(1., length(PlaceM - EyeM)))) - SeaM;
    // (4 added: so far under it that a step more than twice as long stays clear as well.)
    float LeapM = length(PlaceM + (PlaceM - EyeM) * (.14 + 140. / max(1., length(PlaceM - EyeM)))) - SeaM;
    if (max(Alt, NextM) < FootM)
        Found.r += max(Alt, LeapM) < FootM ? 4. : 2.;
}
