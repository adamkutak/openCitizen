// Walks, runs and flees over flights of steps with the rules of SpaceTread.h, as ASpaceNpc::FloorUnder and Advance put them together.
#include "SpaceTread.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

struct FAt { double X, Y; };
using FGround = std::function<double(double, double)>; // the height at a place; the flights go up along X

// Is there a footing at the height of the place itself? (Four probes along the world's axes, however the flight lies.)
static bool Footing(const FGround& G, FAt P, bool Prior)
{
    const double Here = G(P.X, P.Y);
    SpaceTread::FFoot Foot;
    int Supported = 0;
    int Which = -1;
    for (auto [X, Y] : {FAt{16,0}, FAt{-16,0}, FAt{0,16}, FAt{0,-16}}) {
        ++Which;
        const double Z = G(P.X+X, P.Y+Y)-Here;
        if (Z > 26. || Z < -28.) continue; // out of the probe's reach
        Foot.Put(Which, Z);
        Supported += std::abs(Z) <= 16.;
    }
    return Supported >= 3 || (!Prior && Foot.Holds());
}

// The foot of the body's capsule pushed ahead: how far it gets, and what it meets.
static bool Meets(const FGround& G, FAt P, FAt Way, double Reach, double Over, double Radius, FAt& Hit, double& Top)
{
    const double Bottom = G(P.X, P.Y)+Over-60.+Radius; // the middle of the lower ball
    for (double Go = 0.; Go <= Reach; Go += 1.)
        for (double A = 0.; A < 6.283; A += .2)
            for (double R = 0.; R <= Radius; R += 4.) {
                const FAt Q{P.X+Way.X*Go+std::cos(A)*R, P.Y+Way.Y*Go+std::sin(A)*R};
                if (G(Q.X, Q.Y) > Bottom-std::sqrt(Radius*Radius-R*R)) {
                    Hit = Q; Top = Bottom-std::sqrt(Radius*Radius-R*R)-G(P.X, P.Y); return true;
                }
            }
    return false;
}

static double Tallest = SpaceTread::HighRise; // what LeadsUp is asked with; MaxRise: before

struct FWalk { int Lost = 0, Stopped = 0; double Far = 0.; };

static FWalk Go(const FGround& G, FAt P, double Heading, double Speed, double Dt, double Length, bool Prior)
{
    FWalk Out;
    const FAt Way{std::cos(Heading), std::sin(Heading)};
    const double Step = Speed*Dt;
    for (double Gone = 0.; Gone < Length; Gone += Step) {
        FAt Hit{}; double Top = 0.;
        if (Meets(G, P, Way, Step+26., 92., 24., Hit, Top)) {
            const double X = Hit.X-P.X, Y = Hit.Y-P.Y, Off = std::hypot(X, Y), Here = G(P.X, P.Y);
            const auto Floor = [&](double Ahead, double& Z) {
                Z = G(P.X+X/Off*Ahead, P.Y+Y/Off*Ahead)-Here; return std::abs(Z) < 72.; };
            if (Prior || !SpaceTread::LeadsUp(Top, Off, Floor, Tallest) || Meets(G, P, Way, Step+1., 98.+std::clamp(G(P.X+Way.X*Step, P.Y+Way.Y*Step)-G(P.X, P.Y), 0., 2.*SpaceTread::MaxRise), 24., Hit, Top)) { ++Out.Stopped; return Out; }
        }
        P = {P.X+Way.X*Step, P.Y+Way.Y*Step};
        Out.Far += Step;
        Out.Lost += !Footing(G, P, Prior);
    }
    return Out;
}

// The real thing: the feet of the wide steps with their grating, as the collision mesh has them (stair_foot.txt).
struct FCell { float Z = 0.f; bool Steep = false; };
struct FReal
{
    double X0 = 0., Y0 = 0.;
    std::vector<double> Lanes;
    std::vector<std::vector<FCell>> Rows; // by y, then x
    bool In(double X, double Y, double Edge) const { return X >= X0+Edge && X < X0+Rows[0].size()-Edge && Y >= Y0+Edge && Y < Y0+Rows.size()-Edge; }
    FCell At(double X, double Y) const
    {
        const auto Pick = [](double V, size_t Many) { return static_cast<size_t>(std::clamp(std::lround(V), 0L, static_cast<long>(Many)-1)); };
        const auto& Row = Rows[Pick(Y-Y0, Rows.size())];
        return Row[Pick(X-X0, Row.size())];
    }
};

static std::vector<FReal> Read(const char* File)
{
    std::vector<FReal> Out;
    std::ifstream In(File);
    assert(In);
    for (std::string Line; std::getline(In, Line);) {
        std::istringstream Is(Line);
        std::string Word;
        if (!(Is >> Word) || Word == "#") continue;
        if (Word == "window") { Out.emplace_back(); Is >> Out.back().X0 >> Out.back().Y0; continue; }
        if (Word == "lanes") { for (double Y = 0.; Is >> Y;) Out.back().Lanes.push_back(Y); continue; }
        std::vector<FCell> Row;
        for (std::string Run; Is >> Run;) {
            const size_t X = Run.find('x');
            Row.insert(Row.end(), std::stoul(Run), {std::strtof(Run.c_str()+X+1, nullptr), Run.back() == 's'});
        }
        Out.back().Rows.insert(Out.back().Rows.end(), std::stoul(Word), Row);
    }
    return Out;
}

enum class ERule { Bars, BarsAround, Sole }; // the first two mends felt for the grating with a ball; the third looks at what a sole is

// A ball of 7 cm let down on the place from 18 cm over it, as ASpaceNpc felt for bars. 1e9: no answer. bIn: no room for it.
static double Ball(const FReal& F, FAt P, double Level, bool& bIn)
{
    double Top = -1.e9, High = 1.e9;
    for (int X = -7; X <= 7; ++X)
        for (int Y = -7; Y <= 7; ++Y)
            if (X*X+Y*Y <= 49) { const double Z = F.At(P.X+X, P.Y+Y).Z-Level, Rests = Z+std::sqrt(49.-X*X-Y*Y)-7.; if (Rests > Top) { Top = Rests; High = Z; } }
    bIn = Top > 18.;
    return bIn || Top < -5. || std::abs(High) > 5. ? 1.e9 : High;
}

template<class FPlace>
static bool Stands(const FPlace& F, FAt P, double Turn, ERule Rule)
{
    const double Here = F.At(P.X, P.Y).Z;
    SpaceTread::FFoot Foot;
    int Supported = 0, Same = 0, Up = 0, Down = 0;
    for (int I = 0; I < 4; ++I) {
        const double A = Turn+(I/2+I%2*2)*1.5707963267949; // one way, its opposite, then the other two
        const FCell C = F.At(P.X+16.*std::cos(A), P.Y+16.*std::sin(A));
        const double Z = C.Z-Here, Off = std::abs(Z);
        if (Z > 26. || Z < -28.) continue;
        Supported += !C.Steep && Off <= 16.;
        if (Rule == ERule::Sole) Foot.Put(I, Z, C.Steep ? 0. : 1.);
        else if (!C.Steep && Off <= SpaceTread::MaxRise) ++(Off <= SpaceTread::Level ? Same : Z > 0. ? Up : Down);
    }
    if (Rule != ERule::Sole) return Supported >= 3 || (Same+Up+Down >= 3 && (Same >= 2 || (Up > 0 && Down > 0)));
    return Supported >= 3 || Foot.Holds();
}

// Things nobody is to stand on, and kerbs, where they may as before. The second half of the answer: whatever lies 5 cm under a sole carries it, but not a rail, a wheel or a bank.
struct FShape
{
    std::function<double(double, double)> G;
    double Lean(double X, double Y) const { return 1./std::sqrt(1.+std::pow((G(X+.2, Y)-G(X-.2, Y))/.4, 2)+std::pow((G(X, Y+.2)-G(X, Y-.2))/.4, 2)); }
    FCell At(double X, double Y) const { return {static_cast<float>(G(X, Y)), Lean(X, Y) < SpaceTread::Flat}; }
};

static void NotToStandOn()
{
    constexpr double Rad = 3.14159265358979/180.;
    const auto Slope = [=](double Deg) { return [=](double X, double) { return X*std::tan(Deg*Rad); }; };
    const auto Cap = [=](double High, double Wide, double Deg) { return [=](double X, double) { return std::abs(X) > Wide/2. ? 0. : High+X*std::tan(Deg*Rad); }; };
    const auto Rim = [](double High, double Wide, double Soil) { return [=](double X, double) { return X < 0. ? 0. : X < Wide ? High : High-Soil; }; };
    const auto Wheel = [](double R, double Wide) { return [=](double X, double Y) { return std::abs(Y) > Wide/2. || std::abs(X) >= R ? 0. : R+std::sqrt(R*R-X*X); }; };
    const auto Dome = [](double High, double R) { return [=](double X, double Y) { const double D = X*X+Y*Y; return D >= R*R ? 0. : High+std::sqrt(R*R-D); }; };
    const auto Tube = [](double High, double R) { return [=](double X, double) { return std::abs(X) >= R ? 0. : High+std::sqrt(R*R-X*X); }; };
    struct FThing { const char* Name; std::function<double(double, double)> G; bool bNever; double Top = 16.; }; // top: from how high up it is the thing itself;  never: at no point of it; else: nowhere that was refused before
    const FThing Things[] = {
        {"bank of 45 degrees", Slope(45.), false}, {"bank of 50", Slope(50.), true}, {"bank of 55", Slope(55.), true}, {"bank of 65", Slope(65.), true}, {"bank of 75", Slope(75.), true},
        {"low wall, cap 30 wide at 35 degrees", Cap(45., 30., 35.), false}, {"low wall, cap 40 wide at 50", Cap(45., 40., 50.), true}, {"low wall, cap 30 wide, level", Cap(45., 30., 0.), false}, {"wall of 12", Cap(45., 12., 0.), true},
        {"kerb of 15", [](double X, double) { return X > 0. ? 15. : 0.; }, false}, {"kerb with a flank of 60 degrees", [](double X, double) { return std::clamp(X*1.732, 0., 15.); }, false}, {"kerb of 4.5", [](double X, double) { return X > 0. ? 4.5 : 0.; }, false},
        {"planter, rim of 10, soil 3 lower", Rim(45., 10., 3.), false, 44.}, {"planter, rim of 10, soil 6 lower", Rim(45., 10., 6.), false, 44.}, {"planter, rim of 10, soil 25 lower", Rim(45., 10., 25.), false, 44.}, {"empty trough, rim of 10", Rim(45., 10., 45.), true},
        {"cart wheel, 8 wide", Wheel(35., 8.), true}, {"cart wheel, 20 wide", Wheel(35., 20.), false}, {"small wheel, 12 wide", Wheel(18., 12.), true}, {"wide wheel, 60 high", Wheel(30., 40.), false}, {"truck's wheel, 1 m high", Wheel(50., 40.), false},
        {"handrail", Tube(90., 3.), true}, {"pipe of 30", Tube(20., 15.), false}, {"bollard", Dome(60., 12.), true}, {"ball of 40", Dome(20., 20.), true},
        {"foot of a railing: a post on a plate", [](double X, double Y) { const double D = std::hypot(X, Y); return D < 3. ? 100. : D < 12. ? 4.5 : 0.; }, false},
    };
    int Wrong = 0;
    for (const FThing& Thing : Things) {
        const FShape F{Thing.G};
        int Asked = 0, Then = 0, Now = 0, Fresh = 0, High = 0; double Where = 0.;
        for (double X = -60.; X <= 60.; X += 1.5)
            for (double Y = -30.; Y <= 30.; Y += 3.) {
                const double Here = F.G(X, Y);
                if (Here > 65. && Thing.Name[0] != 'h') continue; // FloorUnder takes nothing that is higher over them
                if (F.Lean(X, Y) < .72 || (Thing.bNever && Here < 5. && std::string(Thing.Name).find("bank") == std::string::npos)) continue; // the floor beside it is a floor
                for (int Turn = 0; Turn < 90; Turn += 5) {
                    const bool bThen = Stands(F, {X, Y}, Turn*Rad, ERule::Bars), bNow = Stands(F, {X, Y}, Turn*Rad, ERule::Sole);
                    ++Asked; Then += bThen; Now += bNow;
                    if (bNow && !bThen) { High += Here > Thing.Top; if (!Fresh++) Where = X; }
                }
            }
        // And the four points alone, as if the middle had been let through.
        int Bank = 0;
        for (int Turn = 0; Thing.Name[0] == 'b' && Thing.Name[1] == 'a' && Thing.Name[2] == 'n' && Turn < 90; ++Turn) Bank += Stands(F, {0., 0.}, Turn*Rad, ERule::Sole);
        const bool bWrong = High*100 > Asked || (Then == 0 && High > 0) || (Thing.bNever && (Now > 0 || Bank > 0)); // (what carried people before, the top of a barrel, may do so for a hand's breadth more; what did not, not at all)
        Wrong += bWrong;
        std::printf("  %-38s asked %6d, stood on before %6d, now %6d, new %5d%s%s%s\n", Thing.Name, Asked, Then, Now, Fresh, Fresh ? (" (from "+std::to_string(static_cast<int>(Where))+")").c_str() : "", Bank ? ", the four points alone hold on the bank" : "", bWrong ? "  WRONG" : "");
    }
    std::fflush(stdout);
    assert(Wrong == 0);
}

struct FTrip { int Sunk = 0; bool Stopped = false; double X = 0., Y = 0.; };

// One of the six across a window, a step a frame. Where there is no footing they come down on the bare land 13.4 cm under the paving, as in the game.
static FTrip Cross(const FReal& F, FAt P, FAt Way, double Step, double Turn, ERule Rule)
{
    FTrip Out;
    double Floor = F.At(P.X, P.Y).Z;
    while (F.In(P.X, P.Y, 42.)) {
        const FAt Next{P.X+Way.X*Step, P.Y+Way.Y*Step};
        // The capsule pushed ahead, and what it meets first.
        FAt Hit{}; double Top = 0.;
        const auto Meets = [&](double Reach, double Over) {
            for (double Go = 0.; Go <= Reach; Go += 1.)
                for (int X = -24; X <= 24; X += 2)
                    for (int Y = -24; Y <= 24; Y += 2)
                        if (const double Low = Over-36.-std::sqrt(std::max(0., 576.-X*X-Y*Y)); X*X+Y*Y <= 576 && F.At(P.X+Way.X*Go+X, P.Y+Way.Y*Go+Y).Z > Floor+Low) { Hit = {Way.X*Go+X, Way.Y*Go+Y}; Top = Low; return true; }
            return false;
        };
        if (Meets(Step+26., 92.)) {
            const auto Tread = [&](FAt At, double& Z) {
                const FCell C = F.At(At.X, At.Y);
                Z = C.Z-Floor;
                bool bIn = false;
                if (Rule != ERule::Sole && Z < -5.) { if (const double B = Ball(F, At, Floor, bIn); B < 1.e8) Z = B; }
                return !C.Steep && std::abs(Z) < 72.;
            };
            double Up = 0.;
            const double Away = std::hypot(Hit.X, Hit.Y);
            const bool bLeads = SpaceTread::LeadsUp(Top, Away, [&](double Ahead, double& Z) { return Tread({P.X+Hit.X/Away*Ahead, P.Y+Hit.Y/Away*Ahead}, Z); }, Rule == ERule::Sole ? Tallest : SpaceTread::MaxRise);
            Tread(Next, Up);
            if (!bLeads || Meets(Step+1., 98.+std::clamp(Up, 0., 2.*SpaceTread::MaxRise))) { Out.Stopped = true; Out.X = P.X; Out.Y = P.Y; return Out; }
        }
        double Z = F.At(Next.X, Next.Y).Z;
        if (!Stands(F, Next, Turn, Rule)) { Z = -14.; }
        if (Rule != ERule::Sole && Floor-Z > 4.) {
            bool bIn = false;
            double B = Ball(F, Next, Floor, bIn);
            for (int I = 0; Rule == ERule::BarsAround && bIn && I < 8; ++I) {
                bool bThere = false;
                const double A = Turn+I*.7853981634, Around = Ball(F, {Next.X+8.5*std::cos(A), Next.Y+8.5*std::sin(A)}, Floor, bThere);
                if (Around < 1.e8) { B = Around; break; }
            }
            if (B < 1.e8) Z = Floor+B;
        }
        P = Next; Floor = Z;
        if (Floor < F.At(P.X, P.Y).Z-SpaceTread::Sole-.5) { if (!Out.Sunk++) { Out.X = P.X; Out.Y = P.Y; } }
    }
    return Out;
}

// Any other steps or ramp: every lane across it that is free, both ways.
static void Others(const char* File)
{
    for (const FReal& F : Read(File)) {
        assert(!F.Lanes.empty());
        for (const ERule Rule : {ERule::Bars, ERule::Sole}) {
            int Trips = 0, Sunk = 0, Stopped = 0; std::string First;
            for (const double Lane : F.Lanes)
                for (const double Speed : {118., 128., 410.})
                    for (const int Dir : {1, -1})
                        for (int Turn = 0; Turn < 90; Turn += 10)
                            for (int Phase = 0; Phase < 6; ++Phase) {
                                const double Step = Speed/30., From = Dir > 0 ? F.X0+43.+Step*Phase/6. : F.X0+F.Rows[0].size()-44.-Step*Phase/6.;
                                const FTrip T = Cross(F, {From, Lane}, {static_cast<double>(Dir), 0.}, Step, Turn*3.14159265358979/180., Rule);
                                ++Trips; Sunk += T.Sunk > 0; Stopped += T.Stopped;
                                if ((T.Sunk || T.Stopped) && First.empty()) First = " (first: at "+std::to_string(T.X)+" "+std::to_string(T.Y)+", probes "+std::to_string(Turn)+", "+(Dir > 0 ? "up" : "down")+(T.Stopped ? ", stopped)" : ")");
                            }
            std::printf("%s, %s: %d trips on %zu lanes, %d sink, %d are stopped%s\n", File, Rule == ERule::Sole ? "now" : "before", Trips, F.Lanes.size(), Sunk, Stopped, First.c_str());
            std::fflush(stdout);
            assert(Rule != ERule::Sole || Sunk+Stopped == 0 || std::getenv("STAIRS_LOOK"));
        }
    }
}

static void RealSteps(const char* File)
{
    const std::vector<FReal> Windows = Read(File);
    assert(Windows.size() == 2);
    // Where the game itself lost the floor (three people in one film, the probes at 70 degrees), and where it did not a step before.
    const double Then = 70.*3.14159265358979/180.;
    for (const FAt Lost : {FAt{-525.7, -255.}, FAt{-522., 104.3}, FAt{-526.5, -75.}}) {
        assert(!Stands(Windows[0], Lost, Then, ERule::Bars));
        assert(Stands(Windows[0], Lost, Then, ERule::Sole));
    }
    assert(Stands(Windows[0], {-529.5, -255.}, Then, ERule::Bars) && Stands(Windows[0], {-540.2, -75.}, Then, ERule::Bars));
    // The six of the film: how far across the flight, how much to the side on the way up, cm a second.
    struct FWho { double Side, Aslant, Speed; };
    const FWho Six[] = {{-255., 0., 128.}, {-165., 0., 124.}, {-75., 0., 410.}, {70., 190., 118.}, {110., 0., 410.}, {265., 0., 132.}};
    for (const ERule Rule : {ERule::Bars, ERule::BarsAround, ERule::Sole}) {
        int Trips = 0, Bad = 0, Sunk = 0, Stopped = 0;
        std::string Who, First;
        for (int I = 0; I < 6; ++I) {
            int Mine = 0;
            for (const FReal& F : Windows)
                for (const int Dir : {1, -1})
                    for (int Turn = 0; Turn < 90; Turn += 10)
                        for (int Phase = 0; Phase < 32; ++Phase) {
                            const double Step = Six[I].Speed/30., Lean = Six[I].Aslant/1320., Long = std::hypot(1., Lean);
                            const double From = Dir > 0 ? F.X0+43.+Step*Phase/32. : F.X0+F.Rows[0].size()-44.-Step*Phase/32.;
                            const FTrip T = Cross(F, {From, Six[I].Side+Lean*(From+760.)}, {Dir/Long, Dir*Lean/Long}, Step, Turn*3.14159265358979/180., Rule);
                            ++Trips; Mine += T.Sunk || T.Stopped; Sunk += T.Sunk > 0; Stopped += T.Stopped;
                            if ((T.Sunk || T.Stopped) && First.empty()) First = " (first: "+std::to_string(I)+" at "+std::to_string(T.X)+" "+std::to_string(T.Y)+", probes "+std::to_string(Turn)+", "+(Dir > 0 ? "up" : "down")+")";
                        }
            Bad += Mine;
            Who += " "+std::to_string(Mine);
        }
        std::printf("real steps, %s: %d of %d trips go wrong, %d sink, %d are stopped; by person%s%s\n", Rule == ERule::Bars ? "first mend" : Rule == ERule::BarsAround ? "second mend" : "now", Bad, Trips, Sunk, Stopped, Who.c_str(), First.c_str());
        std::fflush(stdout);
        if (Rule == ERule::Bars) { assert(Bad > 0); }
        if (Rule == ERule::Sole) { assert(Bad == 0); }
    }
}

int main(int Many, char** Said)
{
    NotToStandOn();
    if (Many > 1) RealSteps(Said[1]);
    for (int I = 2; I < Many; ++I) Others(Said[I]);
    constexpr double Pi = 3.14159265358979;
    int Walks = 0, Waded = 0, Held = 0;
    for (double Rise : {15., 18., 21.})
        for (double Tread : {26., 30., 34., 40.})
            for (int Lie = 0; Lie < 90; Lie += 15) // how the flight lies to the probes
                for (int Slant : {-50, -25, 0, 25, 50})
                    for (bool Up : {true, false})
                        for (double Speed : {105., 160., 330., 520.}) {
                            const double C = std::cos(Lie*Pi/180.), S = std::sin(Lie*Pi/180.);
                            const FGround G = [=](double X, double Y) { return Rise*std::clamp(std::ceil((X*C+Y*S)/Tread), 0., 12.); };
                            const double Heading = (Lie+Slant+(Up ? 0 : 180))*Pi/180., From = Up ? -60. : 12.*Tread+40.;
                            const double Long = (12.*Tread+80.)/std::cos(Slant*Pi/180.);
                            const FAt Start{C*From, S*From};
                            const FWalk Now = Go(G, Start, Heading, Speed, 1./30., Long, false);
                            if (Now.Lost || Now.Stopped) {
                                std::printf("rise %.0f tread %.0f lies %d slant %d %s at %.0f: %d steps without a floor, stopped %d after %.0f cm\n", Rise, Tread, Lie, Slant, Up ? "up" : "down", Speed, Now.Lost, Now.Stopped, Now.Far);
                                return 1;
                            }
                            const FWalk Then = Go(G, Start, Heading, Speed, 1./30., Long, true);
                            ++Walks; Waded += Then.Lost > 0; Held += Then.Stopped > 0;
                        }
    std::printf("%d walks, all on the treads; by the old rule %d lost the floor and %d were stopped\n", Walks, Waded, Held);
    assert(Waded+Held > 0);

    // What is no flight stays none: a crate, a wall, a bench before a wall, the top of a rail.
    const auto Blocks = [](const FGround& G) { return Go(G, {-80., 0.}, 0., 160., 1./30., 200., false).Stopped > 0; };
    assert(Blocks([](double X, double) { return X > 0. ? 60. : 0.; }));
    assert(Blocks([](double X, double) { return X > 0. ? 45. : 0.; }));
    assert(Blocks([](double X, double) { return X > 30. ? 200. : X > 0. ? 21. : 0.; }));
    assert(!Footing([](double X, double Y) { return std::hypot(X, Y) < 8. ? 20. : 0.; }, {0., 0.}, false)); // a bollard's foot
    assert(!Footing([](double X, double) { return std::abs(X) < 8. ? 90. : 0.; }, {0., 0.}, false));        // a rail

    // Steps of 25 are climbed where a flight follows. One edge of that height changes nothing, whatever comes behind it. (By itself it stops nobody and never did: the body is pushed ahead 32 cm up.)
    for (const double High : {24., 25., 25.8}) {
        for (const double Back : {30., 34., 40.}) {
            const FGround Flight = [=](double X, double) { return X <= 0. ? 0. : High+std::floor(X/Back)*22.; };
            assert(!Blocks(Flight));
            Tallest = SpaceTread::MaxRise; assert(Blocks(Flight)); Tallest = SpaceTread::HighRise;
        }
        const FGround Edges[] = {
            [=](double X, double) { return X > 0. ? High : 0.; },                       // a high kerb, a platform
            [=](double X, double) { return X > 0. && X < 12. ? High : 0.; },            // a low wall
            [=](double X, double) { return X <= 0. ? 0. : X < 10. ? High : High-4.; },  // a planter and its soil
            [=](double X, double) { return X <= 0. ? 0. : X < 10. ? High : High-20.; },
            [=](double X, double) { return X <= 0. ? 0. : X < 34. ? High : High+45.; }, // a kerb before a bench
            [=](double X, double) { return X <= 0. ? 0. : X < 34. ? High : 200.; },     // and before a wall
            [=](double X, double) { return X <= 0. ? 0. : X < 12. ? High : X < 40. ? 0. : 60.; },
        };
        for (const FGround& Edge : Edges)
            for (const double Heading : {0., .3, .7, 3.14159265})
                for (const double Speed : {118., 160., 410.}) {
                    const FAt From{Heading > 3. ? 150. : -80., 0.};
                    if (Heading > 3. && Edge(150., 0.) > 40.) continue;
                    const FWalk Now = Go(Edge, From, Heading, Speed, 1./30., 200., false);
                    Tallest = SpaceTread::MaxRise;
                    const FWalk Then = Go(Edge, From, Heading, Speed, 1./30., 200., false);
                    Tallest = SpaceTread::HighRise;
                    assert(Now.Stopped == Then.Stopped && Now.Lost == Then.Lost && std::abs(Now.Far-Then.Far) < .01);
                }
    }
    assert(Blocks([](double X, double) { return X <= 0. ? 0. : 27.+std::floor(X/34.)*22.; })); // too high even for a flight

    // A flight is told from a kerb.
    const auto Heights = [](const FGround& G, double At) { return [=](double Along, double& Z) { Z = G(At+Along, 0.)-G(At, 0.); return true; }; };
    for (double Rise : {15., 18., 21.}) {
        const FGround Steps = [=](double X, double) { return Rise*std::clamp(std::ceil(X/30.), 0., 12.); };
        for (double At = 1.; At < 330.; At += 7.) assert(SpaceTread::Flight(Heights(Steps, At)));
        assert(!SpaceTread::Flight(Heights([=](double X, double) { return X > 0. ? Rise : 0.; }, 5.)));
    }
}
