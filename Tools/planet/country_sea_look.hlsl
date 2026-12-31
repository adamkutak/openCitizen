// The look of the open sea for one pixel (after country_sea.hlsl). In: Sea filled; V to the eye; seenX, seenY the pixel's two sides
// on the water (m); depthX, depthY the smoothed depth's change along them; BedM still water over the ground here (cm exact near the
// shore); DistM; WindSea; Rain, Storm 0..1; Swallow, Cloudy per m. Out: seaN, seaBase, seaCover, seaRough, seaScatter, seaAbsorb (per m).
float3 airDir = Sea.Flat(WindSea);
airDir = length(airDir) > .3 ? normalize(airDir) : normalize(cross(Sea.Up, float3(.3,.2,.93))+1.e-4);
float facing = saturate(dot(Sea.Up,V));
float sideA = length(seenX), sideB = length(seenY);
float pixelM = max(1.e-3, sqrt(max(sideA,sideB)*max(.0002,min(sideA,sideB))));
float2 deep = Sea.Deep();
// Gusts lie on the water as darker and lighter fields hundreds of metres across.
float gusty = .58*Tone.At(P-airDir*(Sea.T*140.), 61000., 301.)+.42*Tone.At(P-airDir*(Sea.T*210.), 17000., 302.);
gusty = smoothstep(.24,.76,gusty);
float3 tall = Sea.Tall*float3(1., .80+.36*gusty, .50+.85*gusty);
tall.x *= deep.x; tall.y *= deep.y;
float3 slope = 0.;
float foamC = .5;
float unseen = .0002+.00045*Sea.WindMps*(.4+1.1*gusty), foamA = .5, foamB = .5;
{
    float l = max(0.,log2(pixelM/2.));
    float4 one = Sea.Lean(LeanA,Smp,A1,A2,0,l), two = Sea.Lean(LeanA,Smp,A3,A4,0,l);
    slope += (one.xyz*sqrt(Sea.Share.x)+two.xyz*sqrt(1.-Sea.Share.x))*tall.x;
    foamA = max(one.w*smoothstep(0.,.4,Sea.Share.x), two.w*smoothstep(0.,.4,1.-Sea.Share.x));
    unseen += tall.x*tall.x*Sea.Lost(0,l);
}
{
    float l = max(0.,log2(pixelM/.375));
    float4 one = Sea.Lean(LeanB,Smp,B1,B2,1,l), two = Sea.Lean(LeanB,Smp,B3,B4,1,l);
    slope += (one.xyz*sqrt(Sea.Share.y)+two.xyz*sqrt(1.-Sea.Share.y))*tall.y;
    foamB = max(one.w*smoothstep(0.,.4,Sea.Share.y), two.w*smoothstep(0.,.4,1.-Sea.Share.y));
    unseen += tall.y*tall.y*Sea.Lost(1,l);
}
{
    float l = max(0.,log2(pixelM/.0625));
    float calm = .25+.75*smoothstep(-.02,.5,BedM);
    float4 one = Sea.Lean(LeanC,Smp,C1,C2,2,l), two = Sea.Lean(LeanC,Smp,C3,C4,2,l+.4);
    slope += (one.xyz*sqrt(Sea.Share.z)+two.xyz*sqrt(1.-Sea.Share.z))*(tall.z*calm);
    foamC = .5*(one.w+two.w);
    unseen += tall.z*tall.z*Sea.Lost(2,l);
    // Ripples of a hand's breadth, near the eye.
    float3 fine = Sea.Lean(LeanC,Smp,C1*4.+C4,C2*4.-C3,2,l+2.).xyz;
    slope += fine*(.8*tall.z*calm);
    unseen += .64*tall.z*tall.z*Sea.Lost(2,l+2.);
}
// The web of foam at three sizes; where a pixel no longer sees it, foam is an even share.
float laceL = log2(pixelM/.0078);
float2 laceAt = Sea.At(C1,C2), laceTo = Sea.At(C3,C4);
float3 web = Lace.SampleLevel(LaceSmp, laceAt, max(0.,laceL)).xyz;
float3 webFine = Lace.SampleLevel(LaceSmp, laceTo*2., max(0.,laceL+1.7)).xyz;
float weave = saturate(.62*web.x+.38*webFine.x+.16*(webFine.y-.5));
float woven = 1.-smoothstep(3.2,6.2,laceL);
// White horses, by the wind (Monahan 1980), where gusts lie and long crests fold; and the foam they leave drawn out along the wind.
float caps = min(.34, 3.84e-6*pow(max(Sea.WindMps,.1),3.41))*(.35+1.3*gusty);
float capA = min(.85, 4.5*caps), capB = min(.85, 3.5*caps);
// A long crest carries it, the short waves on its back tear it: thick only in the middle, thin and full of holes around.
float tear = .55*foamB+.25*foamC+.20*web.x;
float ridge = 0.;
[branch] if (caps > .0006) { ridge = smoothstep(.50,.86,Lace.SampleLevel(LaceSmp, Sea.At(B2,B1), max(0.,laceL-2.6)).z); } // (drawn out along the crests)
float white = .95*smoothstep(1.-capA,1.02,foamA)*smoothstep(.30,.74,tear)*deep.x*ridge;
white = max(white, .70*ridge*smoothstep(1.-capB,1.04,foamB)*smoothstep(.34,.74,.6*foamC+.4*web.x)*deep.y);
float blown = smoothstep(11.,27.,Sea.WindMps)*deep.y;
[branch] if (blown > .01)
{
    float wide = Lace.SampleLevel(LaceSmp, Sea.At(B1,B2), max(0.,laceL-2.6)).z, thin = Lace.SampleLevel(LaceSmp, laceAt, max(0.,laceL)).z;
    white = max(white, blown*.62*smoothstep(.52,.95,.6*wide+.4*thin+.18*(foamA-.5)));
}
// The surf, and the sheet that runs up the sand.
float age = 99., thickM = max(BedM,.02), stirred = 0., heap = 0.;
[branch] if (Sea.DepthM < 24.)
{
    float4 surf = Sea.Surf(age);
    float2 sheet = Sea.Sheet();
    float dry = 1.-smoothstep(.02,lerp(.10,.55,Sea.Open),Sea.DepthM), seen = 1.-smoothstep(5.,30.,pixelM);
    float3 across = cross(seenX,seenY);
    float whole = dot(across,Sea.Up), leans = 1., falls = 0.;
    if (abs(whole) > 1.e-7)
    {
        float3 rise = (cross(seenY,Sea.Up)*depthX+cross(Sea.Up,seenX)*depthY)/whole;
        // Crests follow the depth. Where the bed hardly rises they would lie hundreds of metres apart, as closed rings round every hump; real
        // ones have spent themselves on the way across such a flat.
        leans = smoothstep(.003,.014,length(rise));
        falls = length(rise);
        rise *= min(1., .16/max(length(rise),1.e-4));
        float3 face = rise*(surf.y*(1.-dry));
        slope += face*min(1., .95/max(length(face),1.e-4))*seen;
        unseen += .03*(1.-seen)*surf.z;
    }
    thickM = max(0., BedM+lerp(surf.x,sheet.x,dry));
    // The front of a bore tumbles: lumps on it, and holes in the web behind.
    float lumps = .5*web.y+.5*webFine.x;
    white = max(white, surf.z*(.80+.40*lumps)*leans);
    slope += Sea.Flat(float3(web.x-webFine.x, webFine.x-web.y, web.y-web.x))*(.75*surf.w*woven);
    // On the sand: a rim of froth while it comes, torn lines while it drains.
    float rim = (1.-smoothstep(.012,.075,thickM))*step(BedM,.6);
    white = max(white, dry*lerp(.30*(1.-smoothstep(.0,.16,thickM)), .92*rim+.42, sheet.y)*smoothstep(-.75,-.05,BedM)*smoothstep(.02,.30,Sea.Open)*leans);
    // Where the ground drops off steeply no wave has room to break: it strikes the rock, and white water works along the foot, wider and narrower with every swell.
    float struck = smoothstep(.20,.55,falls)*Sea.Open, off = max(BedM,0.)/max(falls,.2);
    [branch] if (struck > .01)
    {
        float beat = .5+.5*sin(6.2832*(Sea.T/7.6+1.7*Sea.Along+.34*Sea.Torn)), reach = (.7+1.5*min(Sea.Sea,2.))*(.45+.75*beat+.5*Sea.Uneven);
        float churn = struck*(1.-smoothstep(.2*reach,1.7*reach,off));
        white = max(white, churn*(.50+.55*lumps));
        stirred = max(stirred, .5*churn);
    }
    stirred = max(stirred, saturate(1.35*surf.z+.55*lerp(.25,1.,Sea.Open)*(1.-smoothstep(.2,2.6,Sea.DepthM/max(.3,.5*Sea.Sea)))));
    heap = surf.w;
}
// It dies by its holes growing, and what is left of it is a thin film that the water shows through.
float torn = smoothstep(1.-white-.06, 1.-white+.34, weave);
float thick = lerp(.38, 1., smoothstep(.25,.95,white))*(.62+.38*smoothstep(.1,.6,torn));
seaCover = saturate(lerp(.70*white, torn*thick, woven))*smoothstep(.0,.03,white)*.97;
// Rain: rings near the eye, beyond them a skin of dimples that dulls the mirror.
[branch] if (Rain > .02)
{
    float near = 1.-smoothstep(.004,.03,pixelM);
    [branch] if (near > .01)
    {
        for (int k=0;k<2;++k)
        {
            float2 q = laceAt*(k == 0 ? 52. : 78.)+float(k)*.37, cell = floor(q), f = q-cell-.5;
            float2 h = frac(sin(float2(dot(cell,float2(127.1,311.7)),dot(cell,float2(269.5,183.3))))*43758.5453);
            float now = frac(Sea.T*(1.3+.4*h.x)+h.y), drop = step(h.x*.999,Rain);
            f -= (h-.5)*.5;
            float r = length(f), ring = r-.42*now;
            float wave = sin(ring*70.)*exp(-ring*ring*420.)*(1.-now)*drop*near;
            slope += (normalize(Sea.Flat(C1))*f.x+normalize(Sea.Flat(C2))*f.y)*(wave*.85/max(r,.02));
        }
    }
    unseen += Rain*lerp(.030,.006,near);
}
// At a flat angle one sees the faces that lean to the eye, not the hidden backs: the mirror shows sky from higher up, not the pale rim.
float spread = sqrt(.5*unseen);
float3 toEye = Sea.Flat(V);
slope -= toEye*(spread*1.15*(1.-smoothstep(.02,.42,facing))/max(length(toEye),.05));
seaN = normalize(Sea.Up-slope);
float behind = dot(seaN,V);
seaN = normalize(seaN+V*max(0.,.02-behind));               // (never a face that is turned away)
seaRough = clamp(pow(max(unseen,1.e-6),.25), .05, .58);
seaRough = lerp(seaRough, .74, seaCover);
// Foam is bright where it lies thick, and takes the grey of thin foam in the holes.
seaBase = lerp(float3(.44,.50,.52), float3(.80,.83,.84), saturate(.45*torn+.60*white-.10))*(1.-.42*heap*woven*smoothstep(.75,.25,.6*webFine.x+.4*web.x));
// What the water swallows and scatters, per m. Bubbles under the surf and sand off the bottom make it pale there; under a storm it
// is full of both and gets little blue light.
float bubbles = .75*stirred*exp(-max(age,0.)*.35)+.10*blown+.35*seaCover;
seaAbsorb = Swallow*(1.+float3(.15,.35,1.5)*Storm);
seaScatter = Cloudy*(1.+.8*Storm)+float3(.105,.090,.058)*(stirred*stirred*(.35+.25*Sea.Sea))+float3(.20,.24,.24)*bubbles;
// Over a sheltered flat every tide lifts the silt: knee-deep water is brown there. Clear, it lay turquoise over the mud like a pool in a garden.
float silt = Silt.x*(1.-smoothstep(.15,.55,Sea.Open))*(1.-smoothstep(1.,4.5,Sea.DepthM));
seaAbsorb += silt*float3(.08,.30,.95); seaScatter += silt*float3(.130,.104,.066);
// (Silt.y, -HarbourWater: the water a city's quays shut in, marked by Drift.y above 1. Clear as the sea it lay turquoise wherever the sun came down between quay and bridge, with the rock
// lit metres below, and ultramarine in the shade. A harbour river is about Jerlov's coastal type 7C: silt, and yellow matter from the land that takes the blue first; one sees a metre
// or two into it. The open sea and the coves stay as they are.)
float harbour = Silt.y*saturate(Drift.y-1.)*(1.-isFresh);
seaAbsorb += harbour*(float3(.80,.52,.85)-Swallow); seaScatter += harbour*(float3(.19,.20,.19)-Cloudy);
