// Painted trees that stand. One text for the ground's shader (country_ground.hlsl) and for the test and the lab, so only what HLSL and C++ both know: numbers, no vectors.
//
// A crown painted flat on the ground (far_crowns.hlsl) is a light disc wherever one stands and however low the sun: beside real spruces in evening light a painted wood was pale dots on teal.
// Here each point asks which crown the eye's ray meets first on its way down through the wood: a cone where needles grow, an egg where leaves do, one tree to a cell. What side of it one sees
// and whether another stands between it and the sun follow from that alone, for every height of the sun and every way of looking (Li & Strahler's cases, met one by one).
struct FStoodCrowns
{
    float hit;         // 1: a crown, 0: none met
    float sunny;       // the light that falls on it there, as the cosine a floor would have to the sun
    float sky;         // how much of the sky it sees, 0..1
    float lotA, lotB;  // two lots of that tree, for its tone
    float high;        // how high in the wood, 0..1
    // the tree of a cell, and where a ray meets it
    float px, py, tall, low, wide, own, two, upper, lower; bool cone;

    bool Tree(STOOD_WOOD int cellU, int cellV, int gu, int gv, float inU, float inV, float cellM, float tallM, float needles)
    {
        uint n = uint(cellU+gu)*1664525u+uint(cellV+gv)*22695477u+1013904223u;
        n = ((n>>((n>>28)+4u))^n)*277803737u; n ^= n>>22;
        float a = float(n&1023u)/1023., b = float((n>>10)&1023u)/1023., c = float((n>>20)&1023u)/1023.;
        n = n*747796405u+2891336453u; n ^= n>>16;
        float d = float(n&1023u)/1023., f = float((n>>20)&1023u)/1023.;
        own = float((n>>10)&1023u)/1023.; two = a;
        float du = inU-float(gu)-.5-.8*(a-.5), dv = inV-float(gv)-.5-.8*(b-.5); // from its trunk to the point asked for, in cells
        float room = STOOD_STANDS(du,dv)-d;
        if (room <= 0.) { return false; }
        // (Where the wood grows thin the last trees are small ones, and none comes or goes at a stroke.)
        tall = tallM*(.55+.65*c)*smoothstep(-.02,.15,room); px = du*cellM; py = dv*cellM; cone = f*.999 < needles;
        wide = max(tall*(cone ? .125 : .21),.36*cellM*smoothstep(0.,.15,room)); // (young trees stand as close as their crowns are wide)
        low = tall*(cone ? .10 : .30);
        return true;
    }
    // The ray goes level by run metres toward (toU, toV) for each metre it climbs, and passes the level place (x, y) from the trunk at height nought.
    bool Meets(float x, float y, float toU, float toV, float run, float torn)
    {
        float w = wide*torn, along = x*toU+y*toV, off = x*x+y*y, A, B, C;
        if (cone) { float k = w/(tall-low); A = run*run-k*k; B = along*run+k*k*tall; C = off-k*k*tall*tall; }
        else { float mid = .5*(tall+low), half1 = .5*(tall-low), k = w/half1; A = run*run+k*k; B = along*run-k*k*mid; C = off-k*k*(half1*half1-mid*mid); }
        float root = B*B-A*C;
        if (root <= 0. || abs(A) < 1.e-6) { return false; }
        root = sqrt(root);
        float one = (-B+root)/A, other = (-B-root)/A;
        upper = max(one,other); lower = min(one,other);
        if (upper > tall) { upper = lower; } // (steeper than the cone's side: the other lies on its mirror over the top)
        return upper <= tall && upper >= low;
    }
    // inU, inV: the point in its cell, 0..1; cellM: width of a cell; eyeU, eyeV: the level way to the eye, a unit; eyeUp: how steep it is to the eye (sine); sunU, sunV, sunUp: the way to the sun, a unit in all three;
    // tallM: how tall the grown trees are; needles: the share of cones; torn: about 1, uneven from place to place, for ragged outlines.
    void Look(STOOD_WOOD int cellU, int cellV, float inU, float inV, float cellM, float eyeU, float eyeV, float eyeUp, float sunU, float sunV, float sunUp, float tallM, float needles, float torn)
    {
        hit = 0.; sunny = 0.; sky = .2; lotA = .5; lotB = .5; high = 0.;
        float run = sqrt(max(1.-eyeUp*eyeUp,0.))/max(eyeUp,.12), topM = tallM*1.2;
        float back = topM*run/cellM, stepC = clamp(back/8.+.05,.05,back > 8. ? 1. : .75), atHigh = 0., faces = 0.; // the ray comes in over the wood `back` cells nearer to the eye
        for (int m=0;m<27;++m)
        {
            float along = back-stepC*float(m/3), across = .85*(float(m%3)-1.);
            // (A closed wood is met in the first steps: what is still to come lies lower than what was found.)
            if (m%3 == 0 && atHigh > (along+1.3)*cellM/max(run,.05)) { break; }
            if (!Tree(STOOD_PASS cellU,cellV,int(floor(inU+eyeU*along-eyeV*across)),int(floor(inV+eyeV*along+eyeU*across)),inU,inV,cellM,tallM,needles)) { continue; }
            if (!Meets(px,py,eyeU,eyeV,run,torn) || upper <= atHigh) { continue; }
            atHigh = upper; hit = 1.; lotA = own; lotB = two;
            float qx = px+eyeU*run*upper, qy = py+eyeV*run*upper, nx = qx/(wide*wide), ny = qy/(wide*wide), nz = (upper-.5*(tall+low))/(.25*(tall-low)*(tall-low));
            if (cone) { float away = max(sqrt(qx*qx+qy*qy),.01); nx = qx/away; ny = qy/away; nz = wide/(tall-low); }
            faces = (nx*sunU+ny*sunV+nz*sunUp)/max(sqrt(nx*nx+ny*ny+nz*nz),1.e-5);
        }
        // (Looking flat over the wood the steps end before the floor: what is there is crown too, deep between the others.)
        float left = (back-stepC*8.)*cellM/max(run,.05);
        if (hit < .5 && left > 1.) { hit = 1.; atHigh = left; faces = .25; }
        float level = sqrt(max(1.-sunUp*sunUp,0.)), toU = sunU/max(level,1.e-3), toV = sunV/max(level,1.e-3), way = level/max(sunUp,.05);
        // Is another tree between it and the sun? The next ones only; the farther ones, higher up the ray, by the room their tops take there.
        float light = 1.;
        if (atHigh < topM)
        {
            float standU = inU+eyeU*run*atHigh/cellM, standV = inV+eyeV*run*atHigh/cellM; // where it is, in cells
            for (int k=0;k<9;++k)
            {
                float along = .55+.8*float(k/3), across = .85*(float(k%3)-1.);
                if (!Tree(STOOD_PASS cellU,cellV,int(floor(standU+toU*along-toV*across)),int(floor(standV+toV*along+toU*across)),inU,inV,cellM,tallM,needles)) { continue; }
                float x = px+(eyeU*run-toU*way)*atHigh, y = py+(eyeV*run-toV*way)*atHigh;
                if (Meets(x,y,toU,toV,way,torn) && upper > atHigh+1.2) { light *= .12; break; }
            }
            float farther = saturate(1.-(atHigh+2.5*cellM/max(way,.05))/(tallM*.95)), trees = STOOD_HERE/(cellM*cellM), wideM = tallM*lerp(.17,.115,needles);
            light *= exp(-trees*farther*farther*.5*wideM*tallM*way);
        }
        float depth = saturate(1.-atHigh/(tallM*.95));
        high = 1.-depth; sky = lerp(.14,1.,exp(-1.7*depth));
        // (Twigs, not a wall: a little light goes round the sides of a crown and through it.)
        sunny = light*(hit > .5 ? .90*saturate((faces+.12)/1.12)+.08*saturate(.3-faces) : sunUp*lerp(1.,.6,STOOD_HERE));
    }
};
