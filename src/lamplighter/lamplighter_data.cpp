#include "lamplighter/lamplighter_data.h"

#include "internal/nlohmann/json.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include <utility>

namespace kx::lamplighter {
namespace {

using Json = nlohmann::json;
using Path = std::filesystem::path;

constexpr std::uint32_t kSchemaVersion = 1;
constexpr const char* kCoordinateSystem = "kx-trainer-native";
constexpr std::uintmax_t kMaxFileBytes = 4 * 1024 * 1024;

/// Holds an exclusive handle to a short-lived lock file.
struct FileLock {
    HANDLE handle = INVALID_HANDLE_VALUE;

    ~FileLock() {
        if (handle != INVALID_HANDLE_VALUE)
            CloseHandle(handle);
    }
};

/// Reads a bounded JSON object from `path` into `document`. A missing file yields a null document.
FileResult readDocument(const Path& path, Json& document) {
    std::error_code error;
    const bool exists = std::filesystem::exists(path, error);
    if (error)
        return { "无法检查 JSON 文件（错误码 " + std::to_string(error.value()) + "）。" };
    if (!exists) {
        document = nullptr;
        return {};
    }

    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
        return { "无法打开 JSON 文件。" };
    const auto length = file.tellg();
    if (length < 0 || static_cast<std::uintmax_t>(length) > kMaxFileBytes)
        return { "无法读取 JSON 文件大小，或文件超过 4 MiB。" };
    std::string contents(static_cast<std::size_t>(length), '\0');
    file.seekg(0);
    if (!file.read(contents.data(), static_cast<std::streamsize>(contents.size())) ||
        file.peek() != std::char_traits<char>::eof() || file.bad())
        return { "JSON 文件读取不完整。" };
    document = Json::parse(contents, nullptr, false);
    if (!document.is_object())
        return { "JSON 对象无效。" };
    return {};
}

/// Creates the parent directory of `path` and acquires an exclusive, automatically deleted lock.
FileResult lockFile(const Path& path, FileLock& lock) {
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error)
        return { "无法创建数据目录（错误码 " + std::to_string(error.value()) + "）。" };

    const Path lockPath(path.native() + L".lock");
    lock.handle = CreateFileW(lockPath.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (lock.handle == INVALID_HANDLE_VALUE)
        return { "无法锁定 JSON 文件，请在其他程序完成写入后重试（Windows 错误码 " +
                 std::to_string(GetLastError()) + "）。" };
    return {};
}

/// Writes `document` beside `path`, then moves it into place. `replace` permits replacing the old file.
FileResult writeDocument(const Path& path, const Json& document, bool replace) {
    std::string contents;
    try {
        contents = document.dump(2) + "\n";
    } catch (const Json::exception&) {
        return { "无法将数据编码为 UTF-8 格式的 JSON。" };
    }
    if (contents.size() > kMaxFileBytes)
        return { "导出的 JSON 文件超过 4 MiB。" };

    const auto id = newLanternId();
    if (id.empty())
        return { "无法创建临时文件名。" };
    const Path temporary(path.native() + L"." + std::wstring(id.begin(), id.end()) + L".tmp");
    std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
    if (!file)
        return { "无法打开临时 JSON 文件进行写入。" };
    file.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    file.close();

    FileResult result;
    if (!file) {
        result.error = "JSON 文件写入不完整。";
    } else if (!MoveFileExW(temporary.c_str(), path.c_str(),
                           MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0))) {
        const DWORD error = GetLastError();
        result.error = (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS)
            ? "导出文件已存在，请更换文件名。"
            : "无法将 JSON 文件移至目标位置（Windows 错误码 " + std::to_string(error) + "）。";
    }
    if (!result && !DeleteFileW(temporary.c_str()))
        result.error += " 无法删除临时文件。";
    return result;
}

/// Checks the byte `limit` and allowed control characters in `value`. `multiline` permits line breaks.
bool validText(const std::string& value, std::size_t limit, bool multiline) {
    return value.size() < limit &&
           std::none_of(value.begin(), value.end(), [multiline](unsigned char character) {
               return (character < 32 || character == 127) &&
                      !(multiline && (character == '\n' || character == '\r' || character == '\t'));
           });
}

/// Checks that `id` is a nonempty, bounded identifier without control characters.
bool validId(const std::string& id) {
    return !id.empty() && validText(id, 129, false);
}

/// Checks the entry fields and unique IDs in `lanterns` for `mapId`.
FileResult validateLanterns(std::uint32_t mapId, const Lanterns& lanterns) {
    std::set<std::string> ids;
    std::size_t entryNumber = 0;
    for (const auto& lantern : lanterns) {
        ++entryNumber;
        if (lantern.mapId != mapId || !validId(lantern.id) || !ids.insert(lantern.id).second ||
            lantern.order == 0 || !finitePosition(lantern.position) ||
            lantern.name.find_first_not_of(' ') == std::string::npos ||
            !validText(lantern.name, kNameCapacity, false) ||
            !validText(lantern.description, kDescriptionCapacity, true))
            return { "灯笼数据无效或重复，序号 " + std::to_string(entryNumber) +
                     "。请检查灯笼 ID、地图 ID、顺序、文本和坐标。" };
    }
    return {};
}

/// Reads a nonnegative 32-bit integer from `object[key]` into `value`.
bool readUnsigned(const Json& object, const char* key, std::uint32_t& value) {
    const auto field = object.find(key);
    if (field == object.end() || !field->is_number_unsigned() ||
        field->get<std::uint64_t>() > std::numeric_limits<std::uint32_t>::max())
        return false;
    value = field->get<std::uint32_t>();
    return true;
}

/// Reads the coordinate at `object[key]` into `value` when representable as a finite float.
bool readCoordinate(const Json& object, const char* key, float& value) {
    const auto field = object.find(key);
    if (field == object.end() || !field->is_number())
        return false;
    const double number = field->get<double>();
    if (!std::isfinite(number) || std::abs(number) > std::numeric_limits<float>::max())
        return false;
    value = static_cast<float>(number);
    return true;
}

/// Decodes an entry from `record` into `lantern`. Returns false on missing or invalid field types.
bool readLantern(const Json& record, Lantern& lantern) {
    if (!record.is_object())
        return false;
    const auto id = record.find("id");
    const auto name = record.find("name");
    const auto description = record.find("description");
    const auto eventRequired = record.find("eventRequired");
    if (id == record.end() || !id->is_string() || name == record.end() || !name->is_string() ||
        description == record.end() || !description->is_string() ||
        eventRequired == record.end() || !eventRequired->is_boolean() ||
        !readUnsigned(record, "mapId", lantern.mapId) || !readUnsigned(record, "order", lantern.order) ||
        !readCoordinate(record, "x", lantern.position.x) || !readCoordinate(record, "y", lantern.position.y) ||
        !readCoordinate(record, "z", lantern.position.z))
        return false;
    lantern.id = id->get<std::string>();
    lantern.name = name->get<std::string>();
    lantern.description = description->get<std::string>();
    lantern.eventRequired = eventRequired->get<bool>();
    return true;
}

/// Decodes `document` for `mapId`, updating `lanterns` only after all records pass validation.
FileResult parseMap(const Json& document, std::uint32_t mapId, Lanterns& lanterns) {
    std::uint32_t version = 0;
    std::uint32_t fileMap = 0;
    const auto records = document.find("lanterns");
    const auto units = document.find("coordinateSystem");
    if (!readUnsigned(document, "schemaVersion", version) || version != kSchemaVersion ||
        !readUnsigned(document, "mapId", fileMap) || fileMap != mapId ||
        units == document.end() || *units != kCoordinateSystem ||
        records == document.end() || !records->is_array())
        return { "路线文件与当前地图或格式版本不符，请使用第 1 版格式。" };

    Lanterns result;
    result.reserve(records->size());
    for (const auto& record : *records) {
        Lantern lantern;
        if (!readLantern(record, lantern))
            return { "灯笼字段无效，序号 " + std::to_string(result.size() + 1) + "。" };
        result.push_back(std::move(lantern));
    }
    const auto validation = validateLanterns(mapId, result);
    if (validation)
        lanterns = std::move(result);
    return validation;
}

/// Encodes the native coordinate data for `mapId` and `lanterns`.
Json mapDocument(std::uint32_t mapId, const Lanterns& lanterns) {
    Json records = Json::array();
    for (const auto& lantern : lanterns) {
        records.push_back({
            { "id", lantern.id }, { "name", lantern.name }, { "mapId", lantern.mapId },
            { "x", lantern.position.x }, { "y", lantern.position.y }, { "z", lantern.position.z },
            { "order", lantern.order }, { "description", lantern.description },
            { "eventRequired", lantern.eventRequired },
        });
    }
    return { { "schemaVersion", kSchemaVersion }, { "mapId", mapId },
             { "coordinateSystem", kCoordinateSystem }, { "lanterns", std::move(records) } };
}

/// Encodes only the map IDs and completed lantern IDs in `progress`.
Json progressDocument(const Progress& progress) {
    Json maps = Json::object();
    for (const auto& [mapId, completed] : progress) {
        if (!completed.empty())
            maps[std::to_string(mapId)] = completed;
    }
    return { { "schemaVersion", kSchemaVersion }, { "completedByMap", std::move(maps) } };
}

/// Decodes completion data in `document`, assigning `progress` only on success.
FileResult parseProgress(const Json& document, Progress& progress) {
    std::uint32_t version = 0;
    const auto maps = document.find("completedByMap");
    if (!readUnsigned(document, "schemaVersion", version) || version != kSchemaVersion ||
        maps == document.end() || !maps->is_object())
        return { "点灯进度文件格式无效。" };

    Progress result;
    for (const auto& entry : maps->items()) {
        std::uint32_t mapId = 0;
        const auto& key = entry.key();
        const auto last = key.data() + key.size();
        const auto [end, error] = std::from_chars(key.data(), last, mapId);
        if (error != std::errc{} || end != last || !mapName(mapId) ||
            std::to_string(mapId) != key || !entry.value().is_array())
            return { "地图进度记录无效。" };

        std::set<std::string> ids;
        for (const auto& id : entry.value()) {
            if (!id.is_string() || !validId(id.get_ref<const std::string&>()) ||
                !ids.insert(id.get_ref<const std::string&>()).second)
                return { "进度文件中存在无效或重复的 ID。" };
        }
        if (!ids.empty())
            result.emplace(mapId, std::move(ids));
    }
    progress = std::move(result);
    return {};
}

} // namespace

const char* mapName(std::uint32_t mapId) {
    switch (mapId) {
    case 1510: return "天空哨站群岛";
    case 1517: return "阿姆尼塔斯";
    case 1526: return "纳约斯内层";
    default: return nullptr;
    }
}

bool finitePosition(const Config::Position& position) {
    return std::isfinite(position.x) && std::isfinite(position.y) && std::isfinite(position.z);
}

/// Returns a UUID string for a new point or temporary file, or an empty string on failure.
std::string newLanternId() {
    GUID guid{};
    wchar_t name[39]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, name, static_cast<int>(std::size(name))))
        return {};
    // StringFromGUID2 writes ASCII hexadecimal digits, hyphens and surrounding braces.
    std::string id(36, '\0');
    std::transform(name + 1, name + 37, id.begin(),
                   [](wchar_t character) { return static_cast<char>(character); });
    return id;
}

DataStore::DataStore(std::filesystem::path root) : m_root(std::move(root)) {}

std::filesystem::path DataStore::mapPath(std::uint32_t mapId) const {
    return m_root / "maps" / (std::to_string(mapId) + ".json");
}

FileResult DataStore::loadMap(std::uint32_t mapId, Lanterns& lanterns) const {
    if (m_root.empty() || !mapName(mapId))
        return { "无法读取点灯地图数据。" };
    Json document;
    const auto result = readDocument(mapPath(mapId), document);
    if (result && document.is_null()) {
        lanterns.clear();
        return {};
    }
    return result ? parseMap(document, mapId, lanterns) : result;
}

FileResult DataStore::saveMap(std::uint32_t mapId, const Lanterns& previous, const Lanterns& next) const {
    if (m_root.empty() || !mapName(mapId))
        return { "无法读取点灯地图数据。" };
    const auto validation = validateLanterns(mapId, next);
    if (!validation)
        return validation;
    FileLock lock;
    const Path path = mapPath(mapId);
    const auto locked = lockFile(path, lock);
    if (!locked)
        return locked;
    Lanterns current;
    const auto result = loadMap(mapId, current);
    if (!result)
        return result;
    if (mapDocument(mapId, current) != mapDocument(mapId, previous))
        return { "地图文件已被修改，请重新加载后重试。" };
    return writeDocument(path, mapDocument(mapId, next), true);
}

FileResult DataStore::importMap(const Path& path, std::uint32_t mapId, Lanterns& lanterns) const {
    if (path.empty() || !mapName(mapId))
        return { "请进入支持点灯的地图并输入导入路径。" };
    Json document;
    const auto result = readDocument(path, document);
    if (!result)
        return result;
    if (document.is_null())
        return { "找不到要导入的文件。" };
    return parseMap(document, mapId, lanterns);
}

FileResult DataStore::exportMap(const Path& path, std::uint32_t mapId, const Lanterns& lanterns) const {
    if (path.empty() || m_root.empty() || !mapName(mapId))
        return { "请进入支持点灯的地图并输入导出路径。" };
    if (path.parent_path() == m_root) {
        std::error_code error;
        std::filesystem::create_directories(m_root, error);
        if (error)
            return { "无法创建点灯数据目录（错误码 " + std::to_string(error.value()) + "）。" };
    }
    return writeDocument(path, mapDocument(mapId, lanterns), false);
}

FileResult DataStore::loadProgress(Progress& progress) const {
    if (m_root.empty())
        return { "无法访问点灯数据目录。" };
    Json document;
    const auto result = readDocument(m_root / "progress.json", document);
    if (result && document.is_null()) {
        progress.clear();
        return {};
    }
    return result ? parseProgress(document, progress) : result;
}

FileResult DataStore::saveProgress(const Progress& previous, const Progress& next) const {
    if (m_root.empty())
        return { "无法访问点灯数据目录。" };
    const Path path = m_root / "progress.json";
    FileLock lock;
    const auto locked = lockFile(path, lock);
    if (!locked)
        return locked;
    Progress current;
    const auto result = loadProgress(current);
    if (!result)
        return result;
    if (progressDocument(current) != progressDocument(previous))
        return { "进度文件已被修改，请重新加载后重试。" };
    return writeDocument(path, progressDocument(next), true);
}

std::filesystem::path DataStore::defaultExportPath(std::uint32_t mapId) const {
    return m_root.empty() ? Path{} : m_root / ("export-" + std::to_string(mapId) + ".json");
}
} // namespace kx::lamplighter
