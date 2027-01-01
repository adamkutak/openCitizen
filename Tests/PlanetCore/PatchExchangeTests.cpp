#include "PlanetNoise.h"
#include "PlanetPatchExchange.h"
#include "PlanetSizes.h"
#include "TestHarness.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <unordered_set>

using namespace planet;

TEST(patch_mixed_refinement_and_coarsening_are_atomic) {
    const NodeId a{0, 4, 1, 2};
    const NodeId b{3, 5, 8, 6};
    const NodeId c{0, 4, 2, 2};
    const NodeId d{5, 9, 19, 38};
    const std::vector<uint64_t> shown{
        packNodeId(a), packNodeId(b), packNodeId({0, 5, 4, 4}), packNodeId({0, 6, 9, 11})};
    const std::vector<NodeId> desired{d, {0, 5, 2, 4}, c, b, {0, 7, 14, 21}, {0, 5, 2, 5}};
    const auto plan = planPatchExchanges(shown, desired);
    CHECK(plan.size() == 3);
    if (plan.size() != 3) return;
    CHECK(plan[0].reveal == std::vector<uint64_t>{packNodeId(d)});
    CHECK(plan[0].retire.empty());
    CHECK(plan[1].reveal.size() == 3);
    CHECK(plan[1].retire == std::vector<uint64_t>{packNodeId(a)});
    CHECK(plan[2].reveal == std::vector<uint64_t>{packNodeId(c)});
    CHECK(plan[2].retire.size() == 2);
}

TEST(patch_arrival_order_never_leaves_a_hole_or_overlapping_parent) {
    LodParams params;
    params.minLevel = 2;
    params.maxLevel = 10;
    params.splitDistanceFactor = 1.18;
    params.horizonCulling = false;
    std::vector<NodeId> before;
    selectLeaves({params.radiusM + 10.0, 0.0, 0.0}, 0.0, params, before);
    for (const Vec3d at : {Vec3d{0.0, -params.radiusM - 40., 0.0}, Vec3d{110000., 100., -14000.},
                           Vec3d{29300., 29300., 29300.}, Vec3d{-53100., 44., 98.}}) {
        std::vector<uint64_t> displayed;
        for (const auto& n : before) displayed.push_back(packNodeId(n));
        std::vector<NodeId> after;
        selectLeaves(at, 0., params, after);
        auto plan = planPatchExchanges(displayed, after);
        std::reverse(plan.begin(), plan.end());
        std::unordered_set<uint64_t> current(displayed.begin(), displayed.end());
        for (const auto& x : plan) {
            double area = 0.;
            for (const auto key : x.reveal) {
                CHECK(current.insert(key).second);
                area += std::ldexp(1.0, -2 * unpackNodeId(key).level);
            }
            for (const auto key : x.retire) {
                CHECK(current.erase(key) == 1);
                area -= std::ldexp(1.0, -2 * unpackNodeId(key).level);
            }
            CHECK(area == 0.);
            for (const auto key : x.reveal) {
                NodeId node = unpackNodeId(key);
                while (node.level > 0) {
                    --node.level;
                    node.x >>= 1;
                    node.y >>= 1;
                    CHECK(!current.count(packNodeId(node)));
                }
            }
        }
        CHECK(current.size() == after.size());
        for (const auto& n : after) CHECK(current.count(packNodeId(n)) == 1);
        before = after;
    }
}

namespace {
using Keys = std::unordered_set<uint64_t>;
using Leaves = std::vector<NodeId>;
constexpr double radius = 640000.;
const Vec3d valley = normalized({.878127888489217,.07035735322302682,-.4732243171107328});

LodParams arden() {
    return {radius,0.,13562.,4,16,1.18,true};
}

Leaves view(const Vec3d& dir, double agl, const LodParams& p) {
    Leaves leaves;
    constexpr double ground=337.;
    selectLeaves(dir*(p.radiusM+ground+agl),ground,p,leaves);
    orderTerrainLeaves(leaves,dir,p.maxLevel);
    CHECK(!leaves.empty());
    CHECK(leaves.front()==eyeLeaf(dir,agl,p));
    CHECK(leaves.front()==nodeContaining(dir,leaves.front().level));
    return leaves;
}

int covers(const Keys& keys, NodeId n) {
    int result=0;
    for (;;) {
        result+=int(keys.count(packNodeId(n)));
        if (n.level==0) return result;
        --n.level; n.x>>=1; n.y>>=1;
    }
}

void checkFrontier(const Keys& keys) {
    for (auto k:keys) CHECK(covers(keys,unpackNodeId(k))==1);
}

double area(uint64_t key) { return std::ldexp(1.,-2*unpackNodeId(key).level); }

struct Stream {
    Keys shown;
    Keys ready;
    TerrainPlan plan;
    size_t done=0;

    int publish(bool sameArea=false) {
        const auto count=publishTerrain(plan.exchanges,6,
            [&](uint64_t k) { return shown.count(k); },
            [&](uint64_t k) { return ready.count(k); },
            [&](const PatchExchange& change) {
                double delta=0.;
                for (auto k:change.retire) {
                    CHECK(shown.erase(k)==1);
                    delta-=area(k);
                }
                for (auto k:change.reveal) {
                    CHECK(ready.erase(k)==1);
                    CHECK(shown.insert(k).second);
                    delta+=area(k);
                }
                if (sameArea) CHECK(delta==0.);
            });
        done+=size_t(count);
        return count;
    }

    void finish(const Leaves& leaves,bool sameArea=false) {
        for (const auto& x:plan.exchanges) ready.insert(x.reveal.begin(),x.reveal.end());
        while (publish(sameArea)) {}
        CHECK(done==plan.exchanges.size());
        CHECK(ready.empty());
        CHECK(shown.size()==leaves.size());
        for (auto n:leaves) CHECK(shown.count(packNodeId(n)));
    }
};
}

TEST(terrain_retargets_depend_on_clearance_and_pending_work) {
    const Vec3d start{0.,50005.,0.};
    CHECK(!shouldRetargetTerrain(start,{12.,50005.,0.},50000.,16.,true));
    CHECK(shouldRetargetTerrain(start,{24.,50005.,0.},50000.,16.,true));
    CHECK(!shouldRetargetTerrain(start,{24.,50005.,0.},50000.,16.,false));
    CHECK(shouldRetargetTerrain(start,{40.,50005.,0.},50000.,16.,false));
    CHECK(shouldRetargetTerrain(start,{700.,50005.,0.},50000.,16.,false));
    CHECK(!shouldRetargetTerrain({0.,90000.,0.},{0.,90500.,0.},50000.,16.,true));
    CHECK(shouldRetargetTerrain({0.,90000.,0.},start,50000.,16.,false));
    CHECK(shouldRetargetTerrain({0.,55005.,0.},{50.,55005.,0.},55000.,16.,false));
}

TEST(powered_approach_keeps_one_surface_when_the_pilot_reverses_course) {
    constexpr double ground=337., r=radius+ground, edge=15.34;
    const auto p=arden();
    const auto right=normalized(cross(valley,{0.,0.,1.}));
    const auto start=valley*(r+1300.);
    CHECK(length(projectTerrainEye(start,right*7.,r,edge)-start)==0.);
    CHECK(std::abs(length(projectTerrainEye(start,-valley*3400.,r,edge))-r-650.)<1.e-6);
    Stream s;
    auto leaves=view(valley,1300.,p);
    for (auto n:leaves) s.shown.insert(packNodeId(n));
    Vec3d eye=start;
    for (int tick=0;tick<100;++tick) {
        const auto forward=tick<40 || tick>80 ? right : -right;
        const auto v=forward*(tick<60 ? 230. : 88.)-normalized(eye)*(tick<60 ? 95. : 17.);
        eye=eye+v*.2;
        const ArrivalView forecast{projectTerrainEye(eye,v,r,edge),ground};
        CHECK(length(forecast.positionM-eye)<=.70*length(v)+1.e-6);
        CHECK(length(forecast.positionM)>=r);
        selectLeaves(eye,ground,p,leaves,&forecast);
        const auto direction=normalized(eye);
        orderTerrainLeaves(leaves,direction,p.maxLevel,&forecast);
        CHECK(leaves.front()==nodeContaining(direction,leaves.front().level));
        s.plan=planTerrainStream({s.shown.begin(),s.shown.end()},leaves,5);
        s.done=0;
        Keys needed,queued;
        for (auto n:leaves) needed.insert(packNodeId(n));
        for (const auto& x:s.plan.exchanges) {
            needed.insert(x.retire.begin(),x.retire.end());
            queued.insert(x.reveal.begin(),x.reveal.end());
        }
        std::erase_if(s.shown,[&](auto k){ return !needed.count(k); });
        std::erase_if(s.ready,[&](auto k){ return !queued.count(k); });
        // Simulate a small, changing worker budget and delayed neighbours.
        int budget=8+tick%9;
        for (const auto& x:s.plan.exchanges) for (auto key:x.reveal) {
            if (budget && (key+tick)%5!=0 && s.ready.insert(key).second) --budget;
        }
        for (int frame=0;frame<3;++frame) {
            s.publish();
            CHECK(covers(s.shown,nodeContaining(direction,p.maxLevel))==1);
        }
        checkFrontier(s.shown);
    }
    s.finish(leaves);
}

TEST(merges_fill_missing_children_before_refining_distant_slopes) {
    const NodeId full{2,5,2,4}, partial{2,5,2,5};
    const auto a=packNodeId(full), b=packNodeId(partial);
    std::vector<uint64_t> children;
    for (uint32_t y=8;y<=9;++y) for (uint32_t x=4;x<=5;++x)
        children.push_back(packNodeId({2,6,x,y}));
    CHECK(!fillsTerrainHole({{a},children}));
    CHECK(!fillsTerrainHole({children,{a}}));
    CHECK(!fillsTerrainHole({{},children}));
    CHECK(fillsTerrainHole({{a},{}}));
    const auto corner=packNodeId({2,7,8,20});
    CHECK(fillsTerrainHole({{b},{corner}}));
    children.push_back(corner);
    // Put the fully covered merge beyond the eye ring.
    Leaves desired;
    for (uint32_t i=0;i<9;++i) {
        desired.push_back({3,5,i,9});
        children.push_back(packNodeId(desired.back()));
    }
    desired.push_back(full);
    desired.push_back(partial);
    Stream s;
    s.shown.insert(children.begin(),children.end());
    s.plan=planTerrainStream(children,desired,5);
    CHECK(s.plan.coverEnd==1);
    const auto& first=s.plan.exchanges.front();
    CHECK(first.retire==std::vector<uint64_t>{corner});
    CHECK(first.reveal==std::vector<uint64_t>{b});
    s.finish(desired);
}

TEST(arrival_on_foot_draws_the_near_ground_first_and_no_stand_in_overlaps) {
    const auto p=arden();
    for (const Vec3d& at : {valley, normalized(Vec3d{1.,1.,.98}), normalized(Vec3d{-.2,.9,.4})}) {
        const auto leaves=view(at,1.7,p);
        const size_t near=std::min<size_t>(40,leaves.size());
        for (const bool turned : {false,true}) {
            Stream s;
            // Half the ground still lies there from before a turn, or none at all.
            if (turned) for (size_t i=0;i<leaves.size();i+=2) s.shown.insert(packNodeId(leaves[i]));
            s.plan=planTerrainStream({s.shown.begin(),s.shown.end()},leaves,5,near,4);
            // The near ground heads the plan, each patch by itself and nothing far among it.
            size_t missing=0;
            for (size_t i=0;i<near;++i) missing+=!s.shown.count(packNodeId(leaves[i]));
            for (size_t i=0,next=0;i<missing;++i,++next) {
                while (s.shown.count(packNodeId(leaves[next]))) ++next;
                CHECK(s.plan.exchanges[i].reveal==std::vector<uint64_t>{packNodeId(leaves[next])});
                CHECK(s.plan.exchanges[i].retire.empty());
            }
            // Whatever comes back from the workers, and in whatever order, no two patches lie over one another.
            std::vector<uint64_t> asked;
            for (const auto& x:s.plan.exchanges) asked.insert(asked.end(),x.reveal.begin(),x.reveal.end());
            for (size_t i=0;i<asked.size();++i) {
                s.ready.insert(asked[(i*7919)%asked.size()]);
                if (i%40==0) { while (s.publish()) {} checkFrontier(s.shown); }
            }
            s.finish(leaves);
        }
    }
}

TEST(on_the_way_down_large_tiles_near_by_give_way_in_steps) {
    const auto p=arden();
    for (const Vec3d& at : {valley, normalized(Vec3d{1.,1.,.98}), normalized(Vec3d{-.2,.9,.4})}) {
        const auto above=view(at,8000.,p), leaves=view(at,300.,p); size_t largest[2]={};
        for (const size_t stepped : {size_t{9},size_t{80}}) {
            Stream s; for (const NodeId& n:above) s.shown.insert(packNodeId(n));
            const size_t near=std::min<size_t>(80,leaves.size());
            s.plan=planTerrainStream({s.shown.begin(),s.shown.end()},leaves,5,near,4,stepped);
            const Keys close=[&] { Keys k; for (size_t i=0;i<near;++i) k.insert(packNodeId(leaves[i])); return k; }();
            size_t& most=largest[stepped>9];
            for (const auto& x:s.plan.exchanges) for (const uint64_t key:x.reveal) if (close.count(key)) { most=std::max(most,x.reveal.size()); break; }
            std::vector<uint64_t> asked;
            for (const auto& x:s.plan.exchanges) asked.insert(asked.end(),x.reveal.begin(),x.reveal.end());
            for (size_t i=0;i<asked.size();++i) {
                s.ready.insert(asked[i]);
                if (i%16==0) { while (s.publish()) {} checkFrontier(s.shown); }
            }
            while (s.publish()) {}
            // (Seen from higher up the horizon was wider; what lies beyond the new one goes later.)
            size_t missing=0; for (const NodeId& n:leaves) missing+=!s.shown.count(packNodeId(n));
            CHECK(missing==0);
        }
        // (Whole, a tile waits for all that is under it: that was the wall beside finished ground.)
        CHECK(largest[1]<=8);
        CHECK(largest[0]>=largest[1]);
    }
}

TEST(jump_spool_retains_both_horizons_and_picks_the_two_camera_tiles_first) {
    const auto p=arden();
    const Vec3d corner=normalized({1.,1.,1.});
    const auto verify=[](const Leaves& requested,const Keys& joint) {
        for (const NodeId n:requested) {
            // The joint view may refine a patch but cannot remove any
            // part of it, even where the other eye clips the horizon.
            const auto descendants=[&](auto&& self,NodeId node)->bool {
                if (joint.count(packNodeId(node))) return true;
                if (node.level>=16) return false;
                for (unsigned i=0;i<4;++i) {
                    if (!self(self,{node.face,uint8_t(node.level+1),2*node.x+i%2,2*node.y+i/2})) return false;
                }
                return true;
            };
            CHECK(descendants(descendants,n));
        }
    };
    for (const Vec3d from : {valley,corner}) {
        for (const Vec3d to : {from,-from,normalized(from+Vec3d{0.,.33,.15}),normalized({-.3,.92,.77})}) {
            for (double agl:{2.,3000.,200000.}) {
                const auto here=view(from,agl,p), there=view(to,200000.,p);
                const ArrivalView arrival{to*(radius+337.+200000.),337.};
                Leaves combined;
                selectLeaves(from*(radius+337.+agl),337.,p,combined,&arrival);
                orderTerrainLeaves(combined,from,p.maxLevel,&arrival);
                Keys joint;
                for (auto n:combined) CHECK(joint.insert(packNodeId(n)).second);
                checkFrontier(joint);
                verify(here,joint);
                verify(there,joint);
                CHECK(combined.front()==nodeContaining(from,combined.front().level));
                const auto destination=combined.front()==nodeContaining(to,combined.front().level)
                    ? combined.front() : combined[1];
                CHECK(destination==nodeContaining(to,destination.level));
                Stream s;
                for (auto n:here) s.shown.insert(packNodeId(n));
                s.plan=planTerrainStream({s.shown.begin(),s.shown.end()},combined,2);
                s.finish(combined);
            }
        }
    }
}

TEST(cold_landing_schedules_true_eye_before_any_temporary_ancestor) {
    const auto p=arden();
    std::vector<Vec3d> sites{valley,normalized({1.,1.,1.}),normalized({-.999999,1.,-1.}),{0.,0.,1.}};
    for (int j=0; j<60; ++j) {
        const double z=(j+.5)/30.-1.;
        const double r=std::sqrt(1.-z*z);
        sites.push_back({r*std::cos(j*2.39996),r*std::sin(j*2.39996),z});
    }
    for (auto dir:sites) {
        const auto leaves=view(dir,1.8,p);
        for (int option=0;option<3;++option) {
            Stream s;
            if (option==1) for (size_t i=1;i<5;++i) s.shown.insert(packNodeId(leaves[i]));
            if (option==2) s.shown.insert(packNodeId(leaves.front()));
            s.plan=planTerrainStream({s.shown.begin(),s.shown.end()},leaves,5);
            const auto eye=packNodeId(leaves.front());
            if (!s.shown.count(eye)) {
                CHECK(s.plan.exchanges.front().retire.empty());
                CHECK(s.plan.exchanges.front().reveal==std::vector<uint64_t>{eye});
                s.ready.insert(eye);
                CHECK(s.publish()==1);
                CHECK(s.shown.count(eye));
            }
            for (int i=0;i<9;++i) {
                const auto key=packNodeId(leaves[i]);
                if (!s.shown.count(key)) s.ready.insert(key);
            }
            while (s.publish()) {}
            for (int i=0;i<9;++i) CHECK(s.shown.count(packNodeId(leaves[i])));
            s.finish(leaves);
        }
    }
}

TEST(whole_horizon_is_disjoint_during_flight_and_after_a_partial_restart) {
    for (auto dir : {valley,normalized({1.,1.,1.}),normalized({1.,-1.,0.}),Vec3d{0.,0.,1.}}) {
        for (double agl : {2.,80.,345.,1095.,1200.,3220.,8190.,8300.,26000.,150000.}) {
            const auto leaves=view(dir,agl,arden());
            for (size_t cached : {0u,1u,9u}) {
                Stream s;
                for (size_t i=0;i<cached;++i) s.shown.insert(packNodeId(leaves[i]));
                const int level=agl>.10*radius ? 2 : agl>.02*radius ? 3 : 5;
                s.plan=planTerrainStream({s.shown.begin(),s.shown.end()},leaves,level);
                CHECK(s.plan.coverEnd>0);
                CHECK(s.plan.coverEnd<leaves.size());
                // Even children that have already finished must wait for
                // their parent before they can draw into its footprint.
                for (size_t i=s.plan.coverEnd;i<s.plan.exchanges.size();++i) {
                    for (auto k:s.plan.exchanges[i].reveal) CHECK(s.ready.insert(k).second);
                }
                CHECK(!s.publish());
                s.ready.clear();
                for (size_t i=0;i<s.plan.coverEnd;++i) {
                    const auto& seed=s.plan.exchanges[i];
                    CHECK(seed.retire.empty());
                    for (auto k:seed.reveal) CHECK(s.ready.insert(k).second);
                }
                while (s.publish()) {}
                checkFrontier(s.shown);
                for (auto n:leaves) CHECK(covers(s.shown,n)==1);
                Stream restarted;
                restarted.shown=s.shown;
                restarted.plan=planTerrainStream({s.shown.begin(),s.shown.end()},leaves,level);
                restarted.finish(leaves);
                s.finish(leaves);
            }
        }
    }
}

TEST(land_watch_counts_only_while_land_is_wanted) {
    LandWatch w;
    CHECK(!w.late(true, 0, 10.0));
    CHECK(!w.late(true, 5, 12.0));
    CHECK(!w.late(false, 5, 12.1));
    // A quiet minute, then four tiles are asked for: nobody has waited yet. (43 minutes of play brought 62 false alarms by this.)
    CHECK(!w.late(false, 5, 72.0));
    CHECK(!w.late(true, 5, 72.1));
    CHECK(!w.late(true, 5, 75.0));
    CHECK(!w.late(true, 9, 75.05));
    // None arrives: said after three seconds, and again after three more.
    CHECK(!w.late(true, 9, 78.0));
    CHECK(w.late(true, 9, 78.2));
    CHECK(!w.late(true, 9, 79.0));
    CHECK(w.late(true, 9, 81.3));
    CHECK(!w.late(true, 10, 81.4));
}

// (coarseness given: the way down in even steps, neighbours never far apart.)
TEST(even_steps_go_two_levels_at_a_time_and_end_at_what_is_wanted) {
    const double r = kArdenRadiusM;
    uint64_t lot = 7;
    const auto roll = [&] { return hashToUnit(lot = mix64(lot + 1)); };
    LodParams lod;
    lod.radiusM = r; lod.maxHeightM = 6000.0; lod.minLevel = 4; lod.maxLevel = 17; lod.splitDistanceFactor = 1.6;
    for (int k = 0; k < 90; ++k) {
        const double z = 1.8 * roll() - 0.9, a = 6.283 * roll(), q = std::sqrt(1.0 - z * z);
        const Vec3d d(q * std::cos(a), q * std::sin(a), z), side = normalized(cross(d, Vec3d(0, 0, 1)));
        const double from = std::pow(10.0, 1.0 + 4.5 * roll()), to = std::pow(10.0, 0.4 + 4.0 * roll());
        const Vec3d now = normalized(d * r + side * (4000.0 * roll())) * (r + to);
        std::vector<NodeId> was, want;
        selectLeaves(d * (r + from), 0.0, lod, was);
        selectLeaves(now, 0.0, lod, want);
        orderTerrainLeaves(want, normalized(now), 17);
        std::unordered_set<uint64_t> shown;
        for (const auto& n : was) { if (k % 3 != 1 || roll() > 0.3) { shown.insert(packNodeId(n)); } } // (every third time with holes)
        if (k % 7 == 0) { shown.clear(); }
        const auto plan = planTerrainStream({shown.begin(), shown.end()}, want, to > 0.02 * r ? 3 : 5, 9 + static_cast<size_t>(40.0 * roll()), 4, 9,
            [&](const NodeId& n) { const double e = nodeEdgeLengthM(n, r); return e / std::max(to, length(nodeCenterDirection(n) * r - now) - 0.7 * e); });
        for (const auto& c : plan.exchanges) {
            CHECK(!c.reveal.empty());
            for (auto key : c.retire) { CHECK(shown.erase(key) == 1); }
            for (auto key : c.reveal) {
                CHECK(shown.insert(key).second);
                if (c.retire.size() == 1) { CHECK(unpackNodeId(key).level <= unpackNodeId(c.retire.front()).level + 2); }
            }
        }
        for (const auto& n : want) { CHECK(shown.count(packNodeId(n)) == 1); }
        checkFrontier(shown);
    }
}

// (one level at a time, with merges brought forward: no holes, the same end, never more than one level finer in one exchange, and what stands too much goes first.)
TEST(single_steps_keep_the_ground_whole_and_merge_first_when_too_much_stands) {
    const double r = kArdenRadiusM;
    uint64_t lot = 5;
    const auto roll = [&] { return hashToUnit(lot = mix64(lot + 1)); };
    LodParams lod;
    lod.radiusM = r; lod.maxHeightM = 6000.0; lod.minLevel = 4; lod.maxLevel = 17; lod.splitDistanceFactor = 1.3;
    int first = 0, crowded = 0;
    for (int k = 0; k < 60; ++k) {
        const double z = 1.8 * roll() - 0.9, a = 6.283 * roll(), q = std::sqrt(1.0 - z * z), high = 20.0 * std::pow(200.0, roll());
        const Vec3d d(q * std::cos(a), q * std::sin(a), z), way = normalized(cross(d, Vec3d(0.0, 0.0, 1.0)));
        const Vec3d eye = d * (r + high), next = normalized(d * r + way * 1200.0) * (r + high);
        std::vector<NodeId> was, want;
        selectLeaves(eye, 0.0, lod, was);
        selectLeavesAlong(next, 0.0, normalized(d * r + way * 1600.0) * (r + high), 0.0, lod, want);
        orderTerrainLeaves(want, normalized(next), 17);
        std::unordered_set<uint64_t> shown;
        for (const auto& n : was) { if (k % 3 != 1 || roll() > 0.3) { shown.insert(packNodeId(n)); } }
        TileSteps steps;
        steps.levels = 1; steps.most = k % 2 ? shown.size() / 2 : 0;
        const auto plan = planTerrainStream({shown.begin(), shown.end()}, want, 5, 9, 4, 9,
            [&](const NodeId& n) { const double e = nodeEdgeLengthM(n, r); return e / std::max(high, length(nodeCenterDirection(n) * r - next) - 0.7 * e); }, {}, steps);
        const auto merges = [](const PatchExchange& c) { return c.reveal.size() == 1 && c.retire.size() > 1; };
        if (steps.most && std::any_of(plan.exchanges.begin() + std::ptrdiff_t(plan.coverEnd), plan.exchanges.end(), merges)) { ++crowded; first += merges(plan.exchanges[plan.coverEnd]); }
        for (const auto& c : plan.exchanges) {
            CHECK(!c.reveal.empty());
            for (auto key : c.retire) { CHECK(shown.erase(key) == 1); }
            for (auto key : c.reveal) {
                CHECK(shown.insert(key).second);
                if (c.retire.size() == 1) { CHECK(unpackNodeId(key).level <= unpackNodeId(c.retire.front()).level + 1); }
            }
        }
        for (const auto& n : want) { CHECK(shown.count(packNodeId(n)) == 1); }
        checkFrontier(shown);
    }
    CHECK(crowded > 10);
    CHECK(first == crowded);
}

// (what is due along the way is at least as fine as what is due from any point of it, without gaps; and from a place to the same place it is what that place asks for.)
TEST(leaves_along_the_way_serve_every_eye_on_it) {
    const double r = kArdenRadiusM;
    LodParams lod;
    lod.radiusM = r; lod.maxHeightM = 6000.0; lod.minLevel = 4; lod.maxLevel = 17; lod.splitDistanceFactor = 1.3;
    for (int k = 0; k < 12; ++k) {
        const double a = 0.5 * k + 0.1, z = 0.8 * std::sin(1.7 * k), q = std::sqrt(1.0 - z * z), high = 15.0 * std::pow(1.8, k);
        const Vec3d d(q * std::cos(a), q * std::sin(a), z), from = d * (r + high), to = normalized(d * r + normalized(cross(d, Vec3d(0.0, 0.0, 1.0))) * (100.0 + 200.0 * k)) * (r + high);
        std::vector<NodeId> along, one;
        selectLeavesAlong(from, 0.0, to, 0.0, lod, along);
        std::unordered_set<uint64_t> has;
        for (const auto& n : along) { has.insert(packNodeId(n)); }
        CHECK(has.size() == along.size());
        checkFrontier(has);
        for (double at : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            selectLeaves(from + (to - from) * at, 0.0, lod, one);
            for (NodeId n : one) { // (either it, or finer ones under it: no tile above it)
                while (n.level > 0) { n.x >>= 1; n.y >>= 1; --n.level; CHECK(has.count(packNodeId(n)) == 0); }
            }
        }
        selectLeavesAlong(from, 0.0, from, 0.0, lod, along);
        selectLeaves(from, 0.0, lod, one);
        CHECK(along.size() == one.size());
        has.clear();
        for (const auto& n : along) { has.insert(packNodeId(n)); }
        for (const auto& n : one) { CHECK(has.count(packNodeId(n)) == 1); }
    }
}

// (ahead given: what is only passed through on the way to the landing place makes few tiles; no holes, the same end, and the place itself after far less work.)
TEST(narrow_steps_reach_the_landing_place_with_few_tiles_and_end_the_same) {
    const double r = kArdenRadiusM;
    uint64_t lot = 11;
    const auto roll = [&] { return hashToUnit(lot = mix64(lot + 1)); };
    LodParams lod;
    lod.radiusM = r; lod.maxHeightM = 6000.0; lod.minLevel = 4; lod.maxLevel = 16; lod.splitDistanceFactor = 1.3;
    double whole = 0.0, narrow = 0.0;
    for (int k = 0; k < 40; ++k) {
        const double z = 1.8 * roll() - 0.9, a = 6.283 * roll(), q = std::sqrt(1.0 - z * z), high = 2000.0 + 6000.0 * roll(); // (from higher up no such land is wanted yet)
        const Vec3d d(q * std::cos(a), q * std::sin(a), z), eye = d * (r + high);
        ArrivalView land;
        land.positionM = normalized(d * r + normalized(cross(d, Vec3d(0, 0, 1))) * (0.3 * high)) * (r + 0.1 * high);
        const Vec3d foot = normalized(land.positionM);
        std::vector<NodeId> was, want;
        selectLeaves(d * (r + 5.0 * r), 0.0, lod, was);
        selectLeaves(eye, 0.0, lod, want, &land);
        orderTerrainLeaves(want, d, 16, &land);
        const TileAhead ahead = [&](const NodeId& n) { const double e = nodeEdgeLengthM(n, r); return e > 800.0 && length(nodeCenterDirection(n) - foot) * r - 0.71 * e < 600.0; };
        const TileCoarseness coarse = [&](const NodeId& n) { const double e = nodeEdgeLengthM(n, r); return (ahead(n) ? 1e4 : 1.0) * e / std::max(high, length(nodeCenterDirection(n) * r - eye) - 0.7 * e); };
        for (int way = 0; way < 2; ++way) {
            std::unordered_set<uint64_t> shown;
            for (const auto& n : was) { shown.insert(packNodeId(n)); }
            const auto plan = planTerrainStream({shown.begin(), shown.end()}, want, 5, 9, 4, 9, coarse, way ? ahead : TileAhead{});
            const auto there = [&] { for (uint64_t key : shown) { if (ahead(unpackNodeId(key))) { return false; } } return true; };
            int made = 0, until = -1;
            for (const auto& c : plan.exchanges) {
                for (auto key : c.retire) { CHECK(shown.erase(key) == 1); }
                for (auto key : c.reveal) { CHECK(shown.insert(key).second); ++made; }
                if (until < 0 && there()) { until = made; }
            }
            for (const auto& n : want) { CHECK(shown.count(packNodeId(n)) == 1); }
            checkFrontier(shown);
            CHECK(until > 0);
            (way ? narrow : whole) += until;
        }
    }
    std::printf("    tiles until the landing place carries a wood: whole steps %.0f, narrow %.0f\n", whole / 40.0, narrow / 40.0);
    CHECK(narrow < 0.7 * whole);
}

// After a leap: no hole that the picture shows stands behind any other work, the far too coarse follows at once, nothing is lost or doubled, and the end is what is wanted.
TEST(land_in_the_picture_comes_before_the_land_behind_the_eye) {
    const auto p = arden();
    const double r = p.radiusM, high = 300.0;
    const Vec3d up = normalized(Vec3d(.31, -.52, .47)), on = normalized(cross(up, {0., 0., 1.})), eye = up * (r + high);
    const auto want = view(up, high, p);
    const TileCoarseness coarse = [&](const NodeId& n) { const double e = nodeEdgeLengthM(n, r); return e / std::max(high, length(nodeCenterDirection(n) * r - eye) - .7 * e); };
    const TileAhead seen = [&](const NodeId& n) { const Vec3d to = nodeCenterDirection(n) * r - eye; return dot(to, on) > .4 * length(to) - nodeEdgeLengthM(n, r) && length(to) < 55000.; };
    const std::vector<uint64_t> there;
    TileSteps steps; steps.seen = seen;
    auto today = planTerrainStream(there, want, 5, 0, 4, 9, coarse), next = planTerrainStream(there, want, 5, 0, 4, 9, coarse, {}, steps);
    const auto kind = [&](const PatchExchange& c) { return c.retire.empty() ? (seen(unpackNodeId(c.reveal.front())) ? 0 : 2) : coarse(unpackNodeId(c.retire.front())) >= steps.urgent ? 1 : 3; };
    int last = 0, holes = 0, urgent = 0;
    for (const auto& c : next.exchanges) { const int k = kind(c); CHECK(k >= last); last = k; holes += k == 0; urgent += k == 1; }
    CHECK(holes > 3); CHECK(urgent > 0);
    const auto sorted = [](const TerrainPlan& plan) { std::vector<std::vector<uint64_t>> all; for (const auto& c : plan.exchanges) { auto one = c.reveal; one.insert(one.end(), c.retire.begin(), c.retire.end()); all.push_back(one); } std::sort(all.begin(), all.end()); return all; };
    CHECK(sorted(today) == sorted(next));
    Keys shown, ready;
    for (const auto& c : next.exchanges) { for (auto k : c.reveal) { CHECK(ready.insert(k).second); } }
    for (int guard = 0; guard < 4000 && publishTerrain(next.exchanges, 6, [&](uint64_t k) { return shown.count(k) > 0; }, [&](uint64_t k) { return ready.count(k) > 0; },
        [&](const PatchExchange& c) { for (auto k : c.retire) { shown.erase(k); } for (auto k : c.reveal) { shown.insert(k); } }) > 0; ++guard) { checkFrontier(shown); }
    Keys end; for (const auto& n : want) { end.insert(packNodeId(n)); }
    CHECK(shown == end);
}

// From 300 m the missing land in the picture comes as large as it looks: the view is closed after a few tiles, the nine nearest keep their own shape, and nothing else changes.
TEST(missing_land_comes_as_large_as_it_looks) {
    const auto p = arden();
    const double r = p.radiusM, high = 300.0;
    const Vec3d up = normalized(Vec3d(.31, -.52, .47)), on = normalized(cross(up, {0., 0., 1.})), eye = up * (r + high);
    const auto want = view(up, high, p);
    const TileCoarseness coarse = [&](const NodeId& n) { const double e = nodeEdgeLengthM(n, r); return e / std::max(high, length(nodeCenterDirection(n) * r - eye) - .7 * e); };
    TileSteps steps; steps.seen = [&](const NodeId& n) { const Vec3d to = nodeCenterDirection(n) * r - eye; return dot(to, on) > .4 * length(to) - nodeEdgeLengthM(n, r) && length(to) < 55000.; };
    auto near = planTerrainStream({}, want, 5, 9, 4, 9, coarse, {}, steps);
    steps.bySize = true;
    auto large = planTerrainStream({}, want, 5, 9, 4, 9, coarse, {}, steps);
    double last = 1e300; int holes = 0;
    for (const auto& c : large.exchanges) { if (!c.retire.empty() || !steps.seen(unpackNodeId(c.reveal.front()))) { break; } const double now = coarse(unpackNodeId(c.reveal.front())); CHECK(now <= last); last = now; ++holes; }
    CHECK(holes > 12);
    const auto sorted = [](const TerrainPlan& plan) { std::vector<std::vector<uint64_t>> all; for (const auto& c : plan.exchanges) { auto one = c.reveal; one.insert(one.end(), c.retire.begin(), c.retire.end()); all.push_back(one); } std::sort(all.begin(), all.end()); return all; };
    CHECK(sorted(near) == sorted(large));
    for (size_t i = 0; i < 9; ++i) { const uint64_t own = packNodeId(want[i]); CHECK(std::any_of(large.exchanges.begin(), large.exchanges.end(), [&](const PatchExchange& c) { return c.retire.empty() && c.reveal.front() == own; })); }
}

TEST(orbital_parent_refines_in_bounded_steps_without_holes_or_overlap) {
    auto p=arden();
    p.horizonCulling=false;
    for (auto dir : {valley,normalized({.893,.213,-.391}),normalized({0.,1.,.04}),
                     normalized({-1.,.999999,-1.}),normalized({.001,-.001,.99})}) {
        const auto leaves=view(dir,1.75,p);
        Stream s;
        for (auto n:leaves) {
            while (n.level>p.minLevel) { --n.level; n.x>>=1; n.y>>=1; }
            s.shown.insert(packNodeId(n));
        }
        s.plan=planTerrainStream({s.shown.begin(),s.shown.end()},leaves,5);
        const auto eye=packNodeId(leaves.front());
        int uploads=0;
        for (auto& c:s.plan.exchanges) {
            if (s.shown.count(eye)) break;
            CHECK(c.reveal.size()<=8);
            for (auto k:c.reveal) { CHECK(s.ready.insert(k).second); ++uploads; }
            CHECK(s.publish(true)==1);
            CHECK(covers(s.shown,leaves.front())==1);
            checkFrontier(s.shown);
        }
        CHECK(s.shown.count(eye));
        CHECK(uploads<=48);
        s.finish(leaves,true);
    }
}

TEST(ready_large_split_wins_before_unrelated_horizon_seeds) {
    const auto leaves=view(valley,2.,arden());
    Stream s;
    s.shown.insert(packNodeId(nodeContaining(valley,5)));
    s.plan=planTerrainStream({s.shown.begin(),s.shown.end()},leaves,5);
    const auto first=s.plan.exchanges.front();
    CHECK(first.retire.size()==1);
    CHECK(first.reveal.size()+first.retire.size()>6);
    for (const auto& x:s.plan.exchanges) if (x.retire.empty()) s.ready.insert(x.reveal.front());
    CHECK(!s.ready.empty());
    for (auto k:first.reveal) s.ready.insert(k);
    CHECK(s.publish()==1);
    for (auto k:first.reveal) CHECK(s.shown.count(k));
    s.finish(leaves);
}

TEST(shuffled_worker_completion_and_rapid_turns_converge) {
    const auto p=arden();
    Stream s;
    for (auto dir : {valley,normalized({1.,1.,1.}),normalized({-1.,.1,-.3})}) {
        const auto leaves=view(dir,35.,p);
        s.plan=planTerrainStream({s.shown.begin(),s.shown.end()},leaves,5);
        Keys inUse;
        for (auto n:leaves) inUse.insert(packNodeId(n));
        for (auto& c:s.plan.exchanges) inUse.insert(c.retire.begin(),c.retire.end());
        std::erase_if(s.shown,[&](auto k) { return !inUse.count(k); });
        s.ready.clear();
        s.done=0;
        for (const auto& x:s.plan.exchanges) for (auto k:x.reveal) CHECK(s.ready.insert(k).second);
        std::reverse(s.plan.exchanges.begin(),s.plan.exchanges.end());
        for (int frame=0;frame<18;++frame) {
            CHECK(s.publish()>0);
            checkFrontier(s.shown);
        }
    }
    s.finish(view(normalized({-1.,.1,-.3}),35.,p));
}

// Down along a straight path the foreseen place is the same from the first moment to the last, over sloping ground too, and nothing is
// foreseen where no landing is under way.
TEST(ForeseenLandingHoldsStillAndIsTrue) {
    const double r=640000.;
    const Vec3d foot=normalized(Vec3d(.4,-.6,.5)), side=normalized(cross(foot,{0.,0.,1.}));
    const auto height=[&](const Vec3d& d) { return 200.+.12*r*dot(d-foot,side); };
    const Vec3d down=normalized(side*.8-foot*.6), end=foot*(r+200.);
    for (double togo=6000.; togo>60.; togo*=.7) {
        const Vec3d eye=end-down*togo;
        const double clear=length(eye)-r-height(normalized(eye));
        ArrivalView at;
        CHECK(foreseenLanding(eye,down*std::max(20.,togo*.06),clear,r,height,at));
        const double off=length(normalized(at.positionM)-foot)*r;
        CHECK(off<.03*togo+1.);
        CHECK(std::abs(at.groundHeightM-height(normalized(at.positionM)))<1.e-6);
        CHECK(length(at.positionM)>r+at.groundHeightM+1.9);
    }
    ArrivalView none;
    const Vec3d high=foot*(r+1200.);
    CHECK(!foreseenLanding(high,side*300.,1000.,r,height,none));
    CHECK(!foreseenLanding(high,foot*80.,1000.,r,height,none));
    CHECK(!foreseenLanding(foot*(r+90200.),foot*-900.,90000.,r,height,none));
    CHECK(!foreseenLanding(high,Vec3d(0.,0.,0.),1000.,r,height,none));
}
