"""Build the local precipitation shader and its shared terrain response.

The single collection belongs to the active view. It lets thousands of
terrain sections respond without re-registering their material proxies.
"""
from pathlib import Path
import sys

FOLDER = "/Game/Planet/Weather"
NAME = "MPC_Precipitation"
PARAM = "SurfaceWater"
# SurfaceState: x standing water, y dust or sand on things that lie still (both 0..1). SurfaceWind: m/s in world space, w the gust alone, 0..1.
VECTORS = {PARAM: (0., 0., .75, 0.), "SurfaceState": (0., 0., 0., 0.), "SurfaceWind": (3., 0., 0., .5)}

# A stroke of lightning: a white core and a glow that falls off to nothing at the ribbon's edge.
BOLT_CODE = r"""
float a = abs(UV.x);
float core = smoothstep(.34, .10, a), glow = pow(saturate(1. - a), 2.4) * .16;
return float3(.66, .80, 1.) * (core + glow) * UV.y * step(Along.x, Down) * Glow;
"""

FALL_CODE = r"""
struct FNoise { float At(float2 q, float s) { float2 i = floor(q), u = q-i; u = u*u*(3.-2.*u); float4 h = frac(abs(sin(float4(i.x,i.x+1.,i.x,i.x+1.)*127.1 + float4(i.y,i.y,i.y+1.,i.y+1.)*311.7 + s*74.7))*43758.5453); return lerp(lerp(h.x,h.y,u.x), lerp(h.z,h.w,u.x), u.y); }
    // What the eye crosses within one picture it cannot see: in flight every picture had other gusts, and the storm flickered. (a: that way, in sizes of the form.)
    float Left(float a) { return smoothstep(.55, .12, a); }
    float Gust(float2 q, float k, float a) { return .5 + .60*(At(q, k+1.7) - .5)*Left(a) + .28*(At(q*2.3, k+2.9) - .5)*Left(a*2.3) + .12*(At(q*5.1, k+4.3) - .5)*Left(a*5.1); } } Noise;
#define Grain(q, s) Noise.At(q, s)
// Blown snow has the forms of blown sand, ten further on.
bool Snowy = Payload.x > 9.5 && Payload.x < 18.;
float Style = Snowy ? Payload.x-10. : Payload.x;
float2 p = 2.*UV-1.;
float PerPixel = fwidth(UV.x);
float d = dot(p,p);
float mask, sheen;
float3 tint;
// A flake is as bright as what lights it: a little less than the snow on the ground or, where none is in sight, than the clouds. In the light of a
// clear day it was a hard white chip, brighter than the ground under a closed sky. (No single place of the picture decides: a lamp may stand there.)
float3 Weigh = float3(.25,.6,.15);
float LowA = dot(max(See6,0.), Weigh), LowB = dot(max(See7,0.), Weigh), LowC = dot(max(See8,0.), Weigh);
// High up in thick snowfall the ground is hidden, and white air lights the flakes from below as well: they were dark specks there. (Aloft.y 0: as before. Aloft.w: how bright they are there, in lights of the sky.)
float Hides = Aloft.y*(1. - exp(-3.*max(abs(Axis.w) - 1., 0.)/max(Zenith.w, 1.)));
float Ground = max(min(LowA, LowB), min(max(LowA, LowB), LowC)), HighUp = dot(max(See0,0.) + max(See1,0.) + max(See2,0.) + max(See3,0.) + max(See4,0.), Weigh)*.2;
float FlakeLight = max(.88*Ground, lerp(.50, max(Aloft.w, .94), Hides)*HighUp);
if (Style > 81.5 && Style < 89.)
{
    // Snowfall: the white-out by distance, thinner and thicker in gusts, snow driven low over the ground, and the flakes. The fraction of the
    // style: how many of the flakes, none under a roof. Where: how far the eye has gone, and the wind; Earth.xy: how far the wind has.
    float3 v = -normalize(Toward), top = normalize(Zenith.xyz), beside = cross(top, Axis.xyz)*(Axis.w < 0. ? -1. : 1.);
    float rise = dot(v, top), flat = max(length(v - rise*top), 1.e-3), off = Depth*.01, tau = 0.;
    float2 way = float2(dot(v, Axis.xyz), dot(v, beside))/flat;
    float slope = clamp(rise/flat, -4., 4.), mps = max(length(Where.zw), .1);
    float2 blow = Where.zw/mps;
    // Greater gusts further off take over from those that are lost at speed: a storm is as uneven in flight as it is to one who stands.
    float lost = 0.;
    for (int k = 0; k < (Smear > .01 ? 5 : 3); ++k)
    {
        float reach = 26.*pow(2.4, k), size = reach*.30, high = reach*slope;
        float2 q = (way*reach + (Ride.z > .5 ? Ride.xy : Where.xy - .9*Earth.xy) + Where.zw*high*.10)/size + 7.3*k + high/size*.35;
        float n = Noise.Gust(q, k, Smear/size);
        tau += (k < 3 ? 1. - .25*k : .8*lost)*(smoothstep(.28, .74, n) - .47)*smoothstep(.7, 1.1, off/reach);
        if (k < 2) lost += .5 - .5*Noise.Left(Smear/size);
    }
    float path = min(max(off - 4., 0.)/max(Zenith.w, 1.), rise > 0. ? .75 + 3.*exp(-rise*3.2) + Aloft.x*5.25*exp(-rise*rise*120.) : 9.); // (Aloft.x: or a line stood at eye level, twice as much came through just above it)
    float thick = path*clamp(1. + .8*tau, .15, 3.), up = max(abs(Axis.w) - 1., 0.)/.42, fall = rise*off/.42;
    float low = off*exp(-up)*(abs(fall) > .001 ? (1. - exp(min(-fall, up)))/fall : 1.), far = saturate(off/28.);
    float2 at = way*min(off, 90.) + Where.xy - .9*Earth.xy;
    at = float2(dot(at, blow), blow.x*at.y - blow.y*at.x);
    at.y += .5*(Noise.At(at/float2(3.1, 2.), 9.) - .5);
    float threads = .55*Noise.At(at/float2(6.5, .8 + 2.*far), 2.3) + .45*lerp(Noise.At(at/float2(2.6, .34), 6.1), .5, far);
    float drift = min(low/5.*Earth.w, 2.2)*lerp(.12 + 1.9*smoothstep(.42, .78, threads), .75, far);
    thick += drift;
    float veil = min(1. - exp(-thick), .985), flakes = 0., many = saturate((Style - 82.)*1.15), pixel = max(length(fwidth(v))*.6, 1.e-4);
    // (Not the fraction of the style: with no flakes at all it is 82, on its way over the view a hair less, and its fraction then said "all of them",
    // in single rows of pixels or in half the view.)
    // Seven depths, two layers each. A layer has a wind of its own, turned and slower or faster, and every flake its own curve in it: one
    // wind for all made them stars that ran out of a point. Near the eye they are few, large and out of focus; beyond some fifteen metres
    // there are none, only the veil. Streaks are for a blizzard.
    float3 ray = float3(way*flat, rise);
    float blizzard = smoothstep(12., 20., mps), t = fmod(Now, 4096.);
    static const float Cells[7] = {.105, .062, .050, .044, .040, .038, .038}, Share[7] = {.35, .6, .9, 1., 1., 1., 1.};
    for (int i = 0; i < 14 && many > .02; ++i)
    {
        int b = i/2;
        float reach = .85*pow(1.62, b), cell = reach*Cells[b]*((i & 1) ? 1. : 1.17);
        float3 r = frac(abs(sin(i*12.9898 + float3(1.3, 4.1, 7.7)))*43758.5453);
        float turn = (r.x - .5)*(1.3 - .8*blizzard), pace = (.30 + .45*r.y)*(1. + .35*blizzard), falls = .7 + .9*r.z, cs = cos(turn), sn = sin(turn);
        float2 gone = float2(Earth.x*cs - Earth.y*sn, Earth.x*sn + Earth.y*cs)*pace;
        float3 speed = float3(float2(Where.z*cs - Where.w*sn, Where.z*sn + Where.w*cs)*pace, -falls);
        float3 moved = float3(Where.xy - gone, falls*t), id = floor((ray*reach + moved)/cell), key = id - 1024.*floor(id/1024.);
        float3 h = frac(abs(sin(float3(dot(key, float3(127.1,311.7,74.7)), dot(key, float3(269.5,183.3,246.1)), dot(key, float3(113.5,271.9,124.6))) + i*17.))*43758.5453);
        float ph = 6.28*frac(h.y*9.1), om = 1.6 + 2.2*frac(h.z*5.3);
        float3 curve = float3(sin(t*om + ph), cos(t*om*.83 + ph*1.7), .6*sin(t*om*1.37 + ph*.6))*.17*cell;
        float3 swerve = float3(cos(t*om + ph), -.83*sin(t*om*.83 + ph*1.7), .82*cos(t*om*1.37 + ph*.6))*.17*cell*om;
        float3 to = (id + .5 + .46*(h - .5))*cell + curve - moved;
        float d = max(length(to), .1);
        float3 q = to/d - ray, along = speed + 2.2*swerve;
        along -= ray*dot(ray, along);
        float quick = max(length(along), .01), run = min(quick/60./d*.5, .0022 + .020*blizzard);
        along /= quick;
        float u = dot(q, along), gap = length(float2(length(q - u*along), max(abs(u) - run*.55, 0.)));
        float big = frac(h.x*7.3), grain = (.0016 + .0062*big*big*big)/d; // (many small ones and few large)
        float wide = max(length(float2(grain, .0052*max(0., 1.9/d - 1.))), pixel), end = u/(run + wide*1.4);
        float seen = exp(-1.1*gap*gap/(wide*wide) - 1.3*end*end)*min(1., pow(grain/wide, 1.25))*min(1., wide*2.2/(run + wide*1.1))*saturate(1. - abs(d - reach)/(cell*.75));
        float here = step(frac(h.x*3.1 + h.y*5.7 + h.z*11.3), Share[b]*many)*step(d, off)*smoothstep(17., 9., d)*exp(-d/max(Zenith.w, 1.));
        flakes = 1. - (1. - flakes)*(1. - saturate(seen*.92)*here);
    }
    float light = dot(max(See0,0.) + max(See1,0.) + max(See2,0.) + max(See3,0.) + max(See4,0.), float3(.25,.6,.15))*.2;
    // Snow on the ground lights the air above it from below: the horizon goes, where it stood as a line between white land and grey air.
    light = lerp(light, max(light, .27*dot(max(See6,0.) + max(See7,0.) + max(See8,0.), float3(.25,.6,.15))), exp(-max(rise, 0.)*6.5));
    float whole = 1. - (1. - veil)*(1. - flakes);
    Alpha = saturate(whole*Payload.y);
    float3 mist = float3(.93,.985,1.06)*light*1.02*(1. - .10*clamp(tau, -1., 1.))*(.94 + .10*exp(-abs(rise)*4.))*(1. + .55*drift/(thick + 1.e-4));
    return (mist*veil*(1. - flakes) + float3(1.,1.02,1.05)*min(light*1.75, FlakeLight)*flakes)/max(whole, 1.e-4);
}
if (Style > 79. && Style < 89.)
{
    // The loss of sight: one form over the whole view that knows how far off each pixel is (80 rain, 81 dust). Its colour is the sky's in
    // the picture, so it is dark under a dark storm and flares with the lightning. In it stand curtains at real distances, fixed in the
    // wind (Where) and leaning with it, a little darker than what is between them.
    bool Dusty = Style > 80.5;
    float3 v = -normalize(Toward), top = normalize(Zenith.xyz);
    float rise = dot(v, top);
    float3 level = v - rise*top;
    float3 beside = cross(top, Axis.xyz)*(Axis.w < 0. ? -1. : 1.);
    float2 way = float2(dot(level, Axis.xyz), dot(level, beside)) / max(length(level), 1.e-3);
    float slope = clamp(rise / max(length(level), 1.e-3), -4., 4.), off = Depth*.01, tau = 0.;
    float lost = 0.; // (as in snowfall)
    for (int k = 0; k < (Smear > .01 ? 5 : 3); ++k)
    {
        float reach = (Dusty ? 9. : 70.)*pow(2.5, k), size = reach*(Dusty ? .60 : .13)*(1. - .08*k), high = reach*slope;
        float2 q = (way*reach + (Ride.z > .5 ? Ride.xy : Where.xy) - (Dusty ? 0. : Where.zw)*high)/size + 7.3*k;
        if (Dusty) q += high/size*float2(.85, .6);
        q += .9*(float2(Noise.At(q*.55 + high/size*.12, k+3.), Noise.At(q*.61 - high/size*.16, k+5.)) - .5);
        float n = Noise.Gust(q, k, Smear/size);
        tau += (k < 3 ? 1. - .25*k : .8*lost)*(Dusty ? 1.5 : 1.)*(smoothstep(.28, .74, n) - .47)*smoothstep(.7, 1.1, off/reach);
        if (k < 2) lost += .5 - .5*Noise.Left(Smear/size);
    }
    // (In a full downpour the sky is closed too: where sunlit cloud showed through it stood a shaft of cream, grainy behind the moving streaks.)
    float lid = rise > 0. ? (Dusty ? .55 + 3.2*exp(-rise*4.) : .55 + .75*smoothstep(520., 160., Zenith.w) + 3.2*exp(-rise*4.2)) + Aloft.x*5.25*exp(-rise*rise*120.) : 9.; // (Aloft.x: as in snowfall)
    // (Dust comes on slowly with the distance: the stones before one's feet keep their colour and their shade, and stand out from what is behind.)
    float path = min((Dusty ? off*off/(off + 9.) : max(off - 14., 0.))/max(Zenith.w, 1.), lid), wisps = 0.;
    float thick = path*clamp(1. + (Dusty ? .85 : .60)*tau, .2, 3.);
    if (Dusty)
    {
        // The coarse sand drifts low: a layer a metre deep that goes to nothing at one's feet and closes with the distance, denser in a gust.
        float up = max(abs(Axis.w) - 1., 0.)/1.1, fall = rise*off/1.1;
        float low = off*exp(-up)*(abs(fall) > .001 ? (1. - exp(min(-fall, up)))/fall : 1.);
        thick += min(low/30.*Earth.w, 3.)*clamp(1. + 1.2*tau, .1, 3.);
        // Torn wisps race past, long with the wind and thin across it, at three distances, thickest near the ground. (Where.zw: the way of the wind.)
        if (dot(Where.zw, Where.zw) > 1.e-9)
        {
            float2 blow = normalize(Where.zw);
            for (int w = 0; w < 3; ++w)
            {
                float reach = 3.4*pow(2.1, w), high = reach*slope, above = max(high + max(abs(Axis.w) - 1., 0.), 0.);
                float2 at = way*reach + Where.xy;
                float2 q = float2(dot(at, blow)/(reach*.55 + 1.6), (high + .8*(blow.x*at.y - blow.y*at.x))/(reach*.085 + .10));
                q.y += 1.6*(Noise.At(q*float2(.8, .22), w + 11.) - .5);
                float n = .62*Noise.At(q, w + 12.3) + .38*Noise.At(q*float2(1.9, 2.7), w + 14.1);
                wisps += smoothstep(.50, .86, n)*(.10 + .90*exp(-above*.75))*smoothstep(.95, 1.3, off/reach)*(.30 + .16*w);
            }
            wisps *= min(Earth.w, 1.6);
            thick += wisps;
        }
    }
    else if (Earth.w > .01)
    {
        // Drops that burst leave a smoke of spray, a foot deep, in patches that run over the ground with the wind.
        float up = max(abs(Axis.w) - 1., 0.)/.32, fall = rise*off/.32;
        float low = off*exp(-up)*(abs(fall) > .001 ? (1. - exp(min(-fall, up)))/fall : 1.);
        float2 at = way*min(off, 80.) + Where.xy;
        thick += min(low/6.5*Earth.w, 2.5)*(.35 + 1.5*smoothstep(.35, .8, .62*Noise.At(at/float2(5.5, 2.6), 2.3) + .38*Noise.At(at/float2(1.9, 1.1), 6.1)));
    }
    // (White foam far out at sea is so much brighter than the rain before it that one part in seventy still drew a line along the horizon.)
    Alpha = saturate(min(1. - exp(-thick), Dusty || rise > 0. ? .985 : .985 + .0145*smoothstep(200., 600., off))*Payload.y);
    float3 mean = (max(See0,0.) + max(See1,0.) + max(See2,0.) + max(See3,0.) + max(See4,0.))*.2;
    float3 grey = float3(.25,.6,.15);
    // It has the colour of the land it was lifted from, most of all low down.
    // Under a clear sky the sun lights it as it does the land ahead.
    // Fine dust in the air is yellower than the ground it left: in the ground's own red it was one card with it.
    if (Dusty)
    {
        float3 fine = lerp(Earth.rgb, dot(Earth.rgb, .3333)*float3(1.27,1.08,.42), .45);
        // From a height there is no red ground beside it, and it has the hue of the air behind.
        fine = lerp(fine, float3(1.98, .91, .17), Aloft.z);
        fine *= dot(Earth.rgb, grey)/max(dot(fine, grey), .01);
        mean = lerp(mean, fine*max(dot(mean, grey), .6*dot(max(See5,0.), grey)), lerp(.80, .94, exp(-max(rise, 0.)*5.)));
        return mean*(1. + .24*clamp(tau, -1., 1.) + .30*saturate(wisps/(thick + .05)))*(.88 + .18*exp(-abs(rise)*3.));
    }
    // The middle of the logarithms: one bright gap in the storm does not light the whole veil.
    float dim = exp((log(dot(max(See0,1.e-5),grey)) + log(dot(max(See1,1.e-5),grey)) + log(dot(max(See2,1.e-5),grey)) + log(dot(max(See3,1.e-5),grey)) + log(dot(max(See4,1.e-5),grey)))*.2);
    dim = max(dim, .30*max(max(dot(See0,grey), dot(See1,grey)), max(dot(See2,grey), max(dot(See3,grey), dot(See4,grey)))));
    return dim*float3(.90,.97,1.08)*(.72 + .40*exp(-abs(rise)*5.))*(1. - .17*clamp(tau, -1., 1.));
}
if (Style > 89.)
{
    // The ground under a downpour: drops bursting all over it, each at its own time and place: a bright point, then a ring that spreads.
    float s = frac(Style)*43.;
    float2 g = UV*16., c = floor(g), u = g-c-.5;
    float3 h = frac(sin(float3(dot(c,float2(127.1,311.7)), dot(c,float2(269.5,183.3)), dot(c,float2(419.2,371.9))) + s)*43758.5453);
    float beat = Now*(2.1 + 1.7*h.x) + h.y, age = frac(beat);
    float2 o = u - .62*(frac(sin(float2(h.z*91. + floor(beat)*17.3, h.x*57. + floor(beat)*29.1) + s)*43758.5453) - .5);
    float r = length(o), pix = PerPixel*16., wide = max(.07, pix*.9), born = .035 + pix*.35;
    float spot = exp(-r*r/(born*born))*smoothstep(.30, .02, age), ring = smoothstep(wide, 0., abs(r - .44*sqrt(age)))*(1.-age)*(1.-age)*.55;
    mask = lerp(saturate(spot + ring*saturate(.10/wide + .2)), .10, smoothstep(.35, 1.1, pix));
    sheen = 1.75;
    tint = float3(.90,.955,1.);
}
else if (Style < .5)
{
    // Shutter streak. The leading meniscus catches a short highlight.
    // The short exposure has a soft tail. Only the meniscus can
    // carry a sharp catch light, even when wind stretches the streak.
    float tail = smoothstep(-1.,-.06,p.y)*(1.-smoothstep(.47,1.,p.y));
    float w = .28+.57*tail;
    float glint = smoothstep(.25,.69,p.y)*(1.-smoothstep(.68,.91,p.y));
    mask = tail*(1.-smoothstep(.025,w,abs(p.x)));
    sheen = .61 + .42*tail + .55*glint;
    tint = float3(.78,.89,1.);
}
else if (Style < 1.5)
{
    // Irregular rim and soft translucent core for tumbling ice: no edge, and never closed.
    float corners = abs(p.x*p.x*p.x - 3.*p.x*p.y*p.y);
    mask = .72*exp(-3.4*(d + corners*.54))*saturate(4.*(1. - d));
    sheen = 1.07 - .29*p.x + .12*p.y;
    tint = float3(.87,.94,1.);
}
else if (Style > 69.)
{
    // In the thick of a dust storm: a torn bank of dust running over the ground. Its lower part is in the earth.
    float s = frac(Style)*31.;
    float2 q = float2(p.x*1.7+s, p.y*1.3);
    q += float2(.8*Grain(q*1.4+float2(0.,7.),s)-.4, .6*Grain(q*1.9,s)-.3);
    float n = .52*Grain(q*float2(1.5,2.2),s) + .29*Grain(q*float2(3.3,5.1),s) + .19*Grain(q*float2(7.1,11.),s);
    float2 rim = saturate(1.-p*p);
    float e = rim.x*rim.y;
    mask = smoothstep(.22,.80, n*(.45+.7*e))*smoothstep(0.,.5,e)*smoothstep(-.56,-.05, p.y+.25*(n-.5));
    sheen = .64 + .28*n;
    tint = float3(1.7,.9,.2);
}
else if (Style > 59.)
{
    // A rag of cloud under the base, dark, its edge torn by the wind.
    float s = frac(Style)*31.;
    float2 q = float2(p.x*2.2+s, p.y*1.1);
    q += float2(Grain(q*1.3+float2(0.,5.),s)-.5, .5*Grain(q*1.7+float2(3.,0.),s)-.25)*float2(.9,1.);
    // (No finer noise than this: a rag is seen under a flat angle, and small grains stood in it as rows of dashes.)
    float n = .60*Grain(q*1.6,s) + .28*Grain(q*float2(3.3,2.9)+float2(0.,2.),s) + .12*Grain(q*float2(6.1,4.9),s);
    float2 rim = saturate(1.-p*p);
    float e = rim.x*rim.y;
    mask = smoothstep(.30,.84, n*(.35+.9*sqrt(e)) + .10*p.y)*smoothstep(0.,.45,e);
    sheen = .52 + .22*(.5*p.y+.5)*n;
    tint = float3(.90,.955,1.);
}
else if (Style > 49.)
{
    // A curtain of rain a good way off: broad soft folds hanging down, denser and thinner, no two alike.
    float s = frac(Style)*53.;
    float n = .5 + .30*sin(p.x*4.3 + s + 1.3*sin(p.x*2.9 - s + .5*p.y)) + .15*sin(p.x*11.3 - s*2.1 + .8*sin(p.y*2.3 + s)) + .05*sin(p.x*17. + s*3.3 + 1.6*sin(p.y*2.1 - s));
    n *= .75 + .25*sin(p.y*3.1 + p.x*2. + s*1.9);
    mask = pow(saturate(1.-p.x*p.x), 1.5)*smoothstep(1., .1, p.y)*smoothstep(.12, 1., n);
    sheen = 1.3;
    tint = float3(.90,.955,1.);
}
else if (Style > 39.)
{
    // Spray off the ground: low smoke, dense at its foot, torn along the wind.
    float s = frac(Style)*47.;
    float n = .5 + .3*sin(p.x*5.3 + s + 1.9*sin(p.y*2.1 + s)) + .2*sin(p.x*13.1 - s*1.7 + 2.*sin(p.y*4.7 - s));
    mask = saturate(1.-p.x*p.x)*smoothstep(1., -.7, p.y + .5*n)*smoothstep(-1., -.8, p.y)*saturate(n);
    sheen = 1.5;
    tint = float3(.90,.95,1.);
}
else if (Style > 29.)
{
    // A sheet of rain: many streaks at once, each with a length, a height and a strength of its own, none reaching the rim of the sheet.
    float s = frac(Style)*61.;
    float x = UV.x*40., thick = max(.075, PerPixel*25.), sum = 0.;
    for (int k = 0; k < 3; ++k)
    {
        float at = x + k*8.37, c = floor(at);
        float3 h = frac(sin(float3(c*12.9898 + s + k, c*78.233 + s*1.7, c*39.425 + s*2.9 + k*5.1))*43758.5453);
        float run = .04 + .09*h.x, mid = lerp(run, 1.-run, h.y), off = abs(at - c - lerp(.2, .8, h.z));
        float a = (UV.y - mid)/run;
        sum += smoothstep(thick, thick*.25, off)*saturate(1.-a*a)*(.35 + .65*h.x)*saturate(.075/thick + .25);
    }
    mask = saturate(sum)*saturate(1.-p.x*p.x);
    sheen = 1.55;
    tint = float3(.90,.955,1.);
}
else if (Style > 19.)
{
    // A drop bursting on the ground: a low crown with an uneven lip that rises and spreads. The fraction is its age, the ones its seed.
    float age = frac(Style), up = .5*(p.y+1.);
    float lip = (up - (.25 + 1.1*age)*(1.-.9*p.x*p.x))/.16;
    mask = saturate(exp(-lip*lip)*(.35 + .65*abs(sin(7.*atan2(p.y+1.001, p.x) + 9.*floor(Style)))) + .55*exp(-p.x*p.x*3.3 - up*up*8.2))
        *saturate(1.-p.x*p.x)*smoothstep(0.,.06,up)*saturate(1.-.9*p.y*p.y);
    sheen = 1.7;
    tint = float3(.9,.95,1.);
}
else if (Style > 5.5)
{
    // A puff of a dust devil: round, soft, torn at its rim, every one different.
    float s = frac(Style)*41.;
    float r = length(p);
    float n = .5 + .28*sin(p.x*4.1 + s + 1.7*sin(p.y*3.3 + s*1.3)) + .22*sin(p.y*7.7 - p.x*4.9 + s*2.1);
    mask = pow(saturate(1.-r), 1.5)*(.45 + .85*n);
    sheen = .8;
    // Coarse sand about its foot; fine dust in the sun is paler than the ground it was lifted from.
    float3 fine = lerp(Earth.rgb, dot(Earth.rgb, .3333)*float3(1.25,1.02,.80), .45);
    tint = Style > 6.99 ? Earth.rgb*.40 : fine*.62;
}
else if (Style > 4.5)
{
    // A grain of sand, no more than a short soft dash.
    mask = (1.-smoothstep(.1,1.,abs(p.x)))*(1.-p.y*p.y);
    sheen = .8;
    tint = Earth.rgb*.553;
}
else if (Style > 2.5)
{
    // Sand creeping over the ground: thin threads lying along the wind, each bent and torn at its own places (the fraction of the style is the seed).
    float s = frac(Style)*57.;
    float x = p.x + .22*sin(p.y*2.6 + s) + .10*sin(p.y*6.1 + s*2.3);
    float n = 0.;
    for (int i = 0; i < 6; ++i)
    {
        float at = (i - 2.5)*.27 + .15*sin(s*(1.7 + i) + p.y*(1.9 + .8*i)), wide = .055 + .04*sin(s*3.1 + i*2.);
        float thread = (x - at)/wide;
        n += exp(-thread*thread)*smoothstep(.30, .95, .5 + .3*sin(p.y*(3.3 + 1.3*i) + s*(2.1 + i)) + .2*sin(p.y*(8.7 + 2.*i) - s*1.3))*(.55 + .45*sin(s*(5.3 + i)));
    }
    float2 edge = 1.-p*p;
    mask = edge.x*edge.y*edge.y*saturate(n);
    sheen = .74; // no paler than the sand it comes from
    tint = Earth.rgb*.553;
}
else
{
    // Thin, broken lip of a rain impact spreading across the ground.
    float radius = length(p);
    float arc = smoothstep(.55,.78,radius)*(1.-smoothstep(.78,.96,radius));
    mask = arc*(.47+.53*smoothstep(-.73,.28,p.x*p.y*2.+.12*p.y));
    sheen = 1.26;
    tint = float3(.66,.82,.94);
}
if (Snowy) { tint = float3(.86,.92,1.); }
Alpha = saturate(mask * Payload.y) * (Style > 39. && Style < 89. ? Behind : 1.);
// (SurfaceState.z: a downpour, under a storm that lets no sun through. Sheets: tells the game that these forms are here.)
float sun = saturate(SurfaceWater.z) * (1. - .70*saturate(SurfaceState.z*Sheets));
// (In the thick of a dust storm, Earth.w, the sand underfoot gets as little light as the land it runs over.)
if (!Snowy && Style > 2.5 && Style < 5.6) { sun *= 1. - .65*saturate(1.6*Earth.w); }
float3 light = 4.8 + 12100.*sun;
// Water has no light of its own: a drop shows, upside down, all that stands before it. Take that from the picture, so rain is pale before a dark
// cloud, dark before a bright one, and flares with the lightning.
bool Wet = !Snowy && (Style < .5 || Style > 18. || (Style > 1.5 && Style < 2.5));
if (Wet && Sheets > .5)
{
    float3 a = sqrt(max(See0,0.)) + sqrt(max(See1,0.)) + sqrt(max(See2,0.)) + sqrt(max(See3,0.)) + sqrt(max(See4,0.)) + sqrt(max(See5,0.));
    a = a*a*(1.25/36.);
    light = lerp(dot(a, float3(.25,.6,.15)), a, Style > 69. ? 0. : .5);
    if (Style < .5) { sheen *= 1. + .5*saturate(SurfaceState.z); }
}
else if (!Snowy && Style > .5 && Style < 1.5 && Sheets > .5) { light = FlakeLight; sheen = 1. - .10*p.x + .06*p.y; tint = float3(.98,1.,1.03); }
return tint * light * sheen;
#undef Grain
"""


def collection():
    import unreal
    from build_content import ASSETS, TOOLS
    ASSETS.make_directory(FOLDER)
    path = f"{FOLDER}/{NAME}"
    if ASSETS.does_asset_exist(path):
        asset = ASSETS.load_asset(path)
    else:
        asset = TOOLS.create_asset(NAME, FOLDER, unreal.MaterialParameterCollection,
                                   unreal.MaterialParameterCollectionFactoryNew())
    if not asset:
        raise RuntimeError(f"Failed to load {path}")
    vectors = list(asset.get_editor_property("vector_parameters"))
    have = {str(v.get_editor_property("parameter_name")) for v in vectors}
    missing = [name for name in VECTORS if name not in have]
    if missing:
        # Added behind the others: materials know the old ones by their own ids.
        for name in missing:
            param = unreal.CollectionVectorParameter()
            param.set_editor_property("parameter_name", name)
            param.set_editor_property("default_value", unreal.LinearColor(*VECTORS[name]))
            vectors.append(param)
        asset.set_editor_property("vector_parameters", vectors)
        if not ASSETS.save_loaded_asset(asset, only_if_is_dirty=False):
            raise RuntimeError(f"Failed to save {path}")
    return asset


def water_node(material, y, existing=None):
    import unreal
    from build_content import expr
    node = existing or expr(material, unreal.MaterialExpressionCollectionParameter, -900, y)
    node.set_editor_property("collection", collection())
    node.set_editor_property("parameter_name", PARAM)
    return node


def fall_material():
    import unreal
    from build_content import material_asset, expr, custom_node, connect_property, finish
    m, path = material_asset(FOLDER, "M_Precipitation")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_TRANSLUCENT)
    m.set_editor_property("two_sided", True)
    m.set_editor_property("enable_responsive_aa", True)
    uv = expr(m, unreal.MaterialExpressionTextureCoordinate, -900, -375)
    params = expr(m, unreal.MaterialExpressionTextureCoordinate, -900, -130)
    params.set_editor_property("coordinate_index", 1)
    output = unreal.CustomMaterialOutputType
    state = expr(m, unreal.MaterialExpressionCollectionParameter, -900, 180)
    state.set_editor_property("collection", collection())
    state.set_editor_property("parameter_name", "SurfaceState")
    sheets = expr(m, unreal.MaterialExpressionScalarParameter, -900, 300)
    sheets.set_editor_property("parameter_name", "Sheets")
    sheets.set_editor_property("default_value", 1.)
    sees = []
    for i, (x, y) in enumerate(((.12, .10), (.50, .08), (.88, .10), (.30, .32), (.70, .32), (.50, .52), (.18, .93), (.42, .97), (.64, .95))):
        at = expr(m, unreal.MaterialExpressionConstant2Vector, -1500, 400 + 110*i)
        at.set_editor_property("r", x)
        at.set_editor_property("g", y)
        see = expr(m, unreal.MaterialExpressionSceneColor, -1200, 400 + 110*i)
        see.set_editor_property("input_mode", unreal.MaterialSceneAttributeInputMode.COORDINATES)
        if not unreal.MaterialEditingLibrary.connect_material_expressions(at, "", see, ""):
            raise RuntimeError("Scene colour takes no coordinates")
        sees.append((f"See{i}", see, ""))
    # Broad soft forms must not end in a line where they meet the ground.
    fade = expr(m, unreal.MaterialExpressionDepthFade, -1200, 1100)
    fade.set_editor_property("fade_distance_default", 220.)
    depth = expr(m, unreal.MaterialExpressionSceneDepth, -1200, 1220)
    toward = expr(m, unreal.MaterialExpressionCameraVectorWS, -1200, 1340)
    now = expr(m, unreal.MaterialExpressionTime, -1200, 1440)
    # Up at the eye and how far one sees (m); east there, on which side north lies and how high the eye is, plus one; where the eye is
    # in the wind (m) and how the rain leans (snow: the wind, m/s); the hue of the land upwind and how much sand or spray drifts low.
    given = []
    for i, (name, value) in enumerate((("Zenith", (0., 0., 1., 300.)), ("Axis", (1., 0., 0., 1.)), ("Where", (0., 0., 0., 0.)), ("Earth", (1.447, .940, .488, 0.)))):
        v = expr(m, unreal.MaterialExpressionVectorParameter, -1200, 1540 + 130*i)
        v.set_editor_property("parameter_name", name)
        v.set_editor_property("default_value", unreal.LinearColor(*value))
        given.append((name, v, "RGBA"))
    # How far the eye goes from one picture to the next (m). 0: the gusts are as they are to one who stands.
    smear = expr(m, unreal.MaterialExpressionScalarParameter, -1200, 2080)
    smear.set_editor_property("parameter_name", "Smear")
    smear.set_editor_property("default_value", 0.)
    # Where the eye is among the gusts (m), which go along with a fast ship. z: use it.
    ride = expr(m, unreal.MaterialExpressionVectorParameter, -1200, 2310)
    ride.set_editor_property("parameter_name", "Ride")
    ride.set_editor_property("default_value", unreal.LinearColor(0., 0., 0., 0.))
    # Seen from the air. x: no line at eye level; y: flakes lit from below where the ground is hidden; z: how much of the dust's hue is the air's.
    aloft = expr(m, unreal.MaterialExpressionVectorParameter, -1200, 2180)
    aloft.set_editor_property("parameter_name", "Aloft")
    aloft.set_editor_property("default_value", unreal.LinearColor(0., 0., 0., 0.))
    # The game fades the far forms itself; the engine's haze would swallow them.
    m.set_editor_property("use_translucency_vertex_fog", False)
    shader = custom_node(m, FALL_CODE, output.CMOT_FLOAT3,
                         [("UV", uv, ""), ("Payload", params, ""), ("SurfaceWater", water_node(m, 55), ""), ("SurfaceState", state, ""), ("Sheets", sheets, ""), ("Behind", fade, ""), ("Depth", depth, ""), ("Toward", toward, ""), ("Now", now, ""), ("Smear", smear, ""), ("Ride", ride, "RGBA"), ("Aloft", aloft, "RGBA")] + given + sees,
                         -440, -260, extra_outputs=[("Alpha", output.CMOT_FLOAT1)])
    connect_property(shader, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    connect_property(shader, "Alpha", unreal.MaterialProperty.MP_OPACITY)
    finish(m, path)
    unreal.log(f"[Weather] Local precipitation saved to {path}")


def lightning_material():
    import unreal
    from build_content import material_asset, expr, custom_node, connect_property, finish
    m, path = material_asset(FOLDER, "M_Lightning")
    m.set_editor_property("shading_model", unreal.MaterialShadingModel.MSM_UNLIT)
    m.set_editor_property("blend_mode", unreal.BlendMode.BLEND_ADDITIVE)
    m.set_editor_property("two_sided", True)
    # Seen through the rain and cloud in front of it.
    m.set_editor_property("apply_cloud_fogging", True)
    uv = expr(m, unreal.MaterialExpressionTextureCoordinate, -900, -300)
    along = expr(m, unreal.MaterialExpressionTextureCoordinate, -900, -150)
    along.set_editor_property("coordinate_index", 1)
    sources = [("UV", uv, ""), ("Along", along, "")]
    for i, (name, value) in enumerate((("Down", 2.), ("Glow", 5000.))):
        p = expr(m, unreal.MaterialExpressionScalarParameter, -900, i * 120)
        p.set_editor_property("parameter_name", name)
        p.set_editor_property("default_value", value)
        sources.append((name, p, ""))
    shader = custom_node(m, BOLT_CODE, unreal.CustomMaterialOutputType.CMOT_FLOAT3, sources, -440, -200)
    connect_property(shader, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    finish(m, path)
    unreal.log(f"[Weather] Lightning saved to {path}")



# Hot ground lifts the air in threads: far things near the horizon tremble, and low over a hot plain one sees strips of sky lying on it.
# Ahead: from the eye to the pixel. Zenith: up at the viewer, w the heat 0..1. Depth in cm.
HEAT_CODE = r"""
float2 At = GetDefaultSceneTextureUV(Parameters, 14);
float High = dot(-normalize(Toward), normalize(Zenith.xyz));
float PerPixel = ddy(High);
float Hot = saturate(Zenith.w) * smoothstep(15000., 90000., Depth) * exp(-High*High/(.028*.028));
float2 a = float2(At.x*1.7, High*2.6);
float t = Now;
float Slow = sin(a.x*61. + 2.1*sin(a.y*97. - t*2.3) + t*.9);
float2 Wave = float2(sin(a.y*410. - t*8.7 + 2.3*Slow), sin(a.x*173. + 1.9*sin(a.y*290. - t*6.1) + 2.*Slow + t*1.7));
float2 Shift = Wave * float2(.00055, .00105) * Hot * (.7 + .3*Slow);
float4 Seen = SceneTextureLookup(At + Shift, 14, false);
// The strip: what stands as far above the horizon as this pixel lies below it, seen upside down and stretched.
float Strip = saturate(Zenith.w) * smoothstep(90000., 240000., Depth) * smoothstep(-.0095, -.0055, High) * smoothstep(-.0004, -.0018, High);
if (Strip > .01 && abs(PerPixel) > 1.e-7)
{
    float2 Over = At + Shift*2. + float2(0., -1.6*High/PerPixel) * View.BufferSizeAndInvSize.zw;
    float Patch = smoothstep(.05, .75, .5 + .5*sin(a.x*23. + 1.7*sin(a.x*9.1 + a.y*140.) + t*.11) + .25*Wave.y);
    Seen = lerp(Seen, SceneTextureLookup(Over, 14, false), .72*Strip*Patch);
}
return Seen.rgb;
"""


def heat_material():
    import unreal
    from build_content import material_asset, expr, custom_node, connect_property, finish
    m, path = material_asset(FOLDER, "M_HeatHaze", fresh=True)
    m.set_editor_property("material_domain", unreal.MaterialDomain.MD_POST_PROCESS)
    picture = expr(m, unreal.MaterialExpressionSceneTexture, -900, 0)  # (its being here is what lets the code look the picture up)
    picture.set_editor_property("scene_texture_id", unreal.SceneTextureId.PPI_POST_PROCESS_INPUT0)
    depth = expr(m, unreal.MaterialExpressionSceneDepth, -900, 200)
    toward = expr(m, unreal.MaterialExpressionCameraVectorWS, -900, 330)
    now = expr(m, unreal.MaterialExpressionTime, -900, 430)
    zenith = expr(m, unreal.MaterialExpressionVectorParameter, -900, 530)
    zenith.set_editor_property("parameter_name", "Zenith")
    zenith.set_editor_property("default_value", unreal.LinearColor(0., 0., 1., 0.))
    node = custom_node(m, HEAT_CODE, unreal.CustomMaterialOutputType.CMOT_FLOAT3,
                       [("Picture", picture, "Color"), ("Depth", depth, ""), ("Toward", toward, ""), ("Now", now, ""), ("Zenith", zenith, "RGBA")], -440, 0)
    connect_property(node, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    finish(m, path)
    unreal.log(f"[Weather] Heat haze saved to {path}")


def main():
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    collection()
    fall_material()
    lightning_material()
    try:
        heat_material()
    except Exception as problem:  # an extra: the rain must not wait for it
        import unreal
        unreal.log_error(f"[Weather] heat haze not built: {problem}")


if __name__ == "__main__":
    main()
