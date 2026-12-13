#include "Determinism.h"
#include "GSGameplay.h"
#include "NetSimPass.h"

#include "CmdArgs.h"
#include "GameValues.h"
#include "path.h"
#include "Platform.h"
#include "SimulationState.h"
#include "RandomNumberGenerator.h"
#include "rollback/StateChecksum.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <format>
#include <fstream>
#include <map>
#include <sstream>
#include <tuple>

namespace determinism {
namespace {

struct Case {
    const char* map;    // the map list's short name
    int mode;           // GameModeType
    const char* name;   // for the report
};

// Maps with moving platforms and circling hazards; the modes whose objects move by sin, cos and
// atan2 (flags, race goals, scattered coins and cards, stars), and the plain ones
const Case SUITE[] = {
    {"0smw", 0, "Classic"},
    {"Airshipz", 14, "Owned"},
    {"Elevating Explosives", 7, "Capture the Flag"},
    {"Crevice Canyon", 13, "Race"},
    {"Fire Fortress", 17, "Greed"},
    {"Clocks on Fire", 19, "Card Collection"},
    {"cliff", 1, "Frag"},
    {"Airshipz", 10, "Star"},
    {"Elevating Explosives", 16, "Survival"},
    {"0smw", 8, "Chicken"},
};
constexpr int SUITE_SIZE = static_cast<int>(sizeof(SUITE) / sizeof(SUITE[0]));

// The wide suite (--at-determinism-matches N, more than the 10 above): after those, matches on these
// maps (the busiest of tests/xbox/heavy_maps.txt, and more) in every mode (not the Map Maker), in turn
const char* const WIDE_MAPS[] = {
    "Volcanic Rain", "Plant Infestion", "Shy Guy Factory 2", "Petey summit", "Moby Dick", "Foltermethoden", "Clean Air",
    "Bullet Bill Air", "Shy Guy Factory", "MileHigh Madness", "Switch 'n' Squish", "Lake Blues", "The Mausoleum",
    "Plant Fortress", "Lunar", "Fluffy Falling", "Pirhana Playground", "Black Hole", "Castle Armada", "Secret Pirate Cove",
    "Azul Montana", "Ghost valley", "Pipes at sea", "Occupation", "Lorry loops", "Fire Fortress", "Cross Fire",
    "Sandy Shelter", "Death Valley", "Angry angels", "Shipwreck", "Deep Water Mace", "Blue Twilight", "Flying Fortress",
    "Mushroom valley", "Elevating Explosives", "Reznor pit", "Log Balancing", "Snow Top", "Destroyed Planet",
    "Tower of the Sun", "Fire Temple", "Triclyde Summit", "Der Ewige Garten", "Bowsers Castle 2", "Icy Fire Castle",
    "Burn Yourself", "Ice Shelf", "Crevice Canyon", "Airshipz", "Clocks on Fire", "0smw",
};
constexpr int WIDE_MAP_COUNT = static_cast<int>(sizeof(WIDE_MAPS) / sizeof(WIDE_MAPS[0]));
const char* const MODE_NAMES[] = {"Classic", "Frag", "Time Limit", "Jail", "Coins", "Stomp", "Eggs", "Capture the Flag",
    "Chicken", "Tag", "Star", "Domination", "King of the Hill", "Race", "Owned", "Frenzy", "Survival", "Greed", "Health",
    "Card Collection", "Chase", "Shy Guy Tag"};
constexpr int WIDE_MODES = static_cast<int>(sizeof(MODE_NAMES) / sizeof(MODE_NAMES[0]));
int g_suiteSize = SUITE_SIZE;    // the matches a pass
constexpr int FRAMES = 1200;
constexpr int EVERY = 60;           // the state checksum
constexpr int FIELDS_EVERY = 10;    // the state's values one by one: what differs first, and where
constexpr int EVERY_TICK_UNTIL = 400;    //(the first match's first ticks every tick: its first difference to the tick)

// (suite match, frame) -> checksum
using Sums = std::map<std::pair<int, int>, uint64_t>;
// The state's values (rollback::stateFields) of a sample, small: the names once for all (they're the
// same every tick) and a value's lower 32 bits (all of a float; enough of a hash). The Xbox has 64 MB:
// two runs' samples and the reference's, kept as whole names, took more than it could spare.
struct Names {
    std::vector<std::string> names;
    std::vector<bool> isFloat;
    std::map<std::string, uint16_t> index;

    uint16_t id(const std::string& name, bool isFloatValue)
    {
        auto it = index.find(name);
        if (it != index.end())
            return it->second;
        const uint16_t id = static_cast<uint16_t>(names.size());
        names.push_back(name);
        isFloat.push_back(isFloatValue);
        index.emplace(name, id);
        return id;
    }
};
Names g_names;

struct Sample {
    std::vector<uint16_t> ids;
    std::vector<uint32_t> values;
};
// (suite match, frame) -> the state's values
using Fields = std::map<std::pair<int, int>, Sample>;

struct State {
    bool active = false;
    bool finished = false;
    bool passed = false;
    int passes = 1;
    std::vector<Sums> runs;      // one per pass
    bool network = false;        // the second pass is the network pass (NetSimPass.h)
    std::vector<std::vector<InputFrame>> inputs;    // the first pass's, a match each, for it
    Fields fields;               // the first pass's
    std::vector<std::string> laterDifference;    // a later pass's first values different from the first's
    int reportedMatch = -1;      // the last match whose difference went to the test's log (one line a match)
    std::vector<std::string> report;
    std::map<std::pair<unsigned, unsigned>, long> fpuSeen;    // (x87 control word, MXCSR) -> ticks
    std::map<std::string, long> fpuChanged;    // a tick's points where the modes weren't the simulation's -> times
    std::string fpuFirstChange;
    std::string floatTest;    // the CPU's float math checked by itself (floatSelfTest)
};
State g;

Case caseOf(int index)
{
    const int k = ((index % g_suiteSize) + g_suiteSize) % g_suiteSize;
    if (k < SUITE_SIZE)
        return SUITE[k];
    //(the wide suite's: the maps one after another, the modes 5 apart, so each map gets several)
    const int w = k - SUITE_SIZE;
    const int mode = (w * 5) % WIDE_MODES;
    return {WIDE_MAPS[w % WIDE_MAP_COUNT], mode, MODE_NAMES[mode]};
}

std::string describe(int suiteIndex, int frame)
{
    const Case c = caseOf(suiteIndex);
    char line[160];
    snprintf(line, sizeof(line), "match %d (%s, %s) at tick %d", suiteIndex + 1, c.map, c.name, frame);
    return line;
}

// The first checksum of `run` that `expected` has otherwise (in match and tick order); "" if none.
// `compared`: how many were compared.
std::string firstDifference(const Sums& expected, const Sums& run, int& compared)
{
    compared = 0;
    for (const auto& [key, sum] : run) {
        auto it = expected.find(key);
        if (it == expected.end())
            continue;
        compared++;
        if (it->second != sum)
            return describe(key.first, key.second);
    }
    return {};
}

void say(const std::string& line);

// Every match of `run` with a checksum `expected` has otherwise: the match and its first such tick;
// `compared`: the matches compared
std::vector<std::pair<int, int>> differentMatches(const Sums& expected, const Sums& run, int& compared)
{
    std::vector<std::pair<int, int>> found;
    std::map<int, bool> seen;
    for (const auto& [key, sum] : run) {
        auto it = expected.find(key);
        if (it == expected.end())
            continue;
        seen[key.first] = true;
        if (it->second != sum && (found.empty() || found.back().first != key.first))
            found.push_back(key);
    }
    compared = static_cast<int>(seen.size());
    return found;
}

// The matches that differ, a few to a line: "match 4 (Crevice Canyon, Race) from tick 180"
void sayMatches(const std::vector<std::pair<int, int>>& found)
{
    std::string line;
    int listed = 0;
    for (const auto& [match, tick] : found) {
        if (listed == 24) {
            line += ", and " + std::to_string(found.size() - 24) + " more";
            break;
        }
        const Case c = caseOf(match);
        const std::string part = std::to_string(match + 1) + " " + c.map + "/" + c.name + " @" + std::to_string(tick);
        if (!line.empty() && line.size() + part.size() > 90) {
            say(line + ",");
            line.clear();
        }
        line += (line.empty() ? "" : ", ") + part;
        listed++;
    }
    if (!line.empty())
        say(line);
}

std::string valueText(uint16_t id, uint32_t value)
{
    char text[40];
    if (g_names.isFloat[id]) {
        float v = 0;
        std::memcpy(&v, &value, sizeof(v));
        snprintf(text, sizeof(text), "%.9g", static_cast<double>(v));
    } else if (value > 0xffff) {
        snprintf(text, sizeof(text), "#%04x", static_cast<unsigned>(value & 0xffff));    //(a hash: its end)
    } else {
        snprintf(text, sizeof(text), "%u", static_cast<unsigned>(value));
    }
    return text;
}

// The first sample of `run` whose values aren't `expected`'s (in match and tick order): where, then up
// to 3 of the values that differ, a line each; none if every sample is the same
std::vector<std::string> firstFieldDifference(const Fields& expected, const Fields& run, const char* other)
{
    for (const auto& [key, sample] : run) {
        auto it = expected.find(key);
        if (it == expected.end())
            continue;
        std::map<uint16_t, uint32_t> theirs;
        for (size_t k = 0; k < it->second.ids.size(); k++)
            theirs[it->second.ids[k]] = it->second.values[k];
        std::vector<std::string> lines;
        std::string others;
        int more = 0;
        for (size_t k = 0; k < sample.ids.size(); k++) {
            const uint16_t id = sample.ids[k];
            const uint32_t value = sample.values[k];
            auto t = theirs.find(id);
            if (t != theirs.end() && t->second == value)
                continue;
            const std::string& name = g_names.names[id];
            if (lines.size() == 3) {
                //(the rest by name: which parts of the state differ already)
                if (others.size() < 60)
                    others += (others.empty() ? "" : ", ") + name;
                more++;
                continue;
            }
            lines.push_back(name + ": " + valueText(id, value) + ", " + other + " " +
                            (t == theirs.end() ? std::string("(none)") : valueText(id, t->second)));
        }
        if (more > 0)
            lines.push_back("and " + std::to_string(more) + " more: " + others);
        //(a value only the other has: a different list, e.g. a player fewer)
        if (lines.empty() && theirs.size() != sample.ids.size())
            lines.push_back("a different set of values (" + std::to_string(sample.ids.size()) + ", " + other + " " +
                            std::to_string(theirs.size()) + ")");
        if (!lines.empty()) {
            lines.insert(lines.begin(), "values first different at tick " + std::to_string(key.second) + " of match " + std::to_string(key.first + 1) + ":");
            return lines;
        }
    }
    return {};
}

bool readReference(const std::string& path, Sums& sums, Fields& fields)
{
    std::ifstream in(path);
    if (!in)
        return false;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.empty() || line[0] == '#')
            continue;
        //(a value: F, match, tick, float (0/1), value (hex), name; tab separated)
        if (line[0] == 'F') {
            std::vector<std::string> parts;
            std::stringstream split(line);
            std::string part;
            while (std::getline(split, part, '\t'))
                parts.push_back(part);
            if (parts.size() == 6) {
                Sample& sample = fields[{std::stoi(parts[1]), std::stoi(parts[2])}];
                sample.ids.push_back(g_names.id(parts[5], parts[3] == "1"));
                sample.values.push_back(static_cast<uint32_t>(std::stoull(parts[4], nullptr, 16)));
            }
            continue;
        }
        std::istringstream words(line);
        int match = 0, frame = 0;
        std::string hex;
        if (words >> match >> frame >> hex)
            sums[{match, frame}] = std::stoull(hex, nullptr, 16);
    }
    return true;
}

void writeSums(const std::string& path, const Sums& sums, const Fields& fields)
{
    std::ofstream out(path, std::ios::binary);
    if (!out) {
        printf("determinism: can't write %s\n", path.c_str());
        return;
    }
    out << "# The determinism test's checksums (--at-determinism): match, tick, state checksum, map, mode;\n"
           "# then the state's values (F, match, tick, float, value, name)\n";
    for (const auto& [key, sum] : sums) {
        char hex[20];
        snprintf(hex, sizeof(hex), "%016" PRIx64, sum);
        out << key.first << ' ' << key.second << ' ' << hex << ' ' << caseOf(key.first).map << " / " << caseOf(key.first).name << '\n';
    }
    for (const auto& [key, sample] : fields) {
        for (size_t k = 0; k < sample.ids.size(); k++) {
            const uint16_t id = sample.ids[k];
            char hex[20];
            snprintf(hex, sizeof(hex), "%x", static_cast<unsigned>(sample.values[k]));
            out << "F\t" << key.first << '\t' << key.second << '\t' << (g_names.isFloat[id] ? 1 : 0) << '\t' << hex << '\t'
                << g_names.names[id] << '\n';
        }
    }
    printf("determinism: wrote %s\n", path.c_str());
}

void say(const std::string& line)
{
    printf("determinism: %s\n", line.c_str());
    g.report.push_back(line);
}

// The CPU's float math checked by itself (before the matches): float sums and products (SSE, as the
// simulation's) against the same done exactly in double and rounded to float. On a correct CPU, or
// emulator, none differ
std::string floatSelfTest()
{
    volatile float a = 58.5f, b = -4.1f;
    long wrongSame = 0;
    const long sameTimes = 2000000;
    for (long k = 0; k < sameTimes; k++) {
        volatile float sum = a + b;
        if (sum != 54.4000015f)
            wrongSame++;
    }
    uint32_t seed = 12345;
    auto nextFloat = [&seed]() {
        seed = seed * 1664525u + 1013904223u;
        const float mantissa = static_cast<float>(seed >> 8) / 16777216.0f;    //(0..1)
        seed = seed * 1664525u + 1013904223u;
        const float scale = static_cast<float>(1 << (seed >> 28)) * ((seed >> 27) & 1 ? -1.0f : 1.0f);
        return (mantissa + 0.5f) * scale;
    };
    long wrongAdd = 0, wrongMul = 0;
    const long pairs = 2000000;
    char example[96] = "";
    for (long k = 0; k < pairs; k++) {
        volatile float x = nextFloat(), y = nextFloat();
        volatile float sum = x + y, product = x * y;
        const float sumExact = static_cast<float>(static_cast<double>(x) + static_cast<double>(y));
        const float productExact = static_cast<float>(static_cast<double>(x) * static_cast<double>(y));
        if (sum != sumExact) {
            if (!wrongAdd++)
                snprintf(example, sizeof(example), " (e.g. %.9g + %.9g = %.9g, not %.9g)", static_cast<double>(x), static_cast<double>(y),
                    static_cast<double>(sum), static_cast<double>(sumExact));
        }
        if (product != productExact)
            wrongMul++;
    }
    char text[256];
    snprintf(text, sizeof(text), "Float self-test: 58.5+-4.1 wrong %ld of %ld; sums wrong %ld, products wrong %ld of %ld%s", wrongSame,
        sameTimes, wrongAdd, wrongMul, pairs, example);
    return text;
}
} // namespace

bool configure()
{
    cmd::AutoTestArgs& at = cmd::g_autotest;
    if (!at.enabled || at.determinism <= 0)
        return false;
    g.active = true;
    g.passes = at.determinism;
    g.runs.assign(static_cast<size_t>(g.passes), {});
    g.fields.clear();
    g.network = g.passes >= 2 && at.determinismNet;
    at.kind = cmd::AutoTestArgs::Kind::Single;
    at.players = 4;
    at.humans = 0;
    at.frames = FRAMES;
    g_suiteSize = at.determinismMatches > SUITE_SIZE ? at.determinismMatches : SUITE_SIZE;
    at.matches = g_suiteSize * g.passes;
    g.inputs.assign(g.network ? static_cast<size_t>(g_suiteSize) : 0u, {});
    at.start = 0;
    if (at.seed == 0)
        at.seed = 1;
    printf("determinism: %d matches, %d pass(es)%s, checksums every %d ticks\n", g_suiteSize, g.passes,
        g.network ? " (the second over a simulated network)" : "", EVERY);
    g.floatTest = floatSelfTest();
    printf("determinism: %s\n", g.floatTest.c_str());
    return true;
}

bool active()
{
    return g.active;
}

std::string mapOf(int index)
{
    return caseOf(index).map;
}

int modeOf(int index)
{
    return caseOf(index).mode;
}

void matchStarting(int index)
{
    //(each match from a seed of its own: what the menus took from the random numbers before it
    //doesn't matter, and every pass plays the same matches)
    const uint32_t seed = static_cast<uint32_t>(cmd::g_autotest.seed) * 2654435761u + static_cast<uint32_t>(index % g_suiteSize) + 1u;
    RandomNumberGenerator::gameplay().seed(seed);
}

void noteFpu(unsigned short x87, unsigned int mxcsr)
{
    if (g.active)
        g.fpuSeen[{x87, mxcsr & ~0x3Fu}]++;    //(without the sticky exception flags)
}

void checkFpu(const char* where)
{
    unsigned short x87 = 0;
    unsigned int mxcsr = 0;
    if (!g.active || !platform::peekFpu(&x87, &mxcsr))
        return;
    if (x87 == 0x027F && (mxcsr & ~0x3Fu) == 0x1F80)
        return;
    g.fpuChanged[where]++;
    if (g.fpuFirstChange.empty()) {
        char text[160];
        snprintf(text, sizeof(text), "first at tick %d, after %s: %04x/%04x", g_sim.tick, where, x87, mxcsr & ~0x3Fu);
        g.fpuFirstChange = text;
    }
}

namespace {
// A later pass's checksum different from the first pass's: onto the test's log at once (the screen's
// strip), not only in the result at the end
void noteDifference(int pass, const std::pair<int, int>& key, uint64_t sum)
{
    const Sums& first = g.runs.front();
    const auto it = first.find(key);
    if (it == first.end() || it->second == sum || g.reportedMatch == key.first)
        return;
    g.reportedMatch = key.first;
    const Case c = caseOf(key.first);
    platform::testLog(std::format("Determinism: pass {}{} differs from pass 1: match {} ({}, {}) at tick {}", pass + 1,
        networkPass(pass * g_suiteSize) ? " (network)" : "", key.first + 1, c.map, c.name, key.second));
}
} // namespace

std::string describe(int index)
{
    const int suite = std::max(1, g_suiteSize);
    return std::format("Determinism pass {}/{}{}: match {} of {}", index / suite + 1, g.passes,
        networkPass(index) ? " (network)" : "", index % suite + 1, suite);
}

void sample(int index, int frame, uint64_t sum)
{
    if (!g.active || (frame % FIELDS_EVERY != 0 && !(index % g_suiteSize == 0 && frame <= EVERY_TICK_UNTIL)))
        return;
    const int pass = index / g_suiteSize;
    if (pass < 0 || pass >= g.passes)
        return;
    const std::pair<int, int> key {index % g_suiteSize, frame};
    if (frame % EVERY == 0) {
        g.runs[static_cast<size_t>(pass)][key] = sum;
        if (pass > 0)
            noteDifference(pass, key, sum);
    }
    //(the state's values: the first 10 matches' every 10 ticks, the others' with each checksum (every 60):
    //a difference in any match says what differs, in the Xbox's 64 MB)
    if (key.first >= SUITE_SIZE && frame % EVERY != 0)
        return;
    Sample sample;
    for (const rollback::StateField& f : rollback::stateFields()) {
        sample.ids.push_back(g_names.id(f.name, f.isFloat));
        sample.values.push_back(static_cast<uint32_t>(f.value));
    }
    if (pass == 0) {
        g.fields[key] = std::move(sample);
    } else if (g.laterDifference.empty()) {
        //(a later pass: compared now, only its first difference kept; the Xbox has no memory to spare)
        Fields one;
        one[key] = std::move(sample);
        g.laterDifference = firstFieldDifference(g.fields, one, "run 1");
        //(what differs, on the test's strip at once)
        for (size_t i = 0; i < g.laterDifference.size() && i < 3; i++)
            platform::testLog("Determinism: " + g.laterDifference[i]);
    }
}

bool networkPass(int index)
{
    return g.active && g.network && index / std::max(1, g_suiteSize) == 1;
}

void recordInput(int index, int tick, const InputFrame& input)
{
    if (!g.active || !g.network || index < 0 || index >= g_suiteSize)
        return;
    std::vector<InputFrame>& ticks = g.inputs[static_cast<size_t>(index)];
    if (tick == 0)
        ticks.clear();
    if (tick == static_cast<int>(ticks.size()))
        ticks.push_back(input);
}

const std::vector<InputFrame>* recordedInputs(int index)
{
    if (!g.active || !g.network || g_suiteSize <= 0)
        return nullptr;
    return &g.inputs[static_cast<size_t>(index % g_suiteSize)];
}

void sampleConfirmed(int frame, uint64_t sum)
{
    const int index = g_autoTestMatchesDone;
    if (!networkPass(index) || frame % EVERY != 0)
        return;
    const std::pair<int, int> key {index % g_suiteSize, frame};
    g.runs[1][key] = sum;
    noteDifference(1, key, sum);
}

void finish()
{
    if (!g.active || g.finished)
        return;
    g.finished = true;
    //(the matches may have run without drawing, fast: the result is drawn, in the player's video mode again
    //(the test ran at 480 lines: less for each frame to scale and send out))
    cmd::g_autotest.norender = false;
    platform::setVideoMode(game_values.videomode);
    const cmd::AutoTestArgs& at = cmd::g_autotest;
    const Sums& first = g.runs.front();
    bool ok = !first.empty();

#ifdef SMW_XBOX
    say("Determinism test (Xbox)");
#else
    say("Determinism test (PC)");
#endif
    say(std::to_string(g_suiteSize) + " matches, " + std::to_string(first.size()) + " checksums a pass");

    //The same machine: every pass as the first (the second over the simulated network)
    for (int p = 1; p < g.passes; p++) {
        int compared = 0;
        const std::string diff = firstDifference(first, g.runs[static_cast<size_t>(p)], compared);
        const bool network = g.network && p == 1;
        if (network) {
            for (const std::string& line : netsim::report())
                say(line);
            if (!netsim::keptUp())
                ok = false;
        }
        //(a pass that compared far fewer than the first's checksums hasn't really been checked)
        if (diff.empty() && static_cast<size_t>(compared) * 10 < first.size() * 9) {
            ok = false;
            say("Run " + std::to_string(p + 1) + (network ? " (network)" : "") + ": only " + std::to_string(compared) + " of " +
                std::to_string(first.size()) + " checksums to compare");
        } else if (!diff.empty()) {
            ok = false;
            int matches = 0;
            const auto found = differentMatches(first, g.runs[static_cast<size_t>(p)], matches);
            say("Run " + std::to_string(p + 1) + (network ? " (network)" : "") + " vs run 1: DIFFERENT in " + std::to_string(found.size()) + " of " +
                std::to_string(matches) + " matches");
            say("from " + diff);
            sayMatches(found);
            for (const std::string& line : g.laterDifference)
                say(line);
        } else {
            say("Run " + std::to_string(p + 1) + (network ? " (network)" : "") + " vs run 1: the same (" + std::to_string(compared) + " checksums)");
        }
    }

    //Another build's (the PC's, on the Xbox)
    if (!at.determinismRef.empty()) {
        Sums reference;
        Fields referenceFields;
        if (!readReference(at.determinismRef, reference, referenceFields)) {
            ok = false;
            say("No reference at " + at.determinismRef);
        } else {
            int compared = 0;
            const std::string diff = firstDifference(reference, first, compared);
            if (compared == 0) {
                ok = false;
                say("The reference has none of these checksums");
            } else if (!diff.empty()) {
                ok = false;
                int matches = 0;
                const auto found = differentMatches(reference, first, matches);
                say("Vs the reference: DIFFERENT in " + std::to_string(found.size()) + " of " + std::to_string(matches) + " matches");
                say("from " + diff);
                sayMatches(found);
                for (const std::string& line : firstFieldDifference(referenceFields, g.fields, "reference"))
                    say(line);
            } else {
                say("Vs the reference: the same (" + std::to_string(compared) + " checksums)");
            }
        }
    }

    //(the Xbox: the FPU modes the ticks started with, before being set; 027f/1f80 is as they're set)
    if (!g.fpuSeen.empty()) {
        std::string line = "FPU at tick start:";
        for (const auto& [modes, ticks] : g.fpuSeen) {
            char part[48];
            snprintf(part, sizeof(part), " %04x/%04x x%ld", modes.first, modes.second, ticks);
            line += part;
        }
        say(line);
    }
    say(g.floatTest);
    if (!g.fpuChanged.empty()) {
        std::string line = "FPU changed in ticks: " + g.fpuFirstChange + ";";
        for (const auto& [where, times] : g.fpuChanged)
            line += " " + where + " x" + std::to_string(times);
        say(line);
    }

    g.passed = ok;
    say(ok ? "PASSED" : "FAILED");

    writeSums(at.determinismOut.empty() ? writablePath("determinism_checksums.txt") : at.determinismOut, first, g.fields);
    {
        const std::string path = writablePath("determinism_result.txt");
        std::ofstream out(path);
        for (const std::string& line : g.report)
            out << line << '\n';
    }
}

bool finished()
{
    return g.finished;
}

bool passed()
{
    return g.passed;
}

const std::vector<std::string>& report()
{
    return g.report;
}

void detach()
{
    g.active = false;
    g.finished = false;
}

} // namespace determinism
