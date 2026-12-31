// The ground of the open country, from boot height to orbit (material M_PlanetGround_Country).
//
// Every patch brings pictures of itself: which way it faces and its snow (TDetail), its colour from
// above and the share of trees (TCountry), and what lies there: rock, stones, sand, plants, the rest
// bare soil (TLayers). The scans only give those colours their grain. A scan is drawn at a size that
// grows with the distance, four times larger for every four times farther, two sizes at once and
// crossing over; so there is grain a pixel wide everywhere and no scan is ever seen as a grid.
//
// Scans are laid along the planet's own patch grid (whole tiles to a patch), and on steep ground along
// its walls, with height as the other direction. Nothing here needs an absolute position.

// What stands on the ground, as a picture lying on it: as much longer as the ground is seen flatter, along fixed ways, two at a time, that do not turn
// with the eye (they would swim), by the slope the eye meets and not by the level.
struct FUpright
{
    float3 along0, along1, across0, across1, lift; float into, step0, more;
    void Set(float3 toEye, float3 N, float3 up, float3 axisU, float3 axisV, float tall)
    {
        float2 view = float2(dot(toEye,axisU),dot(toEye,axisV));
        float turn = atan2(view.y,view.x)*(16./3.14159265), first = floor(turn), longer = clamp(log2(tall/max(abs(dot(toEye,N)),.015)),0.,3.);
        into = smoothstep(.15,.85,turn-first); step0 = floor(longer); more = longer-step0; lift = up;
        along0 = axisU*cos(first*(3.14159265/16.))+axisV*sin(first*(3.14159265/16.)); along1 = axisU*cos((first+1.)*(3.14159265/16.))+axisV*sin((first+1.)*(3.14159265/16.));
        across0 = cross(up,along0); across1 = cross(up,along1);
    }
    float At(FPlanetTone Tone, float3 P, float size, float salt)
    {
        float cells = floor(TILE_CM/size+.5), two[2] = {0.,0.};
        [unroll] for (int d=0;d<2;++d)
        {
            float3 along = d==0 ? along0 : along1; float x = dot(P,round(cells*(d==0 ? across0 : across1))); float2 one;
            [unroll] for (int z=0;z<2;++z)
            {
                float part = exp2(-(step0+z)); // (whole numbers of cells round the tile, or a seam runs through the country)
                one[z] = Tone.At(float3(x,dot(P,round(cells*part*along)),dot(P,round(cells*part*lift)))/cells,size,salt+z);
            }
            two[d] = lerp(one.x,one.y,more);
        }
        return lerp(two[0],two[1],into)-.5;
    }
};
struct FGrain
{
    float3 tint;   // the scan's colour over its own mean
    float3 lean;   // how it turns the normal, in planet axes
    float ao, rough, high;
};

struct FCountry
{
    float2 at;      // the place on the patch grid, in tiles of the finest size, from the patch's corner
    float2 corner;  // the patch's corner in the same tiles, a whole number
    float2 atX, atY;
    float rise, riseX, riseY; // height in the same tiles
    float3 axisU, axisV, up;
    float wall;     // share of the wall projection
    float4 ways;    // how much of it is laid along u, v, and between them (4u+3v)/5 and (3u-4v)/5
    float size0, size1, fade; // the two sizes, as powers, and how far into the second

    // Whole-number turns keep the pattern joined from patch to patch: 3-4-5 triangles.
    float2 Turn(float2 p, float which) { return which < .5 ? p : which < 1.5 ? float2(3.*p.x+4.*p.y, 3.*p.y-4.*p.x)*.2 : float2(4.*p.x-3.*p.y, 4.*p.y+3.*p.x)*.2; }
    float2 Back(float2 g, float which) { return which < .5 ? g : which < 1.5 ? float2(3.*g.x-4.*g.y, 3.*g.y+4.*g.x)*.2 : float2(4.*g.x+3.*g.y, 4.*g.y-3.*g.x)*.2; }

    void Side(Texture2D D, Texture2D N, Texture2D A, SamplerState S, float span, float w, float from, float on, float onX, float onY, float3 axis, inout FGrain g)
    {
        float2 uv = float2(from - span*floor(from/span) + on, -rise)/span, dx = float2(onX,-riseX)/span, dy = float2(onY,-riseY)/span;
        g.tint += w*Texture2DSampleGrad(D,S,uv,dx,dy).rgb;
        float2 n = Texture2DSampleGrad(N,S,uv,dx,dy).rg*2.-1.;
        g.lean += w*(axis*n.x - up*n.y);
        float4 a = Texture2DSampleGrad(A,S,uv,dx,dy);
        g.ao += w*a.r; g.rough += w*a.g; g.high += w*a.a;
    }
    void Tap(Texture2D D, Texture2D N, Texture2D A, SamplerState S, float size, float much, float tiles, inout FGrain g)
    {
        float span = exp2(2.*size)*tiles;
        float third = fmod(size+.5,3.);
        float which = third < 1. ? 0. : third < 2. ? 1. : 2.;
        [branch] if (wall < .995)
        {
            // (A turned place is a fifth of a whole number, so five spans can be cut off exactly.)
            float2 near = corner - 5.*span*floor(corner/(5.*span)) + at;
            float2 uv = Turn(near,which)/span, dx = Turn(atX,which)/span, dy = Turn(atY,which)/span;
            float w = much*(1.-wall);
            g.tint += w*Texture2DSampleGrad(D,S,uv,dx,dy).rgb;
            float2 n = Back(Texture2DSampleGrad(N,S,uv,dx,dy).rg*2.-1.,which);
            g.lean += w*(axisU*n.x+axisV*n.y);
            float4 a = Texture2DSampleGrad(A,S,uv,dx,dy);
            g.ao += w*a.r; g.rough += w*a.g; g.high += w*a.a;
        }
        [branch] if (wall*ways.x > .005) { Side(D,N,A,S,span,much*wall*ways.x,corner.x,at.x,atX.x,atY.x,axisU,g); }
        [branch] if (wall*ways.y > .005) { Side(D,N,A,S,span,much*wall*ways.y,corner.y,at.y,atX.y,atY.y,axisV,g); }
        [branch] if (wall*(ways.z+ways.w) > .005)
        {
            float2 from = corner - 5.*span*floor(corner/(5.*span)), p = float2(.8,.6), q = float2(.6,-.8);
            [branch] if (wall*ways.z > .005) { Side(D,N,A,S,span,much*wall*ways.z,dot(from,p),dot(at,p),dot(atX,p),dot(atY,p),axisU*p.x+axisV*p.y,g); }
            [branch] if (wall*ways.w > .005) { Side(D,N,A,S,span,much*wall*ways.w,dot(from,q),dot(at,q),dot(atX,q),dot(atY,q),axisU*q.x+axisV*q.y,g); }
        }
    }
    // bold: how much of the scan's contrast is left at four times the size (a blade of grass is no hill, a crack in rock is one).
    FGrain Read(Texture2D D, Texture2D N, Texture2D A, SamplerState S, float tiles, float bold)
    {
        FGrain g = (FGrain)0;
        [branch] if (fade < .995) { Tap(D,N,A,S,size0,1.-fade,tiles,g); }
        [branch] if (fade > .005) { Tap(D,N,A,S,size1,fade,tiles,g); }
        float3 mean = Texture2DSampleLevel(D,S,float2(.5,.5),14.).rgb;
        float keep = lerp(pow(bold,size0),pow(bold,size1),fade);
        g.tint = lerp(1.,clamp(g.tint/max(mean,.004),.12,3.2),keep);
        g.lean *= keep;
        g.ao = lerp(1.,g.ao,keep);
        return g;
    }
};

#include_running
// (The share of the ground a wood covers as seen from here, at a crown's trunk: the crown's own place on the patch's picture.)
#define CROWN_WOOD Texture2D CrownMap, SamplerState CrownPoints, float2 hereUV, float4 cellUV, float2 mapTexels, float aslantBy,
#define CROWN_WOOD_AT(u,v) Texture2DSampleLevel(CrownMap,CrownPoints,(saturate(hereUV-(u)*cellUV.xy-(v)*cellUV.zw)*(mapTexels-1.)+.5)/mapTexels,0.).a
// (aslantBy below nought: so many trees to the share of wood, as they stand; else what they hide.)
#define CROWN_STANDS(u,v) (aslantBy<0. ? saturate(-aslantBy*CROWN_WOOD_AT(u,v)) : saturate(1.30*(1.-exp(-aslantBy*CROWN_WOOD_AT(u,v)))))
#include_crowns
// (The same for trees that stand: stood_crowns.hlsl.)
#define STOOD_WOOD CROWN_WOOD
#define STOOD_PASS CrownMap,CrownPoints,hereUV,cellUV,mapTexels,aslantBy,
#define STOOD_STANDS(u,v) CROWN_STANDS(u,v)
#define STOOD_HERE saturate(-aslantBy*CROWN_WOOD_AT(0.,0.))
#include_stood
#include_tufts
#include_grain
float far = Dist*.01;
float2 edgeUV = (UV3*(Texels-1.)+.5)/Texels;
float4 finer = Texture2DSample(TDetail,TDetailSampler,edgeUV);
float2 countryUV = (UV3*(CountryTexels-1.)+.5)/CountryTexels;
float4 country = Texture2DSample(TCountry,TDetailSampler,countryUV);
float4 layers = Texture2DSample(TLayers,TDetailSampler,countryUV);
// Past the patch's edge hangs the strip that closes the gap to a coarser neighbour. The pictures end at the edge, and their last row
// drawn down a strip is a fan of straight stripes: there only their broad means count, and the light falls on the drawn face.
float2 past = max(-UV3,UV3-1.);
float strip = step(.00001,max(past.x,past.y))*(1.-step(.9,W.r)); // (the rock skin may lean out over the edge)
[branch] if (strip>.5)
{
    finer = Texture2DSampleLevel(TDetail,TDetailSampler,edgeUV,4.);
    country = Texture2DSampleLevel(TCountry,TDetailSampler,countryUV,3.);
    layers = Texture2DSampleLevel(TLayers,TDetailSampler,countryUV,3.);
}
// Finer pictures of the same patch come in over half a second: what stood there before goes on until then.
[branch] if (Blend<.999)
{
    float2 there = OldWindow.xy+UV3*OldWindow.z; // (a patch that takes the place of a larger one: which part of that one's pictures it covers)
    float2 oldUV = (there*(TexelsOld-1.)+.5)/TexelsOld, oldCountryUV = (there*(CountryTexelsOld-1.)+.5)/CountryTexelsOld;
    finer = lerp(Texture2DSampleLevel(TDetailOld,TDetailSampler,oldUV,strip>.5 ? 4. : 0.),finer,Blend);
    country = lerp(Texture2DSampleLevel(TCountryOld,TDetailSampler,oldCountryUV,strip>.5 ? 3. : 0.),country,Blend);
    layers = lerp(Texture2DSampleLevel(TLayersOld,TDetailSampler,oldCountryUV,strip>.5 ? 3. : 0.),layers,Blend);
}
country.rgb *= country.rgb;

float2 slant = (finer.rg*255.-128.)/127.;
float3 N = normalize(East.rgb*slant.x+North.rgb*slant.y+Up.rgb*sqrt(saturate(1.-dot(slant,slant))));
float3 patchM = PatchOffsetM.rgb + .01*GetPositionPrimitiveSpace(Parameters);
float3 up = normalize(WP.rgb+patchM);
// Where a patch meets a coarser one across a step, a strip hangs from its edge. It carries the picture of the flat ground above:
// known by the drawn face standing upright while the picture says level, and then drawn as the bare rock of a broken edge.
// (Taken from the place beside the camera: far from the middle of the world the place on the patch is only known by rounded steps.)
float3 besideM = .01*GetTranslatedWorldPosition(Parameters);
float3 drawn = cross(ddx(besideM),ddy(besideM));
drawn = dot(drawn,drawn)>0. ? normalize(drawn) : N;
drawn *= dot(drawn,N)<0. ? -1. : 1.;
float skin = step(.9,W.r); // the rock of a steep face, drawn as a body of its own (PlanetCliff.h)
float hangs = (1.-skin)*(1.-smoothstep(.30,.50,abs(dot(drawn,up))))*(1.-smoothstep(.55,.75,dot(drawn,N)));
N = normalize(lerp(N,drawn,max(hangs,strip*(1.-smoothstep(.80,.97,dot(drawn,N))))));
[branch] if (skin>.5) { N = normalize(VN); }
float level = dot(N,up);
float height = UV2.y;
float3 P = Tone.TileF3(fmod(WP.rgb,TILE_CM*.01)*100.+patchM*100.);
// The country's points lie tens of metres apart, and far off the rim of a clearing runs smooth from one to the next. Looked up a little
// aside, by the width of a stand and of a tree, it breaks into tongues, islands and single crowns as the planted one does.
[branch] if (StandOn>.5 && far>1800. && max(skin,strip)<.5)
{
    float3 loose = Tone.TileF3(fmod(WP.rgb,TILE_CM*.08)*12.5+patchM*12.5);
    float2 asideM = 95.*float2(Tone.At(loose,2400.,95.)-.5,Tone.At(loose,2400.,96.)-.5)+58.*float2(Tone.At(P,2600.,97.)-.5,Tone.At(P,2600.,98.)-.5);
    float2 there = saturate(UV3+smoothstep(1800.,4200.,far)*asideM/max(Grid.z*TileM,1.));
    float2 thereUV = (there*(CountryTexels-1.)+.5)/CountryTexels, wideX = ddx(countryUV), wideY = ddy(countryUV);
    float4 other = Texture2DSampleGrad(TCountry,TDetailSampler,thereUV,wideX,wideY);
    country = float4(other.rgb*other.rgb,other.a);
    layers = Texture2DSampleGrad(TLayers,TDetailSampler,thereUV,wideX,wideY);
}

FCountry c;
c.corner = Grid.xy;
c.at = UV3*Grid.z;
c.atX = ddx(c.at); c.atY = ddy(c.at);
c.rise = (GridW + dot(patchM-PatchOffsetM.rgb,Up.rgb))/TileM;
c.riseX = ddx(c.rise); c.riseY = ddy(c.rise);
c.axisU = AxisU.rgb; c.axisV = AxisV.rgb; c.up = up;
// (On the rock skin the face as it is drawn decides: at a broken edge the rounded one leans, and the scan ran down the side in streaks.)
float3 laid = skin>.5 && dot(drawn,drawn)>.5 ? normalize(lerp(N,drawn*(dot(drawn,N)<0. ? -1. : 1.),.75*(1.-smoothstep(60.,220.,far)))) : N;
float2 side = abs(float2(dot(laid,AxisU.rgb),dot(laid,AxisV.rgb)));
// (How steep it is decides, not how squarely it faces one side of the grid: slopes that face a corner used to be painted from above up
// to the upright, and the rock ran down them in streaks. Where a face turns from one side to the other the two cross over.)
float alongU = smoothstep(-.10,.10,side.y-side.x);
c.ways = float4(alongU,1.-alongU,0.,0.);
// (Cures.y, -WallWays: with two sides alone a face that looks at a corner of the grid had the scan sheared to twice its length, slanting streaks. Two more between them, 3-4-5 triangles again.)
[branch] if (Cures.y>.5)
{
    float2 lying = float2(-dot(laid,AxisV.rgb),dot(laid,AxisU.rgb)); lying /= max(length(lying),1.e-4);
    float4 fits = abs(float4(lying.x,lying.y,dot(lying,float2(.8,.6)),dot(lying,float2(.6,-.8))));
    c.ways = saturate(1.+(fits-max(max(fits.x,fits.y),max(fits.z,fits.w)))/.06); c.ways /= dot(c.ways,1.);
}
c.wall = smoothstep(.60,.76,sqrt(saturate(1.-dot(laid,up)*dot(laid,up))));
c.wall = Probe>3.5 ? 1. : c.wall; // (Probe draws one part of the ground bare, to find a fault; the game leaves it at nought)
float size = clamp(.5*log2(max(far,.01)/4.5),0.,6.);
c.size0 = floor(size);
c.size1 = min(c.size0+1.,6.);
c.fade = smoothstep(.15,.85,size-c.size0);

// What lies here. The trees' litter covers soil and plants under them.
float snow = finer.a*(1.-hangs);
layers = lerp(layers,float4(1.,0.,0.,0.),hangs);
country.a *= 1.-hangs;
country.rgb *= lerp(1.,.72,hangs);
float hollow3 = 0.;
[branch] if (skin>.5)
{
    // Rock on what is steep; on ledges and at the foot what lies on the ground round about, so that sand, moss and grass are where the
    // place has them; scree where stones came to rest. The picture seen from above knows only one of all these to a wall.
    float own = smoothstep(.02,.25,W.b), rubble = UV1.y;
    float4 roundabout = Texture2DSampleLevel(TLayers,TDetailSampler,countryUV,4.5), hueAbout = Texture2DSampleLevel(TCountry,TDetailSampler,countryUV,4.5);
    hueAbout.rgb *= hueAbout.rgb;
    float fray = Tone.At(P,150.,73.)*.6+Tone.At(P,40.,74.)*.4-.5;
    float steepRock = 1.-smoothstep(.66,.84,level+.22*fray);
    float3 along = float3((c.corner-2000.*floor(c.corner/2000.)+c.at)*TileM*100.,height*7.);
    along -= TILE_CM*floor(along/TILE_CM);
    float streak = smoothstep(.50,.74,Tone.At(along,190.,71.)*.6+Tone.At(along,70.,72.)*.4)*lerp(.55,1.,UV0.x);
    float t = saturate(UV1.x+.16*fray)*2.;
    float3 stone = t<1. ? lerp(float3(.36,.145,.072),float3(.46,.215,.108),t) : lerp(float3(.46,.215,.108),float3(.58,.35,.205),t-1.);
    stone = lerp(country.rgb*lerp(.78,1.22,saturate(UV1.x)),lerp(stone,country.rgb,.30),Arid);
    stone *= 1.-lerp(.22,.42,Arid)*streak;
    float4 lies = float4(roundabout.r*.35,roundabout.g+roundabout.r*.35,roundabout.b,roundabout.a);
    lies = lerp(lies,float4(1.,0.,0.,0.),steepRock);
    float stones = saturate(rubble*1.25-.25+.5*fray*rubble);
    lies = lerp(lies,lerp(float4(.12,.80,.08*roundabout.b,.10*roundabout.a),float4(.06,.46,.44,0.),Arid),stones); // (the stones themselves are meshes: gravel and sand between them)
    float3 tone = lerp(hueAbout.rgb,stone,saturate(steepRock+.75*stones));
    layers = lerp(layers,lies,own);
    country.rgb = lerp(country.rgb,tone,own);
    country.a *= 1.-own*steepRock;
    snow *= lerp(1.,smoothstep(.45,.80,level),own);
    hollow3 = own*UV0.y;
}
// (Its edge frays: it lies where the wind drops it, not under the last twig.)
float tuft = Tone.At(P,260.,33.), tuftWide = Tone.At(P,900.,34.);
float litter = smoothstep(.10,.75,country.a+Humus*(1.-Arid)*country.a*.8*(tuft*.4+tuftWide*.6-.42))*.94;
float bed = Humus*(1.-Arid)*litter*(1.-layers.r);
float w[6];
w[0] = layers.r; w[1] = layers.g; w[2] = layers.b;
w[3] = layers.a*(1.-litter);
w[4] = (layers.a+saturate(1.-dot(layers,1.)))*litter;
w[5] = saturate(1.-dot(layers,1.))*(1.-litter);
// A wood makes its own ground, on river sand and gravel too: needles, leaves and what became of them, dark and brown.
w[4] += bed*(layers.b+.6*layers.g); w[2] *= 1.-bed; w[1] *= 1.-.6*bed;
country.rgb = lerp(country.rgb,lerp(float3(.052,.038,.025),float3(.092,.066,.041),tuftWide)*lerp(.8,1.2,tuft),.88*bed);
// The middle sizes, from a bush to a hillside: too fine for the picture of a patch far off, too coarse for the scans. Each is drawn
// where neither has it, and only while it is wider than a few points of the screen; so land stays land from 200 m to 20 km.
const float K = 8.; // (the same noise in a cube 25 km wide)
float point1 = far*.0011, sum = 0.;
float3 middleLean = 0., wide = 0.;
[branch] if (StandOn>.5 && far>120.)
{
    wide = Tone.TileF3(fmod(WP.rgb,TILE_CM*.01*K)*(100./K)+patchM*(100./K));
    float texelM = TileM*Grid.z/max(CountryTexels-1.,1.);
    const float across[5] = {7.,17.,41.,100.,240.};
    float enters = smoothstep(120.,220.,far);
    [unroll] for (int k=0;k<5;++k)
    {
        float shown = (1.-smoothstep(.14,.40,point1/across[k]))*(1.-smoothstep(5.,14.,across[k]/texelM))*(k<2 ? smoothstep(120.,320.,far) : enters);
        [branch] if (shown>.01)
        {
            float4 one = Tone.AtGrad(wide,across[k]*(100./K),81.+k);
            sum += shown*(one.w-.5)*(k<2 ? .34 : .62);
            middleLean -= shown*one.xyz*(k<2 ? .07 : .05);
        }
    }
    // Where one kind of ground gives way to another the edge breaks into tongues and islands; it does not blur.
    float green = w[3]+w[5], share = w[3]/max(green,.001);
    share = lerp(share,smoothstep(.34,.66,share+1.1*sum),sqrt(saturate(4.*share*(1.-share))));
    w[3] = green*share; w[5] = green*(1.-share);
    float loose = w[1]+w[2]; share = w[1]/max(loose,.001);
    share = lerp(share,smoothstep(.34,.66,share-1.1*sum),sqrt(saturate(4.*share*(1.-share))));
    w[1] = loose*share; w[2] = loose*(1.-share);
}
// Close by too: from metre to metre the shares of sand and stones changed softly, and dry plains wore round spots of one size, light and dark
// by turns. Wind leaves sheets and tongues with a frayed edge, small ones about the great.
[branch] if (Arid>.5 && far<240. && w[1]+w[2]>.02)
{
    float loose = w[1]+w[2], share = w[1]/loose;
    float frayed = .85*(tuftWide-.5)+.55*(tuft-.5)+.35*(Tone.At(P,95.,39.)-.5);
    w[1] = loose*lerp(share,smoothstep(.36,.64,share+frayed),sqrt(saturate(4.*share*(1.-share)))*(1.-smoothstep(120.,240.,far)));
    w[2] = loose-w[1];
}
// (FieldGrid, -PaintUntilGrass: in fast flight and at a landing the grass of a place comes a second or two after its ground, and until then the soil opened for it lay there
// brown, with the straight edges of the page. PlanetCountryGround.inl keeps a map of the pages that stand, 128 to a side. A page that is missing is
// painted as the open country behind the last blade: plants' colour, a field's light, its grain.)
float bare = 0.;
[branch] if (FieldGrid.z>0. && far>12. && far<1.05*Reach.x)
{
    float2 cell = (FieldGrid.xy+saturate(UV3)*FieldGrid.z)*128.-.5, part = frac(cell);
    int2 at = int2(floor(cell));
    float grown = lerp(lerp(TBlades.Load(int3(at&127,0)).r,TBlades.Load(int3((at+int2(1,0))&127,0)).r,part.x),
        lerp(TBlades.Load(int3((at+int2(0,1))&127,0)).r,TBlades.Load(int3((at+int2(1,1))&127,0)).r,part.x),part.y);
    bare = (1.-grown)*smoothstep(12.,45.,far);
}
// Under trees too the floor is no one brown: fern, bilberry and moss stand in patches of the middle sizes, close by of a stride's width.
[branch] if (StandOn>.5 && w[4]>.01)
{
    float beds = lerp((tuftWide*.6+tuft*.4-.5)*.8,sum,smoothstep(120.,260.,far));
    float under = (1.-Arid)*saturate(country.a*1.6)*(.55+.40*smoothstep(-.12,.12,beds));
    // (Close by the ferns themselves stand there, and between them lies brown litter; the green is theirs as far as they are drawn.)
    country.rgb = lerp(country.rgb,float3(.060,.070,.027),lerp(.22,1.,max(smoothstep(45.,190.,far),bare))*under*w[4]/max(w[0]+w[1]+w[2]+w[3]+w[4]+w[5],.001));
    // (It stays litter: counted as grass it was opened up like a meadow below, and the floor of every wood lay there as bare mud.
    // Where nothing of the litter can be made out any more it reads as low green.)
    float asGreen = under*max(smoothstep(160.,420.,far),bare); w[3] += asGreen*w[4]; w[4] *= 1.-asGreen;
}
// How light each is beside the others; the patch's own colour is the mean of them.
// (FieldTone.z, dry soil.) Where the land as a whole is no longer green its plants are straw, its soil a dull brown and little creeps over it. With the
// green of a wet meadow in the mean, the mean came out right and the steppe wore pink soil and patches of lime, each with an edge like spilt paint.
float parched = FieldTone.z*(1.-Arid)*(1.-smoothstep(.88,1.06,country.g/max(country.r,.01)))*(1.-smoothstep(.02,.20,country.a));
const float3 hue[6] = {float3(.92,.94,.97),float3(1.08,1.05,1.02),float3(1.65,1.42,1.12),lerp(float3(.80,1.10,.62),float3(1.03,.98,.73),parched),lerp(float3(.78,.60,.44),float3(.90,.76,.56),parched),lerp(float3(.86,.70,.56),float3(.90,.78,.63),parched)};
const float bold[6] = {.97,.72,.55,.66,.72,.62};

float3 mean = 0.;
int i;
[unroll] for (i=0;i<6;++i) { mean += w[i]*hue[i]; }
mean /= max(w[0]+w[1]+w[2]+w[3]+w[4]+w[5],.001);

// Where the grass itself stands (as far as it is drawn) one looks between its blades: dead stalks, soil and moss, some pebbles.
// The green there is the blades'. Farther off, where none are drawn, the plants' own colour takes over.
float standing = (1.-smoothstep(.55,1.,far/max(Reach.x,1.)))*(1.-Arid)*(1.-bare);
float opened = standing*w[3]*smoothstep(.30,.62,tuft*.6+tuftWide*.4);
w[5] += .62*opened; w[4] += .22*opened; w[3] -= .84*opened;
// No soil of a living world lies bare for long: moss and low green creep over it from the damp side, dry stalks and leaves
// gather in its hollows, small stones wash out on its ribs. In patches of a hand to some metres, soft toward the bare core.
float near = (1.-Arid)*(1.-smoothstep(90.,260.,far))*(1.-smoothstep(.08,.35,layers.b)*(1.-bed)); // (nothing creeps over a beach)
float lush = saturate(country.a*.5+layers.a*.9+.9*(country.g/max(country.r,.01)-.72));
float creep = Tone.At(P,120.,36.)*.30+tuft*.34+tuftWide*.36;
float ragged = parched>.01 ? .34*(Tone.At(P,38.,38.)-.5)+.22*(Tone.At(P,11.,39.)-.5) : 0.; // (a crust breaks up toward its rim, plate by plate)
float sown = near*w[5]*smoothstep(.62-.22*lush-.06*parched,.74-.18*lush+.16*parched,creep+parched*ragged)*(1.-.55*parched);
float fallen = near*(w[5]-sown)*smoothstep(.50-.14*parched,.66+.08*parched,Tone.At(P,190.,37.)*.6+tuftWide*.4+parched*ragged); // (straw and dead stalks blow together there)
w[3] += .82*sown; w[4] += .60*fallen; w[5] -= .82*sown+.60*fallen;
float mossy = near*w[4]*smoothstep(.54-.10*bed,.70-.12*bed,Tone.At(P,340.,38.)*.55+tuft*.45)*max(lush,.7*bed);
w[3] += .6*mossy; w[4] -= .6*mossy;
float pebble = near*w[5]*smoothstep(.60-.18*parched,.78-.06*parched,Tone.At(P,150.,35.)*.55+tuftWide*.45+parched*ragged);
w[1] += .7*pebble; w[5] -= .7*pebble;

FGrain g[6];
[unroll] for (i=0;i<6;++i) { g[i] = (FGrain)0; }
[branch] if (w[0]>.02) { g[0] = c.Read(TRockD,TRockN,TRockA,TRockDSampler,2.,bold[0]); }
[branch] if (w[1]>.02) { g[1] = c.Read(TStonesD,TStonesN,TStonesA,TRockDSampler,1.,bold[1]); }
[branch] if (w[2]>.02)
{
    g[2] = c.Read(TSandD,TSandN,TSandA,TRockDSampler,1.,bold[2]);
    // (Dry sand is not rippled all over at one strength: the wind lays fields of ripples, and smooth sand between them.)
    float field = smoothstep(.34,.66,.65*Tone.At(P,1700.,40.)+.35*tuftWide), kept = lerp(1.,lerp(.30,.80,field),Arid);
    g[2].lean *= kept; g[2].tint = lerp(lerp(g[2].tint,1.,.6),g[2].tint,kept);
}
[branch] if (w[3]>.02) { g[3] = c.Read(TPlantsD,TPlantsN,TPlantsA,TRockDSampler,1.,bold[3]); }
[branch] if (w[4]>.02) { g[4] = c.Read(TLitterD,TLitterN,TLitterA,TRockDSampler,1.,bold[4]); }
[branch] if (w[5]>.02) { g[5] = c.Read(TSoilD,TSoilN,TSoilA,TRockDSampler,1.,bold[5]); }

// What crept over soil or litter has the colour of moss on just that ground. Measured by the tables above it came out nearly twice as
// green as the brown it lies on, and blue: mint-coloured patches on the floor of every wood.
float3 ownGreen = lerp(hue[3],mean*lerp(float3(1.05,1.24,.62),float3(1.04,1.06,.84),parched),saturate((.82*sown+.6*mossy)/max(w[3],.001)));

// The higher grain of two neighbours wins: stones stand out of sand, grass stands over soil.
float top = 0.;
float stand[6];
[unroll] for (i=0;i<6;++i) { stand[i] = w[i]>.02 ? w[i]+.55*g[i].high*smoothstep(.02,.2,w[i]) : 0.; top = max(top,stand[i]); }
float all = 0.;
float depth = lerp(.16,.6,smoothstep(1.,4.,size));
[unroll] for (i=0;i<6;++i) { stand[i] = w[i]>.02 ? max(stand[i]-top+depth,0.) : 0.; all += stand[i]; }
float3 color = 0., lean = 0.;
float rough = 0., ao = 0., high = 0.;
[unroll] for (i=0;i<6;++i)
{
    float s = stand[i]/max(all,.0001);
    color += s*(i==3 ? ownGreen : hue[i])*g[i].tint;
    lean += s*g[i].lean; rough += s*g[i].rough; ao += s*g[i].ao; high += s*g[i].high;
}
color *= country.rgb/max(mean,.05);
// Moss and low green are darker than the bare soil beside them, and a wood's floor is brown with humus and lies in the crowns' shade.
color *= 1.-.42*saturate(.82*sown+.6*mossy);
color *= lerp(1.,float3(.66,.61,.56),litter*(1.-bed)*(1.-layers.r)*(1.-smoothstep(300.,1500.,far)));
float rock = stand[0]/max(all,.0001), sand = stand[2]/max(all,.0001);

// Broad drifts of light and dark that no picture of the patch is fine enough to hold, close by only.
float mottle = Tone.At(P,1900.,31.)*.6+Tone.At(P,430.,32.)*.4-.5;
if (FieldTone.x>.001) { mottle *= 1.-saturate(layers.a*1.2)*max(smoothstep(.55*Reach.x,Reach.x,far),bare); } // (a field has tufts there, and no blots)
color *= 1.+lerp(.34,.07,sand)*mottle*(1.-smoothstep(300.,1500.,far)); // (on a dune it read as smudges out of focus)
// Bushes past where they stand as plants: dark crowns with a lit side, one tone where they are too small to tell apart. They stand
// where they are planted, about the woods (in dry country all over it); the open heath's own low plants are in the patch's colour. A
// meadow has only its tussocks, soft: drawn like bushes they lay on every field as spots. And the drier swells and damper hollows.
[branch] if (StandOn>.5 && far>120.)
{
    float bushy = saturate(w[3]*.7+w[5]*.35+w[4]*.3)*smoothstep(.25,.75,saturate(.40+.35*lush+1.5*sum))*lerp(1.,.45,Arid)*smoothstep(280.,620.,far);
    float planted = lerp(smoothstep(.02,.30,country.a),1.,Arid);
    float seenBush = 1.-smoothstep(.16,.42,point1/5.);
    float4 round5 = seenBush>.01 ? Tone.AtGrad(wide,520./K,91.) : float4(0.,0.,0.,.5);
    float crown = seenBush>.01 ? round5.w*.62+Tone.At(wide,230./K,92.)*.38 : .5;
    float scrub = planted*bushy*lerp(.30,smoothstep(.55,.68,crown+.16*sum),seenBush);
    color *= 1.+.30*(crown-.5)*(1.-planted)*layers.a*smoothstep(120.,320.,far);
    float sandy = saturate(w[2]*1.4/max(w[0]+w[1]+w[2]+w[3]+w[4]+w[5],.001)), strength = lerp(1.,.15,sandy); // (dunes stay calm)
    float m = clamp(sum,-.5,.5)*2.*strength;
    float3 dry = lerp(float3(1.20,1.10,.84),float3(1.14,1.02,.88),Arid), damp = lerp(float3(.66,.80,.66),float3(.82,.84,.88),Arid);
    color *= lerp(1.,m>0. ? dry : damp,saturate(abs(m))*.85);
    color = lerp(color*(1.-.50*scrub),lerp(color,lerp(float3(.017,.021,.010),float3(.036,.044,.019),saturate(.5+1.6*(crown-.62))),.80*scrub),1.-Arid);
    lean -= round5.xyz*.30*scrub*seenBush*(1.-Arid);
    lean += middleLean*strength;
    // What sand has instead: low ripples of the wind, long across it and bending, in three sizes. Round blotches made it look blurred.
    [branch] if (sandy>.05)
    {
        const float crest[3] = {11.,29.,75.};
        float swing = (Tone.At(wide,260.*(100./K),104.)-.5)*80.*(100./K);
        [unroll] for (int s=0;s<3;++s)
        {
            float shown = sandy*(1.-smoothstep(.12,.34,point1/crest[s]))*smoothstep(120.,260.,far);
            [branch] if (shown>.01)
            {
                float4 one = Tone.WindBed(wide,crest[s]*(100./K),.22,107.+s,swing);
                lean -= shown*.040*one.xyz;
                color *= 1.+shown*.09*(one.w-.5);
            }
        }
    }
}
// Under standing grass the ground lies in its shade.
float blades = layers.a*(1.-litter)*standing;
color *= 1.-.36*blades;
// Where no blade is drawn any more the colour stands for the whole field, and a field is darker than its leaves: they shade one
// another, most of all seen from the side, a little even from straight above.
float aslant = 1.-saturate(abs(dot(normalize(Parameters.CameraVector),up)));
// Measured in the game from 30 m: a real field with its grass, .13; the paint right behind the last blade, .28 and even: a dark round lay about the
// ship wherever it flew. Part of that was the grass, which lost the light of the sky with distance (build_groundcover.py); the rest is taken here:
// the paint begins about as dark as a field is, with its tufts and pale gaps, and eases toward the open country's mean.
float blooming = (1.-smoothstep(.84,1.02,far/max(Reach.x,1.)))*(1.-bare);
float field = saturate(layers.a*1.2)*(1.-litter)*(1.-blooming)*(1.-Arid);
// (FarTuft: where the drawn blades begin to thin out and where the last one stands, and a plant's height, all in metres; 0: none.) Past them single tufts are looked
// for along the view. They are a factor round 1 on the paint: its colour and lightness stay, and beyond the last tuft nothing changes.
float3 tufted = 1.; float tuftShare = 0.;
[branch] if (field>.004 && FarTuft.y>1. && far>FarTuft.x)
{
    float3 toEye = normalize(Parameters.CameraVector); FFarTufts blades;
    blades.Look(c.corner,c.at,float3(dot(toEye,AxisU.rgb),dot(toEye,AxisV.rgb),dot(toEye,N)),TileM,field,FarTuft.z,point1,blades.Lush(c.corner,c.at),far,FarTuft.x,FarTuft.y);
    tuftShare = blades.share;
    tufted = lerp(1.,blades.tone*lerp(TuftLow,TuftHigh,blades.high)/max(lerp(TuftLow,TuftHigh,blades.mean),.001),blades.share*field);
}
[branch] if (field>.004 && FieldTone.x<=.001)
{
    float clumps = smoothstep(.34,.64,Tone.At(P,1900.,31.)*.5+Tone.At(P,610.,33.)*.5);
    float shade = far<2500. ? lerp(.58,.64,saturate(log2(max(far,160.)/160.)/3.97)) : lerp(.64,.74,saturate(log2(far/2500.)/3.58));
    color *= lerp(1.,shade*lerp(1.36,.64,clumps)*lerp(1.06,.94,aslant*aslant),field);
}
// (FieldTone: how light it begins, how far its tufts stand out.) Measured where real grass stands, from 15 and from 30 m: half as light as the paint
// above, and its light and dark lies in the finest spots one can make out, less in each larger size. The paint had two sizes, 19 and 6 m, twice as
// light here as there: dark smears out of focus from the last blade to the horizon.
// A tuft stands up, so on the ground its picture is as much longer as the ground is seen flatter: drawn along fixed ways, two at a time, that do not
// turn with the eye, and by the slope and not the level, or the far side of a valley ran down in streaks. Patches of the turf lie flat. Each size as long as it is some points wide.
[branch] if (field>.004 && FieldTone.x>.001)
{
    float3 toEye = normalize(Parameters.CameraVector);
    float2 view = float2(dot(toEye,AxisU.rgb),dot(toEye,AxisV.rgb));
    float turn = atan2(view.y,view.x)*(16./3.14159265), first = floor(turn), into = smoothstep(.15,.85,turn-first), tufts = 0.;
    float longer = clamp(log2(.5/max(abs(dot(toEye,N)),.015)),0.,3.), step0 = floor(longer), more = longer-step0;
    const float stands[2] = {60.,190.}, bold2[2] = {1.9,1.3};
    [unroll] for (int q=0;q<2;++q)
    {
        float shown = (1.-smoothstep(.22,.60,point1*100./stands[q]))*(1.-tuftShare); // (not both these and the tufts)
        [branch] if (shown>.01)
        {
            float cells = floor(TILE_CM/stands[q]+.5);
            [unroll] for (int d=0;d<2;++d)
            {
                float a = (first+d)*(3.14159265/16.);
                float3 along = AxisU.rgb*cos(a)+AxisV.rgb*sin(a), X = round(cells*cross(up,along));
                float2 one;
                [unroll] for (int z=0;z<2;++z)
                {
                    float part = exp2(-(step0+z)); // (whole numbers of cells round the tile, or a seam runs through the country)
                    one[z] = Tone.At(float3(dot(P,X),dot(P,round(cells*part*along)),dot(P,round(cells*part*up)))/cells,stands[q],141.+4.*q+z);
                }
                tufts += (d==0 ? 1.-into : into)*shown*bold2[q]*(lerp(one.x,one.y,more)-.5);
            }
        }
    }
    const float lies[3] = {520.,1450.,4100.}, much3[3] = {.80,.62,.50};
    [unroll] for (int k=0;k<3;++k)
    {
        float points = point1*100./lies[k], shown = 1.-smoothstep(.20,.55,points);
        [branch] if (shown>.01) { tufts += lerp(.35,1.,smoothstep(.03,.12,points))*shown*much3[k]*(Tone.At(P,lies[k],151.+k)-.5); }
    }
    float shade = far<2500. ? lerp(FieldTone.x,.64,saturate(log2(max(far,160.)/160.)/3.97)) : lerp(.64,.74,saturate(log2(far/2500.)/3.58)); // (evenly by doublings: no ring)
    float3 heads = lerp(float3(.93,1.02,1.03),float3(1.08,1.02,.88),saturate(.5+tufts)); // (the heads are dry and pale, what lies between them green and in the shade)
    color *= lerp(1.,shade*exp(clamp(2.*FieldTone.y*tufts,-1.3,.8)-.05*FieldTone.y)*heads,field);
}
color *= tufted;
// (FieldGrain: how far light and dark of single points stand apart where the last blade ends, x 0: none; how wide a grain is, in picture points; where the blades end, in metres.
// GrainHue: what the paint's red and blue are multiplied by against its green to have the drawn grass's hue, the lightness kept, and how much of that is done.) The groups of blades sink one by one from .70 of the way to their end.
// Beyond, the grain goes by the size a tuft of half a metre has on the screen, one point at 480 m: near grass averaged by twos keeps .62 of its speckle at every doubling (899_05,
// 899_08), and it runs out from two doublings to four (ended after the second one, a smooth strip stood
// before the far woods). Wherever grass is drawn, golden or green: by the paint's colour the dry meadows got none (red to green 1.16 to 1.26 there, 25 December).
float lens = clamp(ResolvedView.ViewSizeAndInvSize.x*abs(ResolvedView.ViewToClip[0][0])/1988.26,.5,2.), ended = FieldGrain.z*lens; // (as far_sward.py has it: a long lens carries the blades farther)
float turf = field;
// (FloorGrain: how much of the same speckle the floor of the woods gets, from where its own ferns end.)
float under = FloorGrain*litter*(1.-blooming)*(1.-Arid);
[branch] if (FieldGrain.x>.001 && ((turf>.004 && (far>.70*ended || bare>.004)) || under>.004))
{
    float3 toEye = normalize(Parameters.CameraVector); FFieldGrain grain;
    float comes = turf*max(smoothstep(.70,.98,far/ended),bare), smaller = max(log2(far/(480.*lens)),0.), slant = abs(dot(toEye,N));
    float3 like = color*float3(GrainHue.x,1.,GrainHue.y), sees = float3(.2126,.7152,.0722);
    color = lerp(color,like*dot(color,sees)/max(dot(like,sees),1e-5),GrainHue.z*comes*(1.-saturate(smaller/3.)));
    // (Looked at from above a tuft hides less of the next: .23 in 899_06 against .45.)
    float spread = FieldGrain.x*max(comes,under)*pow(.62,smaller)*(1.-smoothstep(2.,4.,smaller))*lerp(1.,.5,smoothstep(.08,.60,slant));
    [branch] if (spread>.004) { color *= grain.Light(grain.At(c.corner,c.at,float2(dot(toEye,AxisU.rgb),dot(toEye,AxisV.rgb)),slant,far*.001006/(lens*TileM),FieldGrain.y),spread); }
}
// Bare rock: beds of unlike stone where it was laid down, stains, and in moist country lichen and moss on what faces up.
[branch] if (rock>.02)
{
    float seenRock = rock*(1.-smoothstep(500.,2500.,far));
    float bedCm = height*100.+160.*(Tone.At(P,1900.,61.)-.5);
    float beds = Tone.At(float3(bedCm-TILE_CM*floor(bedCm/TILE_CM),0.,0.),310.,62.)*.6+Tone.At(float3(bedCm-TILE_CM*floor(bedCm/TILE_CM),0.,0.),85.,63.)*.4;
    float stain = Tone.At(P,520.,64.);
    color *= lerp(1.,(1.+lerp(.22,.62,Arid)*(beds-.5))*(1.+.30*(stain-.5)),seenRock);
    float lichen = smoothstep(.60,.74,Tone.At(P,90.,65.)*.6+Tone.At(P,24.,66.)*.4)*(1.-smoothstep(25.,90.,far));
    color = lerp(color,float3(.30,.31,.25),.45*lichen*seenRock*(1.-Arid));
    float moss = smoothstep(.56,.72,Tone.At(P,340.,67.)*.6+(1.-high)*.4)*smoothstep(.55,.85,level)*country.g/max(country.r,.01);
    color = lerp(color,float3(.052,.068,.020),.75*saturate(moss)*seenRock*(1.-Arid)*smoothstep(.35,.75,1.-abs(2.*rock-1.)*.6));
}

// The woods past the last tree that is drawn as one: crowns, their light tops and dark gaps.
// (Nearer too, where none stand yet or never will be drawn: the ship may be faster than the planting. PlanetCountryGround.inl keeps the map.)
float gone = StandOn>.5 ? saturate((far/Reach.y-.76)/.24) : smoothstep(.70*Reach.y,Reach.y,far); // (the quarter over which the trees grow fewer)
// Paint that comes in as fast as the trees go is half there among half the trees, and crowns showed on only a quarter to half of the wood (measured from 4,500 m
// at 7 to 9.5 km against trees to 12 km). With Reach.z the painted wood stands whole before the first tree goes, and the trees thin out over it.
if (Reach.z>.01 && StandOn>.5) { gone = smoothstep(Reach.z-.14,Reach.z,far/Reach.y); }
[branch] if (StandOn>.5 && gone<1. && far>250.)
{
    float2 cell = (StandGrid.xy+saturate(UV3)*StandGrid.z)*64.-.5, part = frac(cell);
    int2 at = int2(floor(cell));
    float stand = lerp(lerp(TStanding.Load(int3(at&63,0)).r,TStanding.Load(int3((at+int2(1,0))&63,0)).r,part.x),
        lerp(TStanding.Load(int3((at+int2(0,1))&63,0)).r,TStanding.Load(int3((at+int2(1,1))&63,0)).r,part.x),part.y);
    // (-ClosedWoods: the paint runs on whole to the edge of the planted square and some way in under its trees. Half gone on both sides of that edge it drew a pale rim round every square.)
    if (ClosedWoods>.01) { stand = saturate(2.*stand-1.); }
    gone = max(gone,(1.-stand)*smoothstep(250.,600.,far));
}
float woods = country.a*gone;
float stood = 0.; // how much of this point is painted crowns
float3 stoodLit = 0.; // of a crown that stands: how much of the point is lit so, the sun's light on it, the sky's
[branch] if (woods>.004 && StandOn>.5)
{
    // What the trees that really stand there hide of the floor (woodRoof and canopyColour in PlanetSurface.cpp, the same numbers): more the
    // flatter one looks, to some twenty degrees; below that the lit sides of the crowns make up for it (measured in the game: planted woods keep their tone). Each crown by itself while it is wider than some points of the screen, then their share.
    float down = max(abs(dot(normalize(Parameters.CameraVector),up)),.05), aslant0 = min(sqrt(saturate(1.-down*down))/down,2.6);
    float roof = 1.-exp(-country.a*clamp(1.+2.2*sum,.15,2.)*(.45+.27*aslant0));
    // Tree by tree: each has its place, its width, its tone, a lit top and a shaded foot. (One noise cut off at a height was here before: the
    // crowns ran together into flat dark blots with a hard edge, a soldier's coat laid over the country.) Seen aslant a crown is longer on the
    // ground than it is wide: it stands.
    float seen = 1.-smoothstep(1.6,4.5,far*.0011);
    float share = gone*roof;
    if (FarShape.y>.001) { share *= 1.-saturate(FarShape.y*finer.b); } // (water and its banks lie open: the wood ends before them)
    float t = saturate(W.g)*2.;
    float3 dark = t<1. ? lerp(float3(.0095,.0120,.0062),float3(.0118,.0130,.0053),t) : lerp(float3(.0118,.0130,.0053),float3(.0100,.0132,.0048),t-1.);
    float3 pale = t<1. ? lerp(float3(.0160,.0190,.0092),float3(.0196,.0214,.0087),t) : lerp(float3(.0196,.0214,.0087),float3(.0170,.0218,.0078),t-1.);
    float3 mass = lerp(dark,pale,saturate(.5+.8*sum)), leaves = mass;
    float3 closed1 = 0.; float asClosed = 0., stood1 = 0.;
    [branch] if (seen>.004)
    {
        float tiles = max(round(7.6/TileM),1.);
        float2 whole = floor(c.corner/tiles), q = (c.corner-whole*tiles+c.at)/tiles, base = floor(q);
        float3 fromEye = -Parameters.CameraVector;
        float2 view = float2(dot(fromEye,AxisU.rgb),dot(fromEye,AxisV.rgb)); view /= max(length(view),.001);
        // (Young wood, counted: from above its crowns hide four tenths of the floor, at 25 degrees four fifths, for they stand; and what is seen between crowns then is other crowns, not the floor.)
        float aslant1 = saturate((aslant0-.6)/2.), old1 = saturate(3.*saturate(W.r/.8)), gaps = ClosedWoods>1.1 ? lerp(.25,.5,aslant1) : .25;
        FFarCrowns trees;
        float ragged = 1.+.55*(Tone.At(P,230.,42.)-.5)+.45*(Tone.At(P,95.,43.)-.5);
        // (-StoodWoods, ClosedWoods 2: each point asks which standing crown the eye meets there, what side of it, and whether another keeps the sun off.)
        [branch] if (ClosedWoods>1.5)
        {
            tiles = max(round(6./TileM),1.); whole = floor(c.corner/tiles); q = (c.corner-whole*tiles+c.at)/tiles; base = floor(q);
            float3 sun0 = ResolvedView.AtmosphereLightDirection[0].xyz, eye0 = normalize(Parameters.CameraVector);
            float3 sunHere = float3(dot(sun0,AxisU.rgb),dot(sun0,AxisV.rgb),0.); sunHere.xy *= sqrt(saturate(1.-dot(sun0,drawn)*dot(sun0,drawn)))/max(length(sunHere.xy),1.e-3);
            sunHere.z = max(dot(sun0,drawn),.03); sunHere = normalize(sunHere);
            float2 eyeHere = float2(dot(eye0,AxisU.rgb),dot(eye0,AxisV.rgb)); eyeHere /= max(length(eyeHere),1.e-3);
            float grown = saturate(W.r/.8);
            FStoodCrowns crowns;
            crowns.Look(TCountry,TDetailSampler,UV3,float4(tiles/Grid.z,0.,0.,tiles/Grid.z),CountryTexels.xx,-1.12,int(whole.x+base.x),int(whole.y+base.y),q.x-base.x,q.y-base.y,tiles*TileM,
                eyeHere.x,eyeHere.y,max(dot(eye0,drawn),.05),sunHere.x,sunHere.y,sunHere.z,lerp(9.,25.,grown)*(1.+.5*(Tone.At(P,460.,44.)-.5)),1.-saturate(t),1.+.8*(Tone.At(P,95.,43.)-.5)*(1.-smoothstep(600.,1600.,far)));
            // The tone of the leaves is the near one of the trees, not that of a far wood through the air; how light, so that the whole comes out as the painted wood was matched, sun at 40 degrees and aside.
            float3 full = mass*lerp(FarTone.rgb,FarFlat.rgb,saturate((aslant0-.6)/2.)), lum = float3(.2126,.7152,.0722);
            float3 leaf = pale/max(dot(pale,lum),1.e-4)*dot(full,lum)*lerp(4.4,2.6,saturate(t))*lerp(.74,1.28,crowns.lotA)*lerp(1.,lerp(float3(.90,.98,1.06),float3(1.12,1.03,.86),crowns.lotB),.6);
            float closed = smoothstep(.25,.75,country.a);
            closed1 = crowns.hit>.5 ? leaf : lerp(color,color*.45,closed);
            asClosed = seen*gone; stood1 = max(crowns.hit,closed);
            stoodLit = float3(asClosed*max(crowns.hit,smoothstep(.02,.2,country.a)),crowns.sunny,crowns.sky);
            lean = lerp(lean,0.,asClosed*stood1);
            trees.high = 0.; trees.outU = 0.; trees.outV = 0.; trees.lotA = .5; trees.lotB = .5; trees.shade = 0.;
        }
        else if (ClosedWoods<=.01)
        {
        trees.Grow(TCountry,TDetailSampler,UV3,float4(tiles/Grid.z,0.,0.,tiles/Grid.z),CountryTexels.xx,.45+.27*aslant0,int(whole.x+base.x),int(whole.y+base.y),q.x-base.x,q.y-base.y,tiles*TileM,
            view.x,view.y,.7/down,ragged,.26,1);
        }
        else
        {
            // Three sizes of tree at a time, by the age of the stand: its own, what grows up between them, and those that come next.
            const float across[4] = {4.,6.,9.,13.5};
            // (Round and of one size they lay there like peas: their outline is broken by boughs of half a metre to five.)
            float ragged3 = ClosedWoods>1.1 ? 1.+.75*(Tone.At(P,230.,42.)-.5)+.40*(Tone.At(P,95.,43.)-.5)+.65*(Tone.At(P,460.,44.)-.5) : 1.+.55*(Tone.At(P,230.,42.)-.5)+.20*(Tone.At(P,95.,43.)-.5)+.60*(Tone.At(P,460.,44.)-.5);
            float age3 = 3.*saturate(W.r/.8), low = floor(min(age3,2.999)), part = age3-low, much = (ClosedWoods>1.1 ? 1.4 : 1.15)*lerp(ClosedWoods>1.1 ? lerp(.55,1.1,aslant1) : .55,1.,saturate(age3)), highest = 0., wideHere = 7.6;
            trees.high = 0.; trees.outU = 0.; trees.outV = 0.; trees.lotA = .5; trees.lotB = .5; trees.shade = 0.;
            [loop] for (int z=-1;z<=1;++z)
            {
                float n = much*(z<0 ? (low>.5 ? 1.-part : 0.) : z>0 ? part : 1.);
                [branch] if (n>.01)
                {
                    FFarCrowns one;
                    // (Each size stands in rows of its own direction, whole numbers of tiles each way, so that the rows run on from patch to patch; of one direction they showed from two kilometres as a grid.)
                    const float2 ways[4] = {float2(4.,1.),float2(3.,2.),float2(2.,3.),float2(1.,4.)};
                    int size1 = int(clamp(low+z,0.,3.)); float2 way = ways[size1]; float len = length(way), wide1 = max(round(across[size1]/TileM*len),1.);
                    float2 e1 = way/len, e2 = float2(-e1.y,e1.x), far1 = float2(dot(way,c.corner),way.x*c.corner.y-way.y*c.corner.x), near2 = float2(dot(way,c.at),way.x*c.at.y-way.y*c.at.x);
                    float2 whole2 = floor(far1/wide1), q2 = (far1-whole2*wide1+near2)/wide1, base2 = floor(q2); float cellM = wide1/len*TileM;
                    one.Grow(TCountry,TDetailSampler,UV3,float4(e1,e2)*wide1/(len*Grid.z),CountryTexels.xx,-n,int(whole2.x+base2.x)+977*size1,int(whole2.y+base2.y),q2.x-base2.x,q2.y-base2.y,cellM,
                        dot(view,e1),dot(view,e2),.7/down,ragged3,-(.42+.03*z)-(ClosedWoods>1.1 ? 1. : 0.),1);
                    float2 leans = e1*one.outU+e2*one.outV; one.outU = leans.x; one.outV = leans.y;
                    float tall = one.high*cellM;
                    if (tall>highest) { highest = tall; trees.high = one.high; trees.outU = one.outU; trees.outV = one.outV; trees.lotA = one.lotA; trees.lotB = one.lotB; wideHere = cellM; }
                    trees.shade = max(trees.shade,one.shade);
                }
            }
            trees.high = saturate(trees.high*lerp(1.,wideHere/7.6,.5)); // (the tall catch more light than the thicket)
        }
        float top = trees.high, shade = trees.shade;
        float edge = saturate(top/clamp(far*.0011*.35,.05,.5));
        float3 tree = lerp(dark,pale,saturate(.10+1.05*top))*lerp(.62,1.34,trees.lotA)*lerp(1.,lerp(float3(.86,.97,1.08),float3(1.16,1.04,.82),trees.lotB),.7);
        // Between them the ground in their shade; under a closed wood only dusk.
        float dusk = smoothstep(.45,.85,roof);
        [branch] if (ClosedWoods>1.5) { }
        else if (ClosedWoods>.01)
        {
            // (-ClosedWoods: what the trees planted now hide, 160 to 520 a hectare, counted in 40 woods; roof above is of 52. The gaps have the wood's own dark, and the crowns
            // the light that is left for them.)
            float closed = smoothstep(.25,.75,country.a), covers = clamp((1.-exp(-1.7*country.a))*(ClosedWoods>1.1 ? lerp(lerp(.55,1.,aslant1),1.,old1) : 1.),.05,.95);
            // (NearTone: single crowns had the tone of a wood six kilometres away, two to three times as light as the trees that take their place and bluer; seen at Valehaven on 30 December. NearRound: how round they are lit. Nought: as before.)
            float own = NearTone.r>.001 ? 1.-smoothstep(1400.,4300.,far) : 0.;
            float3 full = mass*lerp(lerp(FarTone.rgb,FarFlat.rgb,saturate((aslant0-.6)/2.)),NearTone.rgb,own), whole1 = lerp(color,full,1.-exp(-country.a*clamp(1.+2.2*sum,.15,2.)*(1.07+.70*aslant0)));
            float3 crown = max((whole1-lerp(color*.8,full*gaps,closed)*(1.-covers))/covers,full*.8);
            // (Measured in one picture beside real trees: the tops warmer than the sides, the gaps cooler. And each crown has a lit side and a dark one, as far as the sun stands aside.)
            float3 sun1 = ResolvedView.AtmosphereLightDirection[0].xyz; float2 lit1 = float2(dot(sun1,AxisU.rgb),dot(sun1,AxisV.rgb));
            crown *= lerp(float3(.82,1.,.96),float3(1.02,1.,.74),saturate(1.1*top))*clamp(1.+1.2*lerp(1.,NearRound,own)*saturate(dot(sun1,up)*8.)*dot(float2(trees.outU,trees.outV),lit1),.3,1.8);
            // (Each crown is made of boughs, with a lit and a dark side of their own, until they are finer than a point.)
            float boughs = ClosedWoods>1.1 ? 1.-smoothstep(.35,1.1,far*.0011/1.7) : 0.;
            [branch] if (boughs>.01)
            {
                float4 bough = Tone.AtGrad(P,170.,45.); float3 level1 = AxisU.rgb*lit1.x+AxisV.rgb*lit1.y;
                crown *= clamp(1.-boughs*.6*dot(bough.xyz,level1/max(length(level1),.05)),.45,1.7); top = saturate(top+boughs*.9*(bough.w-.5));
            }
            crown *= lerp(.55,lerp(1.5,1.12,own*(1.-NearRound)),top)*lerp(.70,1.30,trees.lotA)*lerp(1.,lerp(float3(.86,.97,1.08),float3(1.16,1.04,.82),trees.lotB),.35);
            closed1 = lerp(lerp(color*(1.-.45*shade),full*float3(.70,1.,1.10)*gaps,closed),crown,edge); asClosed = seen*gone*saturate(ClosedWoods); stood1 = max(edge,closed);
            lean = lerp(lean,(AxisU.rgb*trees.outU+AxisV.rgb*trees.outV)*.85*lerp(1.,NearRound,own)*edge*seen,gone*stood1);
        }
        else
        {
        color *= 1.-.45*shade*seen*gone*(1.-edge);
        leaves = lerp(mass,lerp(dark*.7,tree,edge),seen);
        share = gone*lerp(roof,max(edge,dusk),seen);
        lean = lerp(lean,(AxisU.rgb*trees.outU+AxisV.rgb*trees.outV)*.85*edge*seen,share);
        }
    }
    [branch] if (seen<=.004) { lean = lerp(lean,0.,share); }
    // Past the last tree a wood is one tone here, where the trees in front of it still show light tops and dark gaps, and it was greyer than they
    // are. Its hue, from above and seen flat, is measured against trees in the same place; its grain is what is left of single crowns when a point of
    // the screen holds several: every size of clump, the wider the weaker, each until it is finer than a point.
    float3 paint = lerp(FarTone.rgb,FarFlat.rgb,saturate((aslant0-.6)/2.));
    [branch] if (FarGrain>.001 && far>900.)
    {
        const float wide[5] = {1300.,2700.,5600.,11600.,24000.}, much[5] = {1.,.62,.40,.27,.19}; // (cm)
        float point1 = far*.11/sqrt(down), n = 0.; float3 tilt = 0.;
        // (FarShape.x: a crown stands. Its grain lay flat on the ground, and from low down it was drawn out sideways into streaks.)
        [branch] if (FarShape.x>.5)
        {
            FUpright crowns; crowns.Set(normalize(Parameters.CameraVector),N,up,AxisU.rgb,AxisV.rgb,.8);
            [unroll] for (int q=0;q<2;++q)
            {
                float shown = much[q]*FarMix.x*(1.-smoothstep(.45,1.3,far*.11/(wide[q]*FarMix.z)));
                [branch] if (shown>.004) { n += 1.15*shown*crowns.At(Tone,P,wide[q],161.+4.*q); }
            }
        }
        // (FarMix: how strong the two finest sizes are, how strong the wide ones, and how much finer than a point a size may still be.)
        [unroll] for (int k=0;k<5;++k)
        {
            float shown = much[k]*(k<2 ? FarMix.x : FarMix.y)*(1.-smoothstep(.45,1.3,point1/(wide[k]*FarMix.z)))*(k<2 && FarShape.x>.5 ? 0. : 1.);
            [branch] if (shown>.004) { float4 one = Tone.AtGrad(P,wide[k],111.+k); n += shown*(one.w-.5); tilt += shown*one.xyz; }
        }
        float grain = FarGrain*(1.-seen);
        paint *= clamp(exp(2.6*grain*n)*(1.-.12*grain),.30,2.2); // (dark gaps are narrower and deeper than light tops)
        lean = lerp(lean,-.55*grain*tilt,share*(1.-seen));
    }
    leaves *= paint;
    color = lerp(lerp(color,leaves,share),closed1,asClosed);
    share = lerp(share,gone*stood1,asClosed/max(gone,.001)); stood = share;
    rough = lerp(rough,.92,share);
    ao = lerp(ao,.87,share);
    rock *= 1.-share; sand *= 1.-share;
}
[branch] if (woods>.004 && StandOn<.5)
{
    float footprint = far*.0011;
    float4 crown = Tone.AtGrad(P,1150.,41.);
    float4 clump = Tone.AtGrad(P,5200.,42.);
    float seen = 1.-smoothstep(3.,9.,footprint);
    float seenClump = 1.-smoothstep(14.,42.,footprint);
    float tops = .5+(crown.w-.5)*seen+.8*(clump.w-.5)*seenClump;
    float t = saturate(W.g)*2.;
    float3 dark = t<1. ? lerp(float3(.016,.030,.014),float3(.026,.052,.013),t) : lerp(float3(.026,.052,.013),float3(.017,.044,.009),t-1.);
    float3 pale = t<1. ? lerp(float3(.030,.045,.018),float3(.056,.084,.022),t) : lerp(float3(.056,.084,.022),float3(.034,.066,.014),t-1.);
    float closed = smoothstep(.30,.62,country.a*.8+.45*(tops-.5)+.12);
    float share = lerp(woods,gone*closed,seenClump);
    stood = share;
    color = lerp(color,lerp(dark,pale,saturate(tops)),share);
    lean = lerp(lean,-(.55*crown.xyz*seen+.5*clump.xyz*seenClump),share);
    rough = lerp(rough,.92,share);
    ao = lerp(ao,.62+.38*saturate(tops*1.3),share);
    rock *= 1.-share; sand *= 1.-share;
}

// Snow, what fell long ago and what is falling now: it stays off steep faces and fills the low places.
float fresh = saturate(SurfaceWater.y)*smoothstep(.70,.86,level);
float cover = saturate(max(snow,fresh));
float drift = Tone.At(P,2300.,51.)*.6+Tone.At(P,600.,52.)*.4;
// (Cures.x, -SnowFray: past the reach of the fine drift the edge of a snowfield was one hard line, rock cut out with scissors. There it breaks into tongues and patches, thin over the rock.)
float frays = Cures.x*smoothstep(4000.,16000.,far)*saturate(5.*cover*(1.-cover)); // (only the edge: no snow where there was none, no holes in a closed field)
[branch] if (frays>.01 && cover>.004) { cover += frays*((Tone.At(P,14000.,53.)-.5)*.55+(Tone.At(P,4300.,54.)-.5)*.65+(Tone.At(P,1300.,55.)-.5)*.45); }
cover = smoothstep(.36-.17*frays,.64+.12*frays,cover+.40*(drift-.5)*(1.-smoothstep(2000.,9000.,far))+.30*(.5-high)*(1.-smoothstep(60.,400.,far)))*step(.004,cover);
// (Cures.z, -SnowWoods: the snow was laid over the painted woods too, and in winter country all of them were gone wherever no tree stood yet. It lies between and under
// the crowns, which stay dark; only what falls now whitens their tops, as on the trees themselves: far_wood.hlsl.)
cover *= 1.-saturate(Cures.z)*stood*(1.-.6*saturate(SurfaceWater.y));
[branch] if (cover>.004)
{
    FGrain s = c.Read(TSnowD,TSnowN,TSnowA,TRockDSampler,2.,.6);
    color = lerp(color,float3(.80,.83,.87)*lerp(1.,s.tint,.5)*(.95+.1*drift),cover);
    lean = lerp(lean,s.lean*.8,cover);
    rough = lerp(rough,.62,cover);
    ao = lerp(ao,lerp(1.,s.ao,.5),cover);
    rock *= 1.-cover; sand *= 1.-cover;
}

// Wet ground: beside rivers and in the wash of the sea, and after rain, with water standing in the low grain.
float bank = (WA*255.-128.)*.02;
float shore = max(1.-smoothstep(.02,.45,bank),(1.-smoothstep(.15,.9,height))*sand*(1.-Arid));
// Rock at the sea is black and slippery as far up as the swell reaches, green with weed at the waterline, and a pale crust of barnacles ends it above.
float reach = 1.15+1.5*Tone.At(P,1900.,71.)+.8*(Tone.At(P,260.,72.)-.5)+.5*(high-.5);
float splash = rock*(1.-Arid)*(1.-smoothstep(.72*reach,1.05*reach,height))*step(-6.,height)*(1.-smoothstep(900.,4000.,far)), weed = splash*(1.-smoothstep(.10,.55*reach,height));
float crust = rock*(1.-Arid)*smoothstep(.80*reach,1.0*reach,height)*(1.-smoothstep(1.1*reach,1.45*reach,height))*step(height,5.)*(1.-smoothstep(200.,900.,far));
color = lerp(color,color*.35+float3(.010,.017,.006),.75*weed);
color *= 1.+.22*crust*smoothstep(.35,.65,Tone.At(P,60.,73.));
shore = max(shore,splash*(1.-.3*weed));
// A tidal flat. The falling water leaves ripples in four sizes, stands in their troughs and in pools, and drains through threads that wind; weed lies in
// torn mats, and shells where the ripples end. (The picture of a patch knows its colours only from metre to metre, which alone looked smeared.)
float tideland = FarShape.z*(1.-Arid)*(1.-smoothstep(.80,1.25,height))*step(-2.5,height)*smoothstep(.9982,.9996,level)*(1.-rock)*(1.-smoothstep(900.,2600.,far));
float tidepool = 0.;
[branch] if (tideland>.01)
{
    const float crest[4] = {6.5,27.,150.,900.}, share[4] = {.42,.30,.30,.32}, rise4[4] = {.50,.30,.12,.05};
    float swing = (Tone.At(P,5200.,141.)-.5)*900., trough = 0.;
    float3 ribs = 0.;
    [unroll] for (int s=0;s<4;++s)
    {
        float shown = (1.-smoothstep(.13,.36,far*.11/crest[s]))*lerp(.25,1.,smoothstep(.36,.58,Tone.At(P,crest[s]*23.,142.+s)));
        [branch] if (shown>.01)
        {
            // (Crests are narrow and the troughs between them wide: the noise folded at its middle.)
            float4 one = Tone.WindBed(P,crest[s],.13,146.+s,swing*min(1.,crest[s]/300.));
            float fold = one.w*2.-1., edge4 = sqrt(fold*fold+.012);
            ribs += shown*rise4[s]*(fold/edge4)*one.xyz; trough += shown*share[s]*(edge4*1.5-.5);
        }
    }
    float basin = Tone.At(P,3300.,151.)*.55+Tone.At(P,870.,152.)*.45, broadly = Tone.At(P,14000.,153.);
    float thread = abs(Tone.At(P+swing,2300.,154.)-.5)+.35*abs(Tone.At(P,520.,155.)-.5);
    thread = (1.-smoothstep(.012,.050,thread))*smoothstep(.42,.60,broadly+.2*(basin-.5));
    float lows = basin+.55*trough+.10*(broadly-.5)-.10*saturate(height);
    tidepool = max(smoothstep(.575,.615,lows),.85*thread)*tideland;
    float dryer = smoothstep(-.10,.16,-trough+.35*(broadly-.5)+.25*saturate(height)-.06);
    // Weed: its edge torn, not blurred, and under it the mud's own colour.
    float green = smoothstep(.92,1.30,country.g/max(country.r,.01)), mat = smoothstep(.44,.56,green+.55*(Tone.At(P,390.,156.)-.5)+.45*(Tone.At(P,105.,157.)-.5));
    float3 mud = lerp(float3(.150,.126,.096),float3(.235,.198,.150),dryer)*lerp(.86,1.12,broadly);
    color = lerp(color,mud*lerp(.92,1.08,Tone.At(P,33.,158.)),tideland*lerp(.55,1.,saturate(4.*green*(1.-green)+green)));
    color = lerp(color,lerp(float3(.034,.043,.014),float3(.082,.090,.030),Tone.At(P,48.,159.)*.6+Tone.At(P,11.,160.)*.4),tideland*mat*.92);
    float shell = smoothstep(.80,.86,Tone.At(P,5.,161.))*smoothstep(.55,.70,Tone.At(P,700.,162.))*(1.-smoothstep(9.,26.,far));
    color = lerp(color,float3(.50,.46,.38),tideland*shell*(1.-mat)*(1.-tidepool));
    lean = lerp(lean,lean*.6+ribs*(1.-.7*mat),tideland);
    shore *= lerp(1.,1.-.62*dryer,tideland);
}
float rain = saturate(SurfaceWater.x);
float dries = Running>.5 ? saturate(rain*1.25-.35*high*(1.-rain)) : rain; // (what stands high dries first)
float damp = saturate(max(shore,dries*(1.-.5*cover)));
color *= lerp(1.,lerp(.52,.80,cover),damp);
rough = lerp(rough,lerp(.42,.30,sand),damp*.8);
color *= lerp(1.,.66,tidepool); rough = lerp(rough,.05,tidepool); lean *= 1.-.95*tidepool;
// Puddles fill from the lowest grain up and drain last where it is level; between showers dust settles on what faces the sky.
float hollow = .55*(1.-high)+.45*(1.-Tone.At(P,520.,53.));
// (In a downpour they grow together on level ground. After it the ground dries from its high grain down, and the pools last.)
float stands = saturate(SurfaceState.x), pour = Running*smoothstep(.55,1.,rain);
float pool = max(.6*rain,stands)*smoothstep(lerp(.980,.965,pour),.996,level)*(1.-smoothstep(25.,140.,far))*(1.-cover);
pool = smoothstep(.78-(.42+.24*pour)*pool,.88-(.42+.24*pour)*pool,hollow)*step(.01,pool);
color *= lerp(1.,.62,pool);
// (Falling drops break the skin: what it shows is smeared, and under a storm there is little to show. The mirror still holds the open sky.)
float struck = Running*smoothstep(0.,.6,saturate(SurfaceWater.w)), storm = Running*saturate(SurfaceState.z);
rough = lerp(rough,lerp(.05,.32,struck),pool);
// Water running off the slopes into them, along the fall of the drawn face.
float4 runs = 0.; float3 runLean = 0.;
[branch] if (rain>.02 && Running>.5 && far<110. && cover<.95)
{
    FRill rill;
    float3 down = N*dot(N,up)-up; // (up, laid into the face and turned about: it points down the fall)
    float steep = length(down)/max(level,.05);
    if (c.wall > .5)
    {
        // On a wall: along it and down it.
        float along = (alongU > .5 ? c.at.x+c.corner.x-2000.*floor(c.corner.x/2000.) : c.at.y+c.corner.y-2000.*floor(c.corner.y/2000.))*TileM;
        runs = rill.Run(float2(along,-c.rise*TileM),float2(0.,1.),min(steep,3.),high,rain,View.GameTime,far);
        runLean = (alongU > .5 ? AxisU.rgb : AxisV.rgb)*runs.y-up*runs.z;
    }
    else
    {
        float2 fall = float2(dot(down,AxisU.rgb),dot(down,AxisV.rgb));
        fall /= max(length(fall),1.e-4);
        runs = rill.Run((c.corner-2000.*floor(c.corner/2000.)+c.at)*TileM,fall,steep,high,rain,View.GameTime,far);
        runLean = AxisU.rgb*runs.y+AxisV.rgb*runs.z;
    }
    runs *= 1.-cover; runs.x *= 1.-pool;
    float wetted = saturate(runs.x/.3); runs.x = saturate((runs.x-.3)/.7); // (the damp margin, and the water itself)
    color = color*lerp(1.,.80,wetted)*lerp(1.,.78,runs.x)+.11*runs.w;
    rough = lerp(lerp(rough,rough*.75,wetted),lerp(.06,.22,struck),runs.x*(1.-.6*runs.w));
}
float dust = saturate(SurfaceState.y)*smoothstep(.45,.85,level)*(1.-damp)*(1.-cover)*(.55+.45*high);
// (On a green world that is a paler bloom on bare soil and stone; leaves and grass shed it, and a wood keeps its floor dark.)
dust *= lerp((1.-saturate(country.a*1.4))*(1.-.85*layers.a)*.5,1.,Arid);
color = lerp(color,lerp(color*1.15+.02,float3(.47,.31,.18),Arid),.55*dust);
rough = lerp(rough,.95,dust);
lean *= 1.-.9*max(pool,runs.x);
lean += runLean*runs.x;

// A river that the mesh is too coarse to carry: the same water in the same place, dark and smooth, from orbit down to where the
// water's own surface takes over.
float river = finer.b*finer.b*(1.-hangs)*(1.-skin)*(1.-cover);
[branch] if (river>.003)
{
    float ruffle = Tone.At(P,900.,95.)*.6+Tone.At(P,260.,96.)*.4;
    color = lerp(color,lerp(float3(.014,.026,.026),float3(.030,.044,.038),ruffle),river);
    rough = lerp(rough,lerp(.10,.26,saturate(ruffle+.3*smoothstep(400.,6000.,far))),river);
    lean *= 1.-river; ao = lerp(ao,1.,river); damp = max(damp,river); sand *= 1.-river;
}

#include_way

float strong = lerp(1.25,1.,saturate(size));
Normal = normalize(N+lean*strong-N*dot(lean*strong,N)*.6);
AO = saturate(ao*(1.-.6*hollow3));
Rough = clamp(rough,.05,1.);
SpecularLevel = lerp(.34,.24,sand);
// Far off the grain is finer than a pixel and only its mirror is left, a white sheen at flat angles. Real ground shades it away.
SpecularLevel *= lerp(1.,.12,smoothstep(12.,140.,far)*(1.-damp)*(1.-pool)*(1.-cover));
SpecularLevel *= 1.-.65*storm*max(max(pool,runs.x),.6*damp);
// Past the last drawn blade a meadow is still a field of upright blades: with the sun behind one sees their lit sides, toward it their shade and a little light through them, and never a
// sheen. As a floor it was a ninth as light as the grass before it with a low sun behind, and glared like wet ground toward one. What blades standing every which way send to the eye:
// (sin f + (pi-f) cos f)/pi, f the angle between eye and sun round the compass, and the same from the other side for what comes through. The normal is turned until the light falls on it
// as strongly as that. (FieldLight: share of level leaves, of upright ones, of light through them; y 0: as before.)
[branch] if (FieldLight.y>.001 && turf>.004)
{
    float stands = turf*max(smoothstep(.70,.98,far/ended),bare)*(1.-saturate(woods))*(1.-saturate(cover))*(1.-saturate(max(pool,runs.x)))*(1.-river);
    float3 sun = ResolvedView.AtmosphereLightDirection[0].xyz, eye = normalize(Parameters.CameraVector);
    float high1 = dot(N,sun), over = dot(N,eye); float3 sunFlat = sun-N*high1, eyeFlat = eye-N*over;
    float sunLow = length(sunFlat), eyeLow = length(eyeFlat), c1 = clamp(dot(sunFlat,eyeFlat)/max(sunLow*eyeLow,1e-4),-1.,1.), f = acos(c1);
    float lit = (sqrt(max(1.-c1*c1,0.))+(3.14159265-f)*c1)/3.14159265;
    float light = FieldLight.x*high1+FieldLight.y*sunLow*(lit+FieldLight.z*(lit-c1))*eyeLow/(eyeLow+.35*max(over,0.));
    // (By night, and with the sun on the horizon, the ground's own: the turned normal is right for this one light only.)
    stands *= smoothstep(.01,.07,high1);
    [branch] if (stands>.004)
    {
        float3 beside = N-sun*high1; beside /= max(length(beside),1e-4); float w = saturate(light);
        Normal = normalize(lerp(Normal,sun*w+beside*sqrt(max(1.-w*w,0.)),stands));
        color *= lerp(1.,clamp(light,1.,1.6),stands); Rough = lerp(Rough,1.,stands); SpecularLevel *= 1.-stands;
    }
}
// The painted woods stand too: with a low sun behind one sees the lit side of every crown, toward it their dark one with a little light through the leaves. Lit as a floor they paled at noon and
// went out in the evening beside the trees in front of them. A ball's light by the angle between eye and sun, measured from how the paint was matched to the trees (sun at 40 degrees, 60 aside), so
// that this picture stays as it is. And where the wood ends its shadow lies on the open land, as long as the sun is low. (CrownLight: how much, light through the leaves, the shadow; all 0: as before.)
[branch] if (max(CrownLight.x,CrownLight.z)>.001 && StandOn>.5 && gone>.004)
{
    float3 sun = ResolvedView.AtmosphereLightDirection[0].xyz, eye = normalize(Parameters.CameraVector);
    float rises = dot(up,sun), day = smoothstep(.01,.07,rises), over = saturate(dot(up,eye)), now = saturate(dot(Normal,sun)), light = now;
    [branch] if (day>.004)
    {
        [branch] if (CrownLight.x>.001 && stood>.004)
        {
            float2 c2 = clamp(float2(dot(sun,eye),.643*over-.383*sqrt(saturate(1.-over*over))),-.9999,.9999), f = acos(c2);
            float2 lit = (sqrt(1.-c2*c2)+(3.14159265-f)*c2)/3.14159265; lit += CrownLight.y*(lit-c2);
            // (The grain of the crowns goes on: what it adds to the slope's own light it adds to theirs.)
            light = lerp(light,.643*lit.x/max(lit.y,.05)*clamp(now/max(dot(N,sun),.08),.35,1.8),CrownLight.x*stood*(1.-cover));
        }
        [branch] if (CrownLight.z>.001 && country.a<.75 && skin<.5 && far<40000.)
        {
            float2 to = float2(dot(sun,AxisU.rgb),dot(sun,AxisV.rgb)); float flat1 = max(length(to),1.e-3), wide = max(Grid.z*TileM,1.);
            float reach = min(lerp(9.,19.,saturate(W.r/.8))*flat1/max(rises,.05),320.), hidden = 0.;
            [unroll] for (int k=1;k<=3;++k)
            {
                float2 there = saturate(UV3+to/flat1*(reach*(k-.4)/3.)/wide);
                hidden = max(hidden,Texture2DSampleLevel(TCountry,TDetailSampler,(there*(CountryTexels-1.)+.5)/CountryTexels,0.).a);
            }
            // (One wood behind another: only what is more open than what stands toward the sun lies in shade.)
            light *= 1.-CrownLight.z*gone*(1.-stood)*smoothstep(.12,.55,hidden-country.a);
        }
        light = lerp(now,light,day);
        float w = saturate(light); float3 beside = Normal-sun*dot(Normal,sun); float side1 = length(beside);
        [branch] if (abs(light-now)>.002 && side1>1.e-3) { Normal = normalize(sun*w+beside/side1*sqrt(max(1.-w*w,0.))); color *= clamp(light,1.,1.6); }
    }
}
// The painted trees that stand: their own light, sun and sky apart. (By night, and with the sun on the horizon, the ground's: the turned normal is right for this one light only.)
[branch] if (stoodLit.x>.004)
{
    float3 sun = ResolvedView.AtmosphereLightDirection[0].xyz;
    float now = saturate(dot(Normal,sun)), w = saturate(lerp(now,stoodLit.y,stoodLit.x*smoothstep(.01,.07,dot(up,sun))));
    float3 beside = drawn-sun*dot(drawn,sun); beside /= max(length(beside),1.e-4);
    Normal = normalize(lerp(Normal,sun*w+beside*sqrt(max(1.-w*w,0.)),stoodLit.x));
    AO *= lerp(1.,stoodLit.z,stoodLit.x); SpecularLevel *= 1.-.8*stoodLit.x; Rough = lerp(Rough,1.,stoodLit.x);
}
Emissive = 0.;
[branch] if (Probe>.5 && Probe<3.5)
{
    // 1 the colour alone, 2 which way it faces beside the drawn face and (blue) how wrong the place on the patch is, 3 shade, roughness and share of the wall: lit as level ground.
    color = Probe<1.5 ? color : Probe<2.5 ? float3(saturate(dot(Normal,drawn)),saturate(dot(N,drawn)),saturate(length(ddx(patchM)-ddx(besideM))/max(length(ddx(besideM)),1.e-5))) : float3(AO,Rough,c.wall);
    Normal = up; AO = 1.; Rough = .9;
}
return max(color,.002);
