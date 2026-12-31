// The land round every settlement as it was when they were built, on a world that has since grown.
// Part of PlanetTerrain.cpp. All relief is noise in metres, so at a new radius each direction shows another
// piece of it: without charts every town would stand on strange ground. A chart lays the older globe round the
// middle of a group of places, metre for metre, and lets it pass into the new country farther out.

namespace {

struct ChartRow { EPlanetTerrainKind kind; uint32_t seed; double x, y, z, reachM; };
// Drawn up by Tools/planet_lab/charts.py from the places the game logs ([planet-site]). reachM: how far from
// the middle anything of the group is built.
constexpr ChartRow kCharts[] = {
#include "PlanetChartTable.inl"
};
// Everything built on Arden and how far it reaches (the [planet-site] lines of the game's log): hills keep off it.
struct PlaceRow { double x, y, z, reachM; };
constexpr PlaceRow kArdenPlaces[] = {
    {0.878007101789, 0.071852479180, -0.473223784741, 241.0}, // arden_town_valehaven
    {0.859462549378, 0.051983443007, -0.508548766462, 5225.0}, // meridian_next_v2
    {0.094030490857, -0.887948588689, -0.450228353876, 65.0},
    {-0.516215955356, 0.727052167360, -0.452676742690, 65.0},
    {-0.230715225212, 0.832699453709, 0.503370742742, 60.0},
    {0.464746995751, -0.840810595577, 0.277574804883, 65.0},
    {0.961794640600, -0.189739417298, -0.197357601416, 65.0},
    {0.797043998202, 0.598622761172, -0.079822645516, 60.0},
    {0.295903234353, -0.954202641912, 0.044029468179, 65.0},
    {0.566677133782, -0.770724225338, 0.291309448056, 65.0},
    {-0.562950096928, 0.702463456818, 0.435467886537, 67.0},
    {-0.774461219412, -0.548591288100, -0.315051453334, 65.0},
    {0.256099572212, -0.708918294228, -0.657151322925, 65.0},
    {-0.941363589044, 0.335778647569, -0.032974127120, 67.0},
    {0.581937067457, -0.766206670268, 0.272537314797, 67.0},
    {-0.198855963247, 0.709546675913, 0.676017618544, 65.0},
    {0.883506179669, 0.037737030753, -0.466896934019, 187.0},
    {-0.672309674899, -0.452883261673, -0.585573609663, 178.0},
    {0.881534336798, 0.470677658718, 0.036874850909, 194.0},
    {-0.972875602380, -0.098647794549, 0.209240710485, 187.0},
    {0.074506032090, 0.997081435228, -0.016657211808, 184.0},
    {0.336456864632, 0.890629648156, 0.305901304455, 174.0},
    {-0.732030970474, -0.495903745219, -0.467129675513, 194.0},
    {0.581134425892, -0.693168368611, 0.426380571555, 196.0},
    {0.812578152781, 0.547798240097, -0.199082479815, 182.0},
    {0.151127389431, 0.984945842840, 0.083917810004, 194.0},
    {0.011747572853, 0.979896005773, -0.199162778659, 264.0},
    {-0.133342040217, 0.974907310051, -0.178257221787, 254.0},
    {-0.245330838084, 0.886235718329, 0.392936421630, 260.0},
    {0.088328142234, -0.977360793518, -0.192260288626, 178.0},
    {0.999414646206, -0.034130472685, -0.002340039048, 174.0},
    {0.625000452955, -0.769849971654, -0.129249583945, 178.0},
    {0.923381006774, 0.326103503448, -0.202543875166, 421.0},
    {-0.947521185822, 0.317110341621, -0.040554083099, 414.0},
    {0.258739889206, 0.841446864168, -0.474363620565, 442.0},
    {0.665176690066, -0.675578202928, -0.318015821495, 501.0},
    {0.552207396089, -0.815969295985, -0.171058760997, 485.0},
    {-0.020660854629, -0.927778163939, -0.372559804064, 476.0},
    {0.493524611365, 0.657347314695, 0.569497994589, 464.0},
    {0.039481250066, -0.857164605355, -0.513527088108, 485.0},
    {-0.867783585919, -0.070573372417, -0.491905526616, 450.0},
    {0.858618948894, 0.418913334424, -0.295440550436, 491.0},
    {-0.199428841841, 0.719419245013, 0.665330058653, 437.0},
    {-0.561238134339, 0.611271033686, 0.557995949752, 460.0},
    {0.652077123700, 0.737473462849, 0.175864482886, 618.0},
    {0.514760947222, -0.658036197950, -0.549553936755, 601.0},
    {-0.008592652714, 0.885029097550, -0.465456402695, 585.0},
    {-0.002874189881, 0.879343545044, -0.476179240225, 585.0},
    {-0.922898836004, 0.280588663252, 0.263681134245, 898.0},
    {0.962743048886, 0.244353267139, -0.115833081025, 855.0},
    {-0.638646748421, -0.421718230979, -0.643649022676, 972.0},
    {0.810345558537, -0.541774612050, -0.223204716566, 1025.0},
    {-0.839138444190, -0.301979452034, 0.452388198378, 272.0},
};
constexpr double kChartClearM = 4000.0, kChartEaseM = 18000.0; // untouched beyond the built ground, then passing over

struct BuiltWorld { EPlanetTerrainKind kind; uint32_t seed; double radiusM, nowM; };
constexpr BuiltWorld kBuiltWorlds[] = {
    {EPlanetTerrainKind::Earthlike, 42u, 640000.0, kArdenRadiusM}, {EPlanetTerrainKind::Desert, 73u, 380000.0 - kDesertDropM, kKharisGroundM},
    {EPlanetTerrainKind::Ocean, 89u, 510000.0, kPelagosRadiusM},   {EPlanetTerrainKind::Alpine, 79u, 210000.0, kVesperRadiusM},
    {EPlanetTerrainKind::Volcanic, 53u, 260000.0 - kVolcanicDropM, kCinderGroundM},
};

// Which of many round pieces of ground could matter in each part of the globe.
struct Neighbours {
    static constexpr int kSpan = 24;
    std::vector<std::vector<uint16_t>> near = std::vector<std::vector<uint16_t>>(static_cast<size_t>(6 * kSpan * kSpan)); // (a world with no such piece asks too)
    static size_t part(const Vec3d& dir) {
        const FaceUv uv = directionToFaceUv(dir);
        const auto step = [](double v) { return std::clamp(static_cast<int>((v + 1.0) * 0.5 * kSpan), 0, kSpan - 1); };
        return static_cast<size_t>((uv.face * kSpan + step(uv.v)) * kSpan + step(uv.u));
    }
    void add(const Vec3d& dir, double farAngle, size_t index) {
        for (size_t p = 0; p < near.size(); ++p) {
            const int at = static_cast<int>(p), k = kSpan;
            const Vec3d mid = faceUvToDirection(at / (k * k), -1.0 + 2.0 * (at % k + 0.5) / k, -1.0 + 2.0 * (at / k % k + 0.5) / k);
            // (No corner of a part is farther from its middle than this.)
            if (length(mid - dir) < farAngle + 1.6 * kPi / (4.0 * k)) { near[p].push_back(static_cast<uint16_t>(index)); }
        }
    }
    const std::vector<uint16_t>& at(const Vec3d& dir) const { return near[part(dir)]; }
};

// The point as far from the middle, the same way, on a globe of another size.
Vec3d carry(const Vec3d& middle, const Vec3d& dir, double scale) {
    const Vec3d side = dir - middle * dot(dir, middle);
    const double sine = length(side);
    if (sine < 1.0e-14) { return middle; }
    const double angle = std::atan2(sine, dot(dir, middle)) * scale;
    return normalized(middle * std::cos(angle) + side * (std::sin(angle) / sine));
}

} // namespace

struct TerrainModel::Charts {
    using Chart = ChartArea;
    std::shared_ptr<const TerrainModel> land; // the older globe
    std::vector<Chart> list;
    Neighbours near;
};

double builtRadiusM(const TerrainParams& p) {
    for (const BuiltWorld& w : kBuiltWorlds) {
        if (w.kind == p.terrainKind && w.seed == p.seed && std::fabs(w.nowM - p.radiusM) < 1.0) { return w.radiusM; }
    }
    return p.radiusM;
}

namespace {
TerrainParams makeWorld(EPlanetTerrainKind kind, double radiusM, uint32_t seed) {
    switch (kind) {
        case EPlanetTerrainKind::Moon: return makeMoonParams(radiusM, seed);
        case EPlanetTerrainKind::Volcanic: return makeCinderParams(radiusM, seed);
        case EPlanetTerrainKind::IceMoon: return makeIceMoonParams(radiusM, seed);
        case EPlanetTerrainKind::Desert: return makeDesertParams(radiusM, seed);
        case EPlanetTerrainKind::Alpine: return makeAlpineParams(radiusM, seed);
        case EPlanetTerrainKind::Ocean: return makeOceanParams(radiusM, seed);
        case EPlanetTerrainKind::Toxic: return makeToxicParams(radiusM, seed);
        default: return makeEarthlikeParams(radiusM, seed);
    }
}
} // namespace

TerrainParams asBuilt(const TerrainParams& now) {
    const double r = builtRadiusM(now);
    if (r == now.radiusM) { return now; }
    TerrainParams p = makeWorld(now.terrainKind, r, now.seed);
    // Many lengths follow the radius. Whatever was set by hand since stays as it was set.
    const TerrainParams usual = makeWorld(now.terrainKind, now.radiusM, now.seed);
    using P = TerrainParams;
    for (double P::*const v : {&P::continentWavelengthM, &P::seaBias, &P::landScaleM, &P::oceanScaleM, &P::mountainMaskWavelengthM, &P::mountainWavelengthM,
            &P::mountainAmplitudeM, &P::gullyWavelengthM, &P::gullyDepth, &P::gullyCrowding, &P::gullyGentleSlope, &P::gullyGain, &P::hillWavelengthM,
            &P::hillAmplitudeMinM, &P::hillAmplitudeMaxM, &P::roughnessWavelengthM, &P::moundWavelengthM, &P::moundAmplitudeM, &P::detailWavelengthM,
            &P::detailAmplitudeM, &P::microWavelengthM, &P::microAmplitudeM, &P::duneAmplitudeM, &P::duneWavelengthM, &P::mesaStrength, &P::mesaStepM,
            &P::canyonDepthM, &P::canyonWavelengthM, &P::fractureAmplitudeM, &P::fractureWavelengthM, &P::calderaDepthM, &P::calderaWavelengthM,
            &P::spireAmplitudeM, &P::spireWavelengthM, &P::mesoRidgeWavelengthM, &P::mesoRidgeAmplitudeM, &P::escarpmentStrength, &P::escarpmentStepM,
            &P::coastalCliffStrength, &P::rilleDepthM, &P::rilleWavelengthM, &P::riverCellM, &P::equatorTempC, &P::poleTempC, &P::lapseRateCPerKm,
            &P::moistureBias, &P::craterDensity, &P::craterLargestM, &P::baseLiftM}) {
        if (now.*v != usual.*v) { p.*v = now.*v; }
    }
    p.gullyOctaves = now.gullyOctaves;
    p.craterSizes = now.craterSizes;
    p.living = now.living;
    p.rivers = now.rivers;
    p.stampBank = now.stampBank;
    p.stampParams = now.stampParams;
    p.enableLidarStamps = now.enableLidarStamps;
    p.regionalRelief = now.regionalRelief;
    return p;
}

void TerrainModel::drawCharts(SurveyBatches survey) {
    const double was = builtRadiusM(Params);
    if (std::fabs(was - Params.radiusM) < 1.0) { return; }
    auto charts = std::make_shared<Charts>();
    for (const ChartRow& row : kCharts) {
        if (row.kind != Params.terrainKind || row.seed != Params.seed) { continue; }
        const double nearM = row.reachM + kChartClearM, farM = nearM + kChartEaseM;
        charts->near.add(normalized(Vec3d(row.x, row.y, row.z)), farM * 1.02 / Params.radiusM, charts->list.size());
        charts->list.push_back({normalized(Vec3d(row.x, row.y, row.z)), nearM, farM});
    }
    if (charts->list.empty()) { return; }
    charts->land = std::make_shared<const TerrainModel>(asBuilt(Params), survey);
    MinHeightM = std::min(MinHeightM, charts->land->minHeightM());
    MaxHeightM = std::max(MaxHeightM, charts->land->maxHeightM());
    Built = std::move(charts);
}

double TerrainModel::chartAt(const Vec3d& unitDir, Vec3d& then) const {
    if (!Built) { return 0.0; }
    for (const uint16_t k : Built->near.at(unitDir)) {
        const Charts::Chart& c = Built->list[k];
        const double apart = length(unitDir - c.dir);
        const double s = 2.0 * std::asin(std::min(1.0, 0.5 * apart)) * Params.radiusM;
        if (s >= c.farM * 1.01) { continue; }
        then = carry(c.dir, unitDir, Params.radiusM / Built->land->radiusM());
        // Where the baked country lies, it does the passing over, and wants the older land whole.
        return Nature ? 1.0 : 1.0 - smoothstep(c.nearM, c.farM, s);
    }
    return 0.0;
}

Vec3d TerrainModel::carried(const Vec3d& builtDir) const {
    if (!Built) { return builtDir; }
    const double was = Built->land->radiusM();
    for (const Charts::Chart& c : Built->list) {
        if (2.0 * std::asin(std::min(1.0, 0.5 * length(builtDir - c.dir))) * was < c.farM) { return carry(c.dir, builtDir, was / Params.radiusM); }
    }
    return builtDir;
}

std::vector<TerrainModel::ChartArea> TerrainModel::chartAreas() const { return Built ? Built->list : std::vector<ChartArea>(); }

double TerrainModel::chartNoise(const Vec3d& unitDir, const Vec3d& then, double share, double wavelengthM, uint32_t seed) const {
    const double here = share < 1.0 ? gradientNoise3(unitDir * (Params.radiusM / wavelengthM), seed) : 0.0;
    return share > 0.0 ? lerpd(here, gradientNoise3(then * (Built->land->radiusM() / wavelengthM), seed), share) : here;
}
