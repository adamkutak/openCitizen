// The plants of the open country: leaves, needles, bark. Built into M_WildLeaf and M_WildBark by Tools/unreal/build_wild_plants.py.
// Leaves are cut out in the mesh itself, so nothing here is masked: cheap in Nanite, and right for its voxels far away.
//#part surface
// Pigment: scans of real leaves and bark. Every plant is a little its own, and whole groups differ from the next.
float own = frac(Rand*7.13), group = frac(sin(dot(floor(Seat.xy/2600.),float2(12.99,78.23)))*43758.5);
float3 color = Colour.rgb*Tint.rgb*lerp(.86,1.12,own);
#if LEAFY
color *= lerp(float3(1.,1.,1.),float3(1.16,1.03,.74),.55*own*group);
#endif
// The normal is packed in two channels; the third says how much light comes through a leaf, on bark how deep a crack is.
float2 tilt = (Packed.rg*2.-1.)*NormalForce;
Normal = normalize(float3(tilt,sqrt(saturate(1.-dot(tilt,tilt)))));
float level = saturate(dot(Facing,Rise));
#if LEAFY
float glow = saturate(Packed.b);
Through = color*lerp(float3(1.,1.,1.),float3(1.25,1.35,.55),.7)*glow*Tint.a;
Rough = lerp(.62,.44,saturate(level)); // (the upper side of a leaf is waxy)
AO = 1.;
#else
Through = 0.;
AO = lerp(1.,Packed.b,.85);
Rough = lerp(.95,.78,Packed.b);
// Moss and lichen on the foot of a trunk and on what lies level, more where the land is damp.
float moss = saturate(Moss)*saturate(.75*(1.-smoothstep(20.,170.,High))+.8*smoothstep(.35,.8,level))*smoothstep(.30,.62,Packed.b*.6+.4*own+.25*level);
color = lerp(color,float3(.055,.075,.018)*lerp(.8,1.3,own),moss);
Rough = lerp(Rough,.95,moss);
// (StillVoxels + 16, trees with leaves on them.) The twigs of a crown close by lie behind and under its leaves. Drawn as voxels each stood beside them, a point of the screen
// wide, and a third of every far crown was tan bark: red to green .85 in the lit leaves at 8 m, 1.03 at 500 m. All but the stem takes the leaves' colour with distance.
float3 aside = WP-Seat-Rise*High;
float twig = .85*step(.49,frac(.03125*StillVoxels))*smoothstep(2000.,7000.,Dist)*smoothstep(.022,.055,length(aside)/max(100.*(TallHere > .05 ? TallHere : Height)*Grown,5.));
color = lerp(color,lerp(float3(.038,.064,.020),float3(.024,.043,.018),saturate(Needles))*lerp(.86,1.12,own),twig);
#endif
// Rain darkens what soaks it up and makes leaves shine.
float wet = saturate(SurfaceWater.x)*lerp(.45,1.,level);
#if LEAFY
color *= lerp(1.,.86,wet); Rough = lerp(Rough,.24,wet);
#else
color *= lerp(1.,.62,wet); Rough = lerp(Rough,.48,wet);
#endif
// Dust settles, then snow, on what faces the sky.
float dust = saturate(SurfaceState.y)*smoothstep(.2,.8,level)*(1.-wet);
color = lerp(color,float3(.42,.30,.19),.55*dust);
float snow = saturate(SurfaceWater.y)*smoothstep(.28,.66,level+.22*(Packed.r-.5));
float3 white = float3(.80,.83,.87);
#if LEAFY
#else
// (The foot of a trunk lies in the snow of the wood's floor and is as white as that: needles show through it.)
float foot = step(.45,frac(.125*StillVoxels))*saturate(SurfaceWater.y)*(1.-smoothstep(16.,46.,High+16.*(Packed.b-.5)+9.*own));
snow = max(snow,.90*foot); white = lerp(white,float3(.73,.71,.69),foot);
#endif
color = lerp(color,white,snow);
Through *= 1.-.85*snow; Rough = lerp(Rough,.72,snow);
Normal = normalize(lerp(Normal,float3(0.,0.,1.),.7*snow));
// A crown is light on top and dark within and below, where the light of the sky no longer comes. Far off the gaps between leaves are lost with their
// shadows: there the crown as a whole has its lit and its dark side, no two of them are alike, and hardly any light comes through.
// (Without this a wood from the air was one pale lawn: spread of its brightness .23, that of real trees standing one by one .37 and more.)
float far = smoothstep(15000.,90000.,Dist);
float tallest = max(100.*(TallHere > .05 ? TallHere : Height)*Grown,5.), up = saturate(High/tallest);
float roof = smoothstep(.12,.90,up);
Shine = .28;
#if LEAFY
// (That one normal for the whole crown must not bring the gloss of a single needle: it shone toward the sun like a polished ball, and whole woods turned white, from 100 m on. So from where a crown is drawn as voxels, and only toward the sun: seen across a wood at 27 degrees of sun, lit crowns were green at 74 degrees from it and white at 35. StillVoxels + 8.)
// (From above one looks down past the sun: at 25 degrees down the gloss was still there and the angle to the sun already too wide for the first range. So a wider one, from 100 m on, where no approved view of a wood from inside has a crown.)
float sunward = -dot(normalize(Parameters.CameraVector),ResolvedView.AtmosphereLightDirection[0].xyz);
float dull = max(smoothstep(3000.,12000.,Dist)*smoothstep(.40,.72,sunward),smoothstep(10000.,20000.,Dist)*smoothstep(.05,.42,sunward))*step(.45,frac(.0625*StillVoxels));
// (StillVoxels + 32, -EvenCrowns.) Only toward the sun it left a border: a dry spruce wood with the sun at its side was pale grey on one half of the picture and dark green on the other. So from 100 to 200 m on the gloss goes whichever way one looks.
dull = max(dull,smoothstep(10000.,20000.,Dist)*step(.49,frac(.015625*StillVoxels)));
Rough = lerp(Rough,.97,dull); Shine = lerp(.28,.03,dull);
#endif
color *= FarShade < .79 ? lerp(lerp(.70,1.,roof),lerp(.26,1.12,roof)*lerp(.62,1.38,frac(Rand*3.77)),far)*lerp(1.,FarShade,far) : lerp(1.,FarShade,far);
#if LEAFY
Through *= lerp(lerp(.55,1.,roof),.30*roof,far);
float3 out3 = WP-Seat-Rise*High;
float3 ball = normalize(out3/(.20*tallest)+Rise*(.25+1.3*up*up));
Normal = normalize(lerp(Normal,TransformWorldVectorToTangent(Parameters.TangentToWorld,ball),(FarShade < .79 ? .8 : 0.)*far*(1.-.7*snow)));
#endif
return color;
//#part wind
// The whole plant leans with the wind and swings back at its own pace (long trees slowly), its twigs nod, its leaves tremble.
float3 blow = SurfaceWind.xyz-Rise*dot(SurfaceWind.xyz,Rise);
float force = length(blow), gust = saturate(SurfaceWind.w);
float3 sunk = 0.;
#if LEAFY
#else
sunk = -Rise*(step(.45,frac(.125*StillVoxels))*saturate(SurfaceWater.y)*15.*(1.-smoothstep(12.,55.,High))*smoothstep(28.,75.,length(WP-Seat-Rise*High)));
#endif
if (force < .05) { return sunk; }
float3 along = blow/force;
float tall = max(100.*Height*Grown,20.), up = clamp(High/tall,0.,1.6), strength = saturate(force/22.);
// (By its own place, not by the wind's direction times the place: a world's radius from the middle a turn of a thousandth of a degree was half a swing, and a crown stood elsewhere in every frame.)
float phase = frac(.25*StillVoxels) > .4 ? 6.2832*(Rand+dot(frac(Seat/7000.),float3(1.,1.,1.))) : 6.2832*Rand+dot(Seat,along)*.0009;
float pace = 6.2832/(.55+.105*sqrt(tall));
float swing = sin(Time*pace-phase)+.45*sin(Time*pace*1.73-2.1*phase);
float lean = tall*Bend*up*up*strength*(.35+.55*gust+.30*swing*(.4+gust));
float3 nod = float3(sin(Time*3.1+WP.x*.013+phase),sin(Time*2.7+WP.y*.015),sin(Time*3.6+WP.z*.017+phase));
float reach = saturate(up)*saturate(length(WP-Seat-Rise*High)/max(.22*tall,15.)); // (out on the branches)
float3 shift = along*lean-Rise*.35*lean*up+nod*(Twig*strength*reach*(.4+gust));
#if LEAFY
float3 leaf = WP*.21;
shift += sin(Time*float3(11.3,9.7,13.1)+leaf.yzx+leaf*1.7)*(Leaf*strength*(.3+.7*gust));
#endif
// (A crown drawn as voxels does not move. Told of a sway it does not make, the smoothing over time wipes it into pale smoke. Voxels are known by the vertex colour's alpha.)
return sunk+shift*(1.-step(.25,frac(.5*StillVoxels))*step(Flat,.997));
