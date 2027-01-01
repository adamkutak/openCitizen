// Single trees painted on the ground where none stand yet or none are drawn any more. One text for the ground's shader (country_ground.hlsl) and for the
// test (Tests/PlanetCore/FarCrownTests.cpp), so only what HLSL and C++ both know: numbers, no vectors.
//
// The land is parted into square cells with one tree at most in each. Whether it stands, how wide and how light it is follows from its cell and from the
// wood at its trunk, never from the place that asks: so each place that a crown reaches paints the same tree, whole. A place asks the cells round its own,
// and no crown with its shade may reach farther than those (kReach of a cell), or it would end on a straight line.
struct FFarCrowns
{
    float high;       // of the highest crown over this place, 0..1; 0: none
    float outU, outV; // which way its surface leans there
    float lotA, lotB; // two lots of that tree, for its tone
    float shade;      // 1 at the foot of a tree .. 0

    // cellU, cellV: this place's cell; inU, inV: the place in it, 0..1; cellM: how wide the cell is. viewU, viewV: the level way the eye looks; longer: how
    // much longer than wide a crown is drawn along it, 1..1.4. ragged: about 1, uneven from place to place. least: the smallest crown, in cells (below nought: as wide, but in a closed wood; one less again: crowns there of more uneven size and outline). around: how many cells to ask each way (1).
    void Grow(CROWN_WOOD int cellU, int cellV, float inU, float inV, float cellM, float viewU, float viewV, float longer, float ragged, float least, int around)
    {
        high = 0.; outU = 0.; outV = 0.; lotA = .5; lotB = .5; shade = 0.;
        // (least below nought: a closed wood. Crown on crown and farther from the middle of their cells, so less drawn out and with a narrow foot of shade: none may reach past the cells asked.)
        bool closed = least<0., mixed = least<-1.;
        float along = 1.-1./clamp(longer,1.,closed ? 1.25 : 1.4), uneven = clamp(ragged,.7,closed && !mixed ? 1.2 : 1.25), astray = closed ? .95 : .7;
        int side = 2*around+1;
        for (int m=0;m<side*side;++m)
        {
            int atU = m%side-around, atV = m/side-around;
            uint n = uint(cellU+atU)*1664525u+uint(cellV+atV)*22695477u+1013904223u;
            n = ((n>>((n>>28)+4u))^n)*277803737u; n ^= n>>22;
            float a = float(n&1023u)/1023., b = float((n>>10)&1023u)/1023., c = float((n>>20)&1023u)/1023.;
            n = n*747796405u+2891336453u; n ^= n>>16;
            float d = float(n&1023u)/1023., e = float((n>>10)&1023u)/1023.;
            float fromU = inU-float(atU)-.5-astray*(a-.5), fromV = inV-float(atV)-.5-astray*(b-.5); // from its trunk to this place, in cells
            float room = CROWN_STANDS(fromU,fromV)-d;                                        // (the wood at the trunk)
            if (room > 0.)
            {
                // (Where the wood grows thin the last trees are small ones, and none comes or goes at a stroke.)
                float wide = cellM*(mixed ? lerp(-least-1.08,.64,c) : closed ? lerp(-least,.60,c) : lerp(least,.485,c*sqrt(c)))*smoothstep(0.,.12,room)*uneven;
                float u = fromU*cellM, v = fromV*cellM, back = (u*viewU+v*viewV)*along;
                u = (u-viewU*back)/wide; v = (v-viewV*back)/wide;
                float r2 = u*u+v*v, top = (1.-r2)*wide/(.485*1.25*cellM);
                shade = max(shade,saturate(closed ? (1.09-sqrt(r2))/.09 : (1.33-sqrt(r2))/.33)*smoothstep(0.,.12,room));
                if (top > high) { high = top; outU = u; outV = v; lotA = e; lotB = a; }
            }
        }
    }
};
