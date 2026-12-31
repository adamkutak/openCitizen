#include "PlanetGrassPages.h"

#include "PlanetCubeSphere.h"
#include "PlanetGrassOffsets.h"
#include "PlanetPreview.h"
#include "PlanetTerrain.h"
#include "PlanetWoodland.h"
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace planet::grass {
namespace {

#include "PlanetGrassRootData.inl"

constexpr auto recipeOffsets() {
    std::array<int,9> starts{};
    for (int i=1; i<=8; ++i) starts[i] = starts[i-1]+roots[i];
    return starts;
}

constexpr auto starts = recipeOffsets();

// Each D1..D8 is a prefix within each layer of the original D8. Assemble
// contiguous views once, at compile time, preserving the GLB vertex order.
constexpr auto makeRecipes() {
    std::array<std::array<PageRoot,starts[8]>,3> table{};
    for (int type=0; type<3; ++type) {
        for (int d=1; d<=8; ++d) {
            int dst = starts[d-1];
            const auto& full = fullFieldPlants[type];
            for (int i=0; i<8*d; ++i) table[type][dst++] = full[i];
            for (int i=0; i<roots[d]-9*d; ++i) table[type][dst++] = full[64+i];
            for (int i=0; i<d; ++i) table[type][dst++] = full[89+i];
        }
    }
    return table;
}

constexpr auto recipes = makeRecipes();
constexpr int tilesPerFace = pageSide << pageLevel;
constexpr double pitchRad = (kPi*.5)/tilesPerFace;

struct PatchGrid {
    const PagePatch* patch;
    double x0, y0, step; // mesh cells at page origin and per tile
};

struct Contact {
    Vec3d point;
    Vec3d normal;
    double slopeCos;
    const PageVertex *a, *b, *c;
    double wa, wb, wc;

    double sample(float PageVertex::* field) const {
        return wa*(a->*field) + wb*(b->*field) + wc*(c->*field);
    }
};

bool validPatch(const PagePatch& patch) {
    if (patch.resolution < 1) return false;
    const auto side = static_cast<size_t>(patch.resolution)+1u;
    return patch.vertices.size()/side == side && patch.vertices.size()%side == 0;
}

struct PageGrid {
    PatchGrid quadrants[4];
    Vec3d n, u, v;
    double u0, v0;
    mutable double miss = 0.; // the farthest any plant fell outside its triangle, in shares of it

    bool init(NodeId id, const PageSource& source) {
        if (id.level != pageLevel || id.face >= kFaceCount || id.x >= (1u<<pageLevel) ||
            id.y >= (1u<<pageLevel) || !source.quadrants[0]) return false;
        faceAxes(id.face,n,u,v);
        u0 = double(id.x*pageSide)*pitchRad-kPi*.25;
        v0 = double(id.y*pageSide)*pitchRad-kPi*.25;
        const auto* first = source.quadrants[0];
        if (first->node.level <= pageLevel) {
            const int shift = pageLevel-first->node.level;
            const NodeId ancestor{id.face, first->node.level, id.x>>shift, id.y>>shift};
            if (!(first->node == ancestor) || !validPatch(*first)) return false;
            const double cells = double(first->resolution)/(1u<<shift);
            const uint32_t mask = (1u<<shift)-1u;
            for (int i=0; i<4; ++i) {
                if (source.quadrants[i] != first) return false;
                quadrants[i] = {first, (id.x&mask)*cells, (id.y&mask)*cells, cells/pageSide};
            }
        } else {
            for (unsigned i=0; i<4; ++i) {
                const auto* child = source.quadrants[i];
                const NodeId expected{id.face, pageLevel+1, id.x*2+(i&1u), id.y*2+(i>>1)};
                if (!child || !(child->node == expected) || !validPatch(*child)) return false;
                const double cells = child->resolution;
                quadrants[i] = {child, -(i&1u ? cells : 0.), -(i&2u ? cells : 0.), 2.*cells/pageSide};
            }
        }
        return true;
    }

    // Half-open ownership, including the central tile on a child boundary.
    // Offsets stay inside the L15 page but may cross either L16 boundary.
    bool contact(double x, double y, const Vec3d& dir, Contact& hit) const {
        const auto& grid = quadrants[int(x>=pageSide*.5)+2*int(y>=pageSide*.5)];
        const auto& patch = *grid.patch;
        const auto cell = [&](double c) { return std::clamp(int(c), 0, patch.resolution-1); };
        const auto stride = static_cast<size_t>(patch.resolution)+1;
        const int i = cell(grid.x0+x*grid.step), j = cell(grid.y0+y*grid.step);
        const auto* a = patch.vertices.data()+stride*size_t(j)+size_t(i);

        // The radial plane through the true 00--11 diagonal chooses the
        // correct facet after the cube's tangent warp and vertex rounding.
        const Vec3d anchor = patch.origin+toDouble(a->offset);
        const Vec3d q = cross(dir,anchor);
        const Vec3d diagonal = toDouble(a[stride+1].offset)-toDouble(a->offset);
        const bool lower = dot(q,diagonal) <= 0.;
        const auto* b = a+(lower ? 1 : stride+1);
        const auto* c = a+(lower ? stride+1 : stride);
        const Vec3d along = toDouble(b->offset)-toDouble(a->offset);
        const Vec3d across = toDouble(c->offset)-toDouble(a->offset);
        const Vec3d normal = cross(along,across);
        const double det = dot(dir,normal);
        if (!(det>0.) || !std::isfinite(det)) { miss = 1.; return false; }
        const double wb = -dot(q,across)/det, wc = dot(q,along)/det, wa = 1.-wb-wc;
        // A stored float vertex on an exact grid edge can land a few
        // micrometres inside its neighbour. And where a steep patch is laid on
        // straight lines between the corners of its coarse edge, its vertices
        // stand off their own radial line by a quarter of the rise over one
        // edge cell against the radius: 1.e-4 of a cell under a gorge wall on
        // a patch of a kilometre. Such a plant goes to the edge, too.
        constexpr double slack = 1.e-2;
        const double off = std::max({-wa,-wb,-wc});
        if (!(off<=slack)) { miss = off; return false; }
        miss = std::max(miss,off);
        const double w = 1./(std::max(0.,wa)+std::max(0.,wb)+std::max(0.,wc));
        const double inv = 1./length(normal);
        hit = {anchor + along*(std::max(0.,wb)*w) + across*(std::max(0.,wc)*w),
               normal*inv, det*inv, a,b,c, std::max(0.,wa)*w, std::max(0.,wb)*w, std::max(0.,wc)*w};
        return true;
    }

    Vec3d direction(double x, double y) const {
        return normalized(n+u*std::tan(u0+x*pitchRad)+v*std::tan(v0+y*pitchRad));
    }

    // Fitting one tiny facet can leave the outer plants hanging in the air.
    // On fine meshes measure a 1 m ring on the actual patch. Use its first
    // angular harmonic for a common tangent and the lowest residual for a
    // bounded sink on convex ground. Both draw modes use the fitted group.
    double conform(double x, double y, double tilesPerMetre, Contact& draw) const {
        const auto& grid = quadrants[int(x>=pageSide*.5)+2*int(y>=pageSide*.5)];
        const double d = grid.step*tilesPerMetre;
        if (d<1.) return .01; // the ring would not span a full terrain cell
        const auto& patch = *grid.patch;
        const int edge = patch.resolution;
        const size_t stride = size_t(edge)+1;
        const auto sample = [&](double s, double t) {
            s = std::clamp(s,0.,double(edge));
            t = std::clamp(t,0.,double(edge));
            const int i = std::min(int(s),edge-1), j = std::min(int(t),edge-1);
            const auto* a = patch.vertices.data()+size_t(i)+size_t(j)*stride;
            const double dx = s-i, dy = t-j;
            const auto middle = toDouble(a[dx>=dy ? 1 : stride].offset);
            return toDouble(a->offset)*(1.-std::max(dx,dy))+
                   toDouble(a[stride+1].offset)*std::min(dx,dy)+middle*std::abs(dx-dy);
        };
        const double cx = grid.x0+x*grid.step, cy = grid.y0+y*grid.step;
        constexpr double diagonal = .7071067811865475;
        const double k = d*diagonal;
        const auto l = sample(cx-d,cy), r = sample(cx+d,cy);
        const auto b = sample(cx,cy-d), t = sample(cx,cy+d);
        const auto bl = sample(cx-k,cy-k), br = sample(cx+k,cy-k);
        const auto tl = sample(cx-k,cy+k), tr = sample(cx+k,cy+k);
        const auto du = r-l+(tr+br-tl-bl)*diagonal;
        const auto dv = t-b+(tl+tr-bl-br)*diagonal;
        const auto fit = normalized(cross(du,dv));
        if (!(dot(fit,draw.normal)>=.95)) return .01;
        const double floor = std::min({dot(l,fit),dot(r,fit),dot(b,fit),dot(t,fit),
                                       dot(bl,fit),dot(br,fit),dot(tl,fit),dot(tr,fit)});
        draw.normal = fit;
        return .01+std::clamp(dot(draw.point-patch.origin,fit)-floor,0.,.03);
    }
};

// One small staging record per active tile. Count the emitted groups before
// reserving memory so a sparse page never needs space for a dense meadow.
struct TilePlan {
    std::array<uint64_t,3> choice;
    std::array<float,4> soil;
    float width, height;
    uint8_t tile, level[3], copy[3];
};

bool placeGroups(const TerrainModel& terrain, const PageGrid& grid, Page& out, bool shelter) {
    std::array<TilePlan,pageSide*pageSide> plans;
    size_t active = 0, count = 0;
    const double radius = terrain.radiusM();
    const auto seed = terrain.params().seed;
    // Give each face a disjoint integer range, retaining shear continuity
    // across every page edge within the face.
    // In a wood the grass goes by the trees that stand there. By the mean cover alone it was kept out of every gap, and the bare floor showed.
    const bool glades = shelter && terrain.nature() && terrain.nature()->gladeGrass > 0. && terrain.params().terrainKind == EPlanetTerrainKind::Earthlike;
    const double thick = terrain.nature() ? saturate(terrain.nature()->thickTurf) : 0.;
    const double fill = terrain.nature() ? saturate(terrain.nature()->thickTurf-1.) : 0.;
    const bool mosaic = terrain.nature() && terrain.nature()->tallMeadow > 0. && terrain.params().terrainKind == EPlanetTerrainKind::Earthlike;
    std::unique_ptr<FloorRoof> roof;
    const int baseX = int(out.node.x)*pageSide + int(out.node.face)*tilesPerFace;
    const int baseY = int(out.node.y)*pageSide;
    for (int y=0; y<pageSide; ++y) {
        const double tv = std::tan(grid.v0+(y+.5)*pitchRad);
        for (int x=0; x<pageSide; ++x) {
            const double tu = std::tan(grid.u0+(x+.5)*pitchRad);
            const double inv = 1./std::sqrt(1.+tu*tu+tv*tv);
            const Vec3d dir = (grid.n+grid.u*tu+grid.v*tv)*inv;
            Contact site;
            if (!grid.contact(x+.5,y+.5,dir,site)) return false;
            const double density = site.sample(&PageVertex::density);
            if (density==0. || site.slopeCos<.25) continue;
            const double pasture = site.sample(&PageVertex::pasture);
            const double wooded = site.sample(&PageVertex::forest);
            double trees = wooded;
            if (glades && trees>.12) {
                if (!roof) roof = std::make_unique<FloorRoof>(terrain,out.node);
                trees = coverOnGrass(trees,roof->under(dir));
            }
            const double flow = site.sample(&PageVertex::flow);
            if (!(density>0.) || !std::isfinite(pasture+trees+flow)) return false;

            const Vec3d surface = dir*radius;
            auto growth = groundGrowthAt(surface,seed,trees,flow);
            if (shelter) shelterForestFloor(growth,surface,seed,trees);
            if (fill>0.) {
                // The lean patches of open turf keep their lower grass but not the bare soil: half the short tufts are missing there otherwise. (The glades of a wood stay as they are.)
                const double open = fill*(1.-smoothstep(.10,.45,wooded));
                growth.grassChance = lerpd(growth.grassChance,std::max(growth.grassChance,.94),open);
                growth.grassSpread = lerpd(growth.grassSpread,std::max(growth.grassSpread,1.02),open);
            }

            // Horizontal area per equal-angle tile. meadowSiteAt already
            // includes the inverse face Jacobian and radial correction.
            // No extra slope or blade-width factor belongs in the count.
            const double r = length(site.point);
            const double arc = pitchRad*r;
            const double area = arc*arc*(1.+tu*tu)*(1.+tv*tv)*inv*inv*inv;
            double tall = saturate(pasture), seam = 0.;
            if (fill>0. && mosaic && tall>0. && tall<1.) {
                // Tall stands do not end along a line, as if mown: tongues and single tussocks reach 1 to 3 m into the short turf, and are lower there. A tile is 2.4 m wide, so each carries both, in shares of its own.
                const double tongue = 1.4*gradientNoise3(surface*(1./4.1),seed+7036u)+.36*(2.*hashToUnit(mix64(key(baseX+x,baseY+y,seed)^0x5EA3ull))-1.);
                tall = saturate(tall+fill*tongue*std::min(1.,5.*tall*(1.-tall)));
                seam = fill*4.*tall*(1.-tall);
            }
            const double target = density*saturate(growth.grassChance)*area*nominalSitesM2*(1.+thick*lerpd(.85,.35,tall)); // (short tufts need more of them to close)
            // Guard corrupt input before entering stochastic rounding. Reject
            // the entire page if a copy index could overflow.
            if (!(target>=0. && target<=256.*roots[8])) return false;
            if (target==0.) continue;
            out.requested += target;

            const int gx = baseX+x, gy = baseY+y;
            const uint64_t hash = key(gx,gy,seed);
            const double share[3] = {1.-tall,.5*tall,.5*tall};
            auto& plan = plans[active];
            const size_t before = count;
            for (int type=0; type<3; ++type) {
                plan.level[type] = 0;
                if (share[type]<=0.) continue;
                plan.choice[type] = mix64(hash^((type+1)*0x9E3779B97F4A7C15ull));
                groups(target*share[type],plan.choice[type],[&](int level, int copy) {
                    // groups() emits full D8 copies followed by one remainder.
                    plan.level[type] = uint8_t(level);
                    plan.copy[type] = uint8_t(copy);
                    ++count;
                    out.rootCount += uint32_t(roots[level]);
                });
            }
            if (count==before) continue;
            const double age = .52*hashToUnit(mix64(hash^0xDABE69AF41ull))+.48*growth.senescence;
            const double moist = terrain.climateAt(dir,r-radius).moisture;
            double dry = 1.-smoothstep(.2,.6,moist), old = age;
            if (mosaic) {
                // Between the straw some stands are still fresh, more of them where water gathers.
                const double green = smoothstep(.20,.34,moist)*smoothstep(-.12,.10,gradientNoise3(surface*(1./21.),seed+7033u)+.45*gradientNoise3(surface*(1./7.),seed+7034u)
                    +.45*smoothstep(.12,.5,flow)-.05);
                dry *= 1.-.80*green; old *= 1.-.55*green;
            }
            if (const double fresh = saturate(site.sample(&PageVertex::fresh)); fresh > 0.) { dry = lerpd(dry, -1., fresh); old *= 1.-.6*fresh; } // (below zero: green, see far_sward.py)
            plan.soil = {float(dry),float(growth.shade),float(growth.phase),float(old)};
            plan.width = float(growth.grassSpread*std::sqrt(std::min(1.18,1./site.slopeCos))*(1.+thick*lerpd(.50,.20,tall)));
            plan.height = float(growth.grassHeight*(1.-.30*seam));
            plan.tile = uint8_t(y*pageSide+x);
            ++active;
        }
    }
    const auto capacity = out.groups.capacity();
    if (count>capacity) out.groups.reserve(std::max(count,capacity*2));
    const double tilesPerMetre = 1./(pitchRad*radius);
    for (size_t i=0; i<active; ++i) {
        const auto& plan = plans[i];
        const int x = plan.tile%pageSide, y = plan.tile/pageSide;
        for (int type=0; type<3; ++type) {
            if (!plan.level[type]) continue;
            for (int copy=0; copy<=plan.copy[type]; ++copy) {
                const int level = copy==plan.copy[type] ? plan.level[type] : 8;
                const auto shift = offsets::plan(baseX+x,baseY+y,type,copy,plan.choice[type]);
                double px = x+.5+shift.offset.x, py = y+.5+shift.offset.y;
                Contact draw;
                if (!grid.contact(px,py,grid.direction(px,py),draw)) return false;
                if (draw.slopeCos<.25) {
                    px = x+.5;
                    py = y+.5;
                    if (!grid.contact(px,py,grid.direction(px,py),draw)) return false;
                }
                const double sink = grid.conform(px,py,tilesPerMetre,draw);
                const auto local = draw.point-out.origin-draw.normal*sink;
                out.groups.push_back({toFloat(local),toFloat(draw.normal),float(shift.spin),
                    plan.width,plan.height,plan.soil,plan.tile,uint8_t(type),uint8_t(level),uint8_t(copy)});
            }
        }
    }
    return true;
}

} // namespace

bool buildPage(const TerrainModel& terrain, NodeId page, const PageSource& source,
               Page& out, bool shelter) {
    PageGrid grid;
    const auto clear = [&]() {
        out.groups.clear();
        out.node = {};
        out.origin = out.east = {};
        out.rootCount = 0;
        out.requested = 0.;
    };
    clear();
    out.miss = 0.;
    if (!grid.init(page,source)) { out.why = "its patches do not fit it"; return false; }
    const auto centre = nodeCenterDirection(page);
    out.node = page;
    out.origin = centre*terrain.radiusM();
    out.east = normalized(cross({0.,0.,1.},centre));
    const bool laid = placeGroups(terrain,grid,out,shelter);
    out.miss = grid.miss;
    if (laid) { out.why = ""; return true; }
    out.why = grid.miss>1.e-2 ? "a plant finds no ground" : "a count or a share is out of range";
    clear();
    return false;
}

std::span<const PageRoot> rootRecipe(int type, int level) {
    if (type<0 || type>=3 || level<1 || level>8) return {};
    return {recipes[type].data()+starts[level-1], size_t(roots[level])};
}

void layGround(const TerrainModel& terrain, PagePatch& patch) {
    if (!patch.later || patch.later->laid.load(std::memory_order_acquire)) return;
    PageGround& raw = *patch.later;
    std::call_once(raw.once, [&] {
        const size_t many = patch.vertices.size();
        if (raw.masks.size() != many || raw.heights.size() != many || raw.waters.size() != many || raw.slopes.size() != many) return;
        for (size_t v = 0; v < many; ++v) {
            PageVertex& to = patch.vertices[v];
            const Vec3d dir = normalized(patch.origin + toDouble(to.offset));
            TerrainSample at;
            at.heightM = double(raw.heights[v]);
            at.waterHeightM = double(raw.waters[v]);
            raw.masks[v].applyToGround(at);
            const MeadowSite site = meadowSiteAt(terrain, raw.biomes.get(), dir, at, raw.slopes[v], raw.fineM);
            to.density = float(site.density);
            to.pasture = float(site.pasture);
            to.fresh = float(site.fresh);
            to.flow = float(at.flowMask);
            to.forest = float(forestShareAt(terrain, dir, at, raw.slopes[v], raw.fineM));
        }
        raw.masks = {}; raw.heights = {}; raw.waters = {}; raw.slopes = {};
        raw.laid.store(true, std::memory_order_release);
    });
}

} // namespace planet::grass
