#include "lamplighter/lamplighter.h"

#include "internal/nlohmann/json.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cmath>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string_view>

namespace {

using namespace kx::lamplighter;
using Json = nlohmann::json;
using Path = std::filesystem::path;

/// Throws a test failure with `message` when `condition` is false, including in Release builds.
void check(bool condition, std::string_view message) {
    if (!condition)
        throw std::runtime_error(std::string(message));
}

/// Throws a test failure with the reported error if `result` failed.
void check(const FileResult& result) {
    if (!result)
        throw std::runtime_error(result.error);
}

/// Creates a private temporary directory and removes it after the test.
class TemporaryDirectory {
public:
    TemporaryDirectory() {
        const auto id = newLanternId();
        check(!id.empty(), "Could not generate fixture directory ID");
        m_parent = std::filesystem::canonical(std::filesystem::temp_directory_path());
        m_directory = m_parent / ("kx-lamplighter-test-" + id);
        check(std::filesystem::create_directory(m_directory), "Could not create fixture directory");
    }

    ~TemporaryDirectory() {
        std::error_code error;
        const auto resolved = std::filesystem::weakly_canonical(m_directory, error);
        if (!error && resolved.parent_path() == m_parent && resolved == m_directory)
            std::filesystem::remove_all(resolved, error);
        if (error)
            std::cerr << "Could not clean test fixture directory (" << error.value() << ")\n";
    }

    /// Returns this test's isolated data directory.
    const Path& path() const { return m_directory; }

private:
    Path m_parent;
    Path m_directory;
};

/// Writes exactly `text` to the disposable fixture at `path`.
void writeFixture(const Path& path, std::string_view text) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    stream.write(text.data(), static_cast<std::streamsize>(text.size()));
    stream.close();
    check(static_cast<bool>(stream), "Could not create JSON fixture");
}

/// Reads the test JSON fixture at `path` as a document.
Json readFixture(const Path& path) {
    std::ifstream stream(path, std::ios::binary);
    check(static_cast<bool>(stream), "Could not open JSON fixture");
    return Json::parse(stream);
}

/// Makes a synthetic `id` on `mapId` with the given ordinal and X coordinate.
Lantern point(const char* id, std::uint32_t mapId, std::uint32_t order, float positionX) {
    return { id, u8"测试灯笼", mapId, { positionX, 2.f, 3.f }, order, u8"备注\nSecond line", true };
}

/// Checks the route files in `directory` load with each map's complete, ordered set of lanterns.
void testTemplates(const Path& directory) {
    DataStore store(directory);
    for (const auto& [mapId, expectedCount] : std::map<std::uint32_t, std::size_t>{
             { 1510, 57 }, { 1517, 55 }, { 1526, 43 } }) {
        check(std::filesystem::is_regular_file(directory / "maps" / (std::to_string(mapId) + ".json")),
              "A shipped map template is missing");
        Lanterns lanterns;
        check(store.loadMap(mapId, lanterns));
        check(lanterns.size() == expectedCount, "Default route has the wrong number of lanterns");
        for (std::size_t index = 0; index < lanterns.size(); ++index) {
            const auto& lantern = lanterns[index];
            check(lantern.mapId == mapId && lantern.order == index + 1, "Default route order or map ID is incorrect");
            check(lantern.description.find("Lady Elyssa") != std::string::npos, "Route attribution is missing");
        }

        Lamplighter model(directory);
        const MapSession session{ mapId, 1, 0, "Fixture player" };
        check(model.syncSession(session) && model.select(lanterns.front().id), "Default route was not selectable");
        const auto expected = lanterns.front().position;
        check(model.teleportSelected(session, [&expected](const kx::Config::Position& target) {
            return target.x == expected.x && target.y == expected.y && target.z == expected.z;
        }));
    }
}

/// Verifies `original` survives the invalid imports at `path` for the given `mapId`.
void testInvalidImports(DataStore& store, const Path& path, const Json& original, std::uint32_t mapId) {
    Lanterns imported{ point("kept", mapId, 1, 15.f) };
    auto invalid = original;
    invalid["coordinateSystem"] = "taco";
    writeFixture(path, invalid.dump());
    check(!store.importMap(path, mapId, imported), "Uncalibrated coordinates accepted");
    invalid = original;
    invalid["lanterns"].push_back(invalid["lanterns"][0]);
    writeFixture(path, invalid.dump());
    check(!store.importMap(path, mapId, imported), "Duplicate ID accepted");
    invalid = original;
    invalid["lanterns"][0]["mapId"] = 1517;
    writeFixture(path, invalid.dump());
    check(!store.importMap(path, mapId, imported), "Foreign row map accepted");
    invalid = original;
    invalid["lanterns"][0]["name"] = 4;
    writeFixture(path, invalid.dump());
    check(!store.importMap(path, mapId, imported), "Invalid name type accepted");
    invalid = original;
    invalid["lanterns"][0]["x"] = 1e100;
    writeFixture(path, invalid.dump());
    check(!store.importMap(path, mapId, imported), "Out-of-range coordinate accepted");
    writeFixture(path, "{invalid");
    check(!store.importMap(path, mapId, imported), "Malformed JSON accepted");
    check(imported.size() == 1 && imported[0].id == "kept", "A failed import changed the output");
}

/// Checks native JSON round trips, file conflicts, rejected imports and progress isolation.
void testJson() {
    TemporaryDirectory root;
    DataStore store(root.path());
    Lanterns loaded;
    check(store.loadMap(1510, loaded));
    check(loaded.empty(), "Missing route should load empty");
    check(!store.loadMap(9999, loaded), "Unknown map accepted");
    check(!store.importMap(root.path() / "missing.json", 1510, loaded), "Missing import accepted");

    const Lanterns route{ point("lantern-01", 1510, 1, 9.f) };
    check(store.saveMap(1510, loaded, route));
    check(!store.saveMap(1510, loaded, loaded), "An outdated route writer replaced the saved file");
    check(store.loadMap(1510, loaded));
    check(loaded.size() == 1 && loaded[0].name == route[0].name &&
          loaded[0].description == route[0].description && loaded[0].eventRequired &&
          loaded[0].position.x == 9.f, "Native map did not round-trip");

    const auto exported = root.path() / "route.json";
    check(store.exportMap(exported, 1510, route));
    check(!store.exportMap(exported, 1510, route), "Export overwrote an existing file");
    check(!store.importMap(exported, 1517, loaded), "Wrong-map import accepted");
    const auto original = readFixture(exported);
    testInvalidImports(store, root.path() / "invalid.json", original, 1510);

    Progress restored;
    check(store.loadProgress(restored));
    check(restored.empty(), "Missing progress should load empty");
    const Progress previous;
    const Progress saved{ { 1510, { "lantern-01" } }, { 1526, { "other-lantern" } } };
    check(store.saveProgress(previous, saved));
    check(!store.saveProgress(previous, previous), "An outdated writer replaced saved progress");
    check(store.loadProgress(restored));
    check(restored == saved, "Progress did not round-trip");
    check(!readFixture(root.path() / "progress.json").contains("lanterns") &&
          !readFixture(exported).contains("completedByMap"), "Coordinates and progress were mixed");

    const auto mapPath = root.path() / "maps" / "1510.json";
    writeFixture(mapPath, "{broken");
    check(!store.loadMap(1510, loaded) && loaded.size() == 1, "Malformed map erased intact data");
    check(!store.saveMap(1510, loaded, route), "Malformed map was silently overwritten");
    writeFixture(root.path() / "progress.json", "{broken");
    check(!store.loadProgress(restored) && restored == saved, "Malformed progress erased intact data");
    check(!store.saveProgress(saved, previous), "Malformed progress was silently overwritten");
}

/// Returns whether `point` has all coordinates from the synthetic route's first entry.
bool firstPoint(const kx::Config::Position& point) {
    return point.x == 25.f && point.y == 2.f && point.z == 3.f;
}

/// Verifies selection, capture, persistence, and the explicit, same-session teleport callback.
void testWorkflow() {
    TemporaryDirectory root;
    DataStore store(root.path());
    const Lanterns route{ point("farther", 1510, 1, 25.f), point("nearer", 1510, 2, 7.f) };
    check(store.saveMap(1510, {}, route));
    check(store.saveMap(1517, {}, { point("amnytas-lantern", 1517, 1, 1.f) }));

    const MapSession skywatch{ 1510, 1, 0, "Fixture player" };
    const MapSession amnytas{ 1517, 1, 0, "Fixture player" };
    const MapSession newCharacter{ 1510, 1, 0, "Other player" };
    const MapSession newInstance{ 1510, 1, 2, "Fixture player" };
    Lamplighter model(root.path());
    int teleports = 0;
    const auto fakeWriter = [&teleports](const kx::Config::Position& position) {
        ++teleports;
        return firstPoint(position);
    };

    check(model.syncSession(skywatch) && model.totalCount() == 2, "Route not loaded on the new map");
    check(!model.selected(), "Loading selected a teleport target");
    check(!model.teleportSelected(skywatch, fakeWriter), "An empty selection attempted teleport");
    ListOptions view;
    view.position = kx::Config::Position{ 0.f, 2.f, 3.f };
    check(model.rows(view).front().lantern->id == "farther", "Route-order sort failed");
    view.sort = Sort::Distance;
    const auto byDistance = model.rows(view);
    check(byDistance.front().lantern->id == "nearer" && byDistance.front().distance == 7.0,
          "Distance sort or native distance failed");

    view.sort = Sort::Route;
    view.hideCompleted = true;
    check(model.moveSelection(Step::Next, view) && model.selected()->id == "farther", "Next selection failed");
    check(model.moveSelection(Step::Previous, view) && model.selected()->id == "nearer", "Previous selection failed");
    check(model.select("farther"), "Could not select first target");
    check(model.setSelectedCompleted(true, true, view));
    check(model.selected()->id == "nearer" && model.rows(view).size() == 1 && model.completedCount() == 1,
          "Mark-and-advance or hiding completed failed");

    check(model.syncSession(amnytas) && !model.selected() && model.totalCount() == 1,
          "Changing map retained the old selection or list");
    check(model.moveSelection(Step::NextIncomplete, view), "Could not select unfinished map B target");
    check(model.setSelectedCompleted(true, false, view));
    check(model.syncSession(newCharacter) && !model.selected() && model.completedCount() == 1,
          "Changing characters did not refresh the selection and retain map progress");
    check(model.select("farther"), "First target unavailable after a map switch");
    check(model.setSelectedCompleted(false, false, view));
    check(!model.isCompleted("farther"), "Unmark failed");
    check(model.setSelectedCompleted(true, false, view));

    check(!model.teleportSelected(std::nullopt, fakeWriter), "Missing telemetry permitted a teleport");
    check(!model.teleportSelected(amnytas, fakeWriter), "Map mismatch permitted a teleport");
    check(!model.teleportSelected(skywatch, fakeWriter), "Stale character permitted a teleport");
    check(model.syncSession(skywatch) && model.select("farther"), "Could not reselect after changing character");
    check(!model.teleportSelected(newInstance, fakeWriter), "Instance mismatch permitted a teleport");
    check(teleports == 0, "A non-manual action called the teleport writer");
    check(model.teleportSelected(skywatch, fakeWriter));
    check(teleports == 1, "A manual click should call the writer once");
    check(!model.teleportSelected(skywatch, [](const kx::Config::Position&) { return false; }),
          "A failed writer was reported as successful");

    Lamplighter restarted(root.path());
    check(restarted.syncSession(skywatch) && restarted.completedCount() == 1, "Restart lost progress");
    check(restarted.resetProgress());
    check(restarted.completedCount() == 0, "Current-map reset did not clear progress");
    check(restarted.syncSession(amnytas) && restarted.completedCount() == 1, "Reset removed another map's progress");
    check(restarted.syncSession(MapSession{ 50, 1, 0, "Fixture player" }) &&
          !restarted.canCapture(skywatch) && restarted.rows(view).empty(), "Unsupported map retained the dataset");
    check(restarted.syncSession(skywatch), "Did not recover after an unsupported map");
    check(restarted.add({ 17.f, 4.f, 5.f }, "New lantern", "Captured", false));
    const auto capturedId = restarted.selected()->id;
    check(restarted.selected()->order == 3, "A new point was not appended to the route");
    check(restarted.editSelected("Edited", "Updated notes", true));
    check(restarted.updateSelectedPosition({ 18.f, 6.f, 7.f }));
    check(!restarted.updateSelectedPosition({ std::numeric_limits<float>::infinity(), 6.f, 7.f }),
          "A non-finite game coordinate was saved");
    check(restarted.selected()->position.x == 18.f && restarted.selected()->eventRequired,
          "Editing or capture did not keep the saved fields on failure");
    const auto backup = root.path() / "edited-route.json";
    check(restarted.exportMap(backup));
    check(restarted.deleteSelected());
    check(!restarted.select(capturedId) && restarted.totalCount() == 2, "Deletion did not remove the captured point");
    check(restarted.importMap(backup));
    check(restarted.select(capturedId) && restarted.selected()->name == "Edited" &&
          restarted.selected()->position.x == 18.f, "Re-import did not restore the saved point");
    check(teleports == 1, "Editing the route triggered a teleport");
}

/// Produces controlled MumbleLink frames in a private named view for the reader test.
class FakeMumble {
public:
    explicit FakeMumble(const std::wstring& name) {
        m_handle = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 5460, name.c_str());
        check(m_handle != nullptr, "Could not create the test telemetry mapping");
        m_view = static_cast<unsigned char*>(MapViewOfFile(m_handle, FILE_MAP_WRITE, 0, 0, 5460));
        if (!m_view) {
            CloseHandle(m_handle);
            throw std::runtime_error("Could not publish test telemetry");
        }
    }

    ~FakeMumble() {
        UnmapViewOfFile(m_view);
        CloseHandle(m_handle);
    }

    /// Publishes a frame with `tick`, a context `mapId` and `processId`, and the supplied UTF-16 `identity`.
    void publish(std::uint32_t tick, std::uint32_t mapId, std::uint32_t processId, const wchar_t* identity) {
        std::memset(m_view, 0, 5460);
        field(0, 2);
        field(4, tick);
        field(1104, 48);
        field(1108 + 28, mapId);
        field(1108 + 36, 10);
        field(1108 + 40, 5);
        field(1108 + 80, processId);
        std::memcpy(m_view + 592, identity, std::wcslen(identity) * sizeof(wchar_t));
    }

private:
    /// Writes `number` at the protocol byte `offset`.
    void field(std::size_t offset, std::uint32_t number) {
        std::memcpy(m_view + offset, &number, sizeof(number));
    }

    HANDLE m_handle = nullptr;
    unsigned char* m_view = nullptr;
};

/// Checks process binding, advancing ticks, timeout and map/identity agreement using fake frames.
void testMumble() {
    using namespace std::chrono_literals;
    const auto id = newLanternId();
    check(!id.empty(), "Could not generate a telemetry fixture name");
    const std::wstring mapping = L"Local\\KXLamplighterTest-" + std::wstring(id.begin(), id.end());
    MapContext reader(mapping);
    auto now = std::chrono::steady_clock::time_point{} + 1s;
    check(!reader.read(now), "An empty mapping was accepted");
    FakeMumble writer(mapping);
    constexpr const wchar_t* skywatch = LR"({"name":"玩家 Player","map_id":1510})";
    constexpr const wchar_t* amnytas = LR"({"name":"Other Player","map_id":1517})";
    const auto process = GetCurrentProcessId();
    writer.publish(1, 1510, process + 1, skywatch);
    check(!reader.read(now += 50ms), "Another game process's telemetry was accepted");
    writer.publish(2, 1510, process, skywatch);
    check(!reader.read(now += 50ms), "An unconfirmed first tick was accepted");
    writer.publish(3, 1510, process, skywatch);
    const auto live = reader.read(now += 50ms);
    check(live && live->mapId == 1510 && live->shardId == 10 && live->instance == 5 &&
          live->character == u8"玩家 Player", "Valid UTF-16 telemetry could not be decoded");
    writer.publish(4, 1517, process, skywatch);
    check(!reader.read(now += 50ms), "Inconsistent map and identity were accepted");
    writer.publish(5, 1517, process, amnytas);
    check(!reader.read(now += 50ms), "Telemetry recovered without a new validated tick");
    writer.publish(6, 1517, process, amnytas);
    const auto switched = reader.read(now += 50ms);
    check(switched && switched->mapId == 1517 && switched->character == "Other Player",
          "Map and character change not detected");
    check(reader.read(now += 400ms).has_value(), "Fresh telemetry expired too soon");
    check(!reader.read(now += 400ms), "A frozen mapping remained valid");
    writer.publish(7, 1517, process, amnytas);
    check(!reader.read(now += 2s), "A single cached frame after a rendering pause was accepted");
    writer.publish(8, 1517, process, amnytas);
    check(reader.read(now += 50ms).has_value(), "A fresh frame did not restore the session");
}

} // namespace

/// Runs the named test from `arguments` and returns a nonzero status on an assertion or setup failure.
int main(int count, char** arguments) {
    try {
        check(count >= 2, "Test case name required");
        const std::string_view test(arguments[1]);
        if (test == "templates") {
            check(count == 3, "Template directory required");
            testTemplates(std::filesystem::u8path(arguments[2]));
        } else if (test == "json") {
            testJson();
        } else if (test == "workflow") {
            testWorkflow();
        } else if (test == "mumble") {
            testMumble();
        } else {
            throw std::runtime_error("Unknown test case");
        }
        std::cout << "PASS: " << test << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL: " << error.what() << '\n';
        return 1;
    }
}
