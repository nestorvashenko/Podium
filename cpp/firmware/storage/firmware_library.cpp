#include "firmware_library.h"

// was FirmwareLibrary.swift

#include "ipsw_parser.h"
#include "json.h"
#include "platform_paths.h"

#include <algorithm>
#include <chrono>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace podium {
namespace firmware {

namespace {

void remove_file_if_present(const std::filesystem::path& path) {
    std::error_code error;
    std::filesystem::remove(path, error);
}

struct ImportingGuard {
    bool& flag;
    explicit ImportingGuard(bool& value) : flag(value) { flag = true; }
    ~ImportingGuard() { flag = false; }
};

} // namespace

FirmwareLibrary::FirmwareLibrary(std::filesystem::path storage_directory,
                                 GuestStorageRemovalHandler guest_storage_removal)
    : is_importing_(false),
      storage_directory_(std::move(storage_directory)),
      guest_storage_removal_(std::move(guest_storage_removal)) {
    if (storage_directory_.empty())
        storage_directory_ = platform::application_support_directory() / "Podium" / "Firmware";
    platform::create_directories(storage_directory_);

    if (!guest_storage_removal_) {
        guest_storage_removal_ = [](const std::filesystem::path& /* imported_path */,
                                    bool emulator_is_busy,
                                    const std::function<void()>& remove_imported_file) {
            if (emulator_is_busy)
                throw FriendlyError("Power off the virtual iPod before removing its firmware.",
                                    "PersistentGuestStorage.StorageError.firmwareInUse");
            remove_imported_file();
        };
    }
    firmwares_ = load_index(index_file_path());
}

const ImportedFirmware* FirmwareLibrary::active_firmware() const {
    for (const auto& firmware : firmwares_)
        if (firmware.is_active) return &firmware;
    return nullptr;
}

ImportedFirmware FirmwareLibrary::import_firmware(const std::filesystem::path& source) {
    ImportingGuard guard(is_importing_);

    const std::string id = make_uuid();
    const std::string stored_file_name = id + ".ipsw";
    const std::filesystem::path destination = storage_directory_ / stored_file_name;

    try {
        std::error_code error;
        std::filesystem::copy_file(source, destination,
                                   std::filesystem::copy_options::overwrite_existing, error);
        if (error)
            throw FriendlyError("Podium couldn't read this file.",
                                "could not copy " + source.string() + ": " + error.message());

        // Parse the copy, never the original: the stored file is what the
        // emulator will actually use.
        ParsedFirmware parsed = IPSWParser::parse(destination);

        ImportedFirmware record;
        record.id = id;
        record.metadata = std::move(parsed.metadata);
        record.compatibility = parsed.compatibility;
        record.imported_at = std::chrono::system_clock::now();
        record.stored_file_name = stored_file_name;
        record.is_active = firmwares_.empty();
        firmwares_.push_back(record);
        persist_index();
        return record;
    } catch (...) {
        remove_file_if_present(destination);
        throw;
    }
}

void FirmwareLibrary::remove(const ImportedFirmware& firmware, bool emulator_is_busy) {
    const std::filesystem::path path = file_path(firmware);
    guest_storage_removal_(path, emulator_is_busy, [&path]() { remove_file_if_present(path); });

    firmwares_.erase(std::remove_if(firmwares_.begin(), firmwares_.end(),
                                    [&firmware](const ImportedFirmware& candidate) {
                                        return candidate.id == firmware.id;
                                    }),
                     firmwares_.end());
    persist_index();
}

void FirmwareLibrary::set_active(const ImportedFirmware& firmware) {
    auto match = std::find_if(firmwares_.begin(), firmwares_.end(),
                              [&firmware](const ImportedFirmware& candidate) {
                                  return candidate.id == firmware.id;
                              });
    if (match == firmwares_.end()) return;
    for (auto& candidate : firmwares_) candidate.is_active = (candidate.id == firmware.id);
    try {
        persist_index();
    } catch (const std::exception&) {
        // Swift uses try? here: a failure to save is deliberately ignored.
    }
}

bool FirmwareLibrary::verify(const ImportedFirmware& firmware) const {
    try {
        ParsedFirmware parsed = IPSWParser::parse(file_path(firmware));
        return parsed.metadata == firmware.metadata;
    } catch (const std::exception&) {
        return false;
    }
}

void FirmwareLibrary::persist_index() const {
    platform::JsonValue::Array records;
    records.reserve(firmwares_.size());
    for (const auto& firmware : firmwares_) records.push_back(firmware.to_json());

    const std::string text = platform::JsonValue(std::move(records)).dump();
    // JSONEncoder writes atomically; do the equivalent via a temp file + rename.
    const std::filesystem::path final_path = index_file_path();
    const std::filesystem::path temporary_path = final_path.string() + ".tmp";
    if (!platform::write_file(temporary_path, text.data(), text.size()))
        throw FriendlyError("Podium couldn't save its firmware library.",
                            "could not write " + temporary_path.string());

    std::error_code error;
    std::filesystem::rename(temporary_path, final_path, error);
    if (error)
        throw FriendlyError("Podium couldn't save its firmware library.",
                            "could not replace " + final_path.string() + ": " + error.message());
}

std::vector<ImportedFirmware> FirmwareLibrary::load_index(const std::filesystem::path& path) {
    try {
        const std::vector<uint8_t> bytes = platform::read_file(path);
        if (bytes.empty()) return {};
        const platform::JsonValue root =
            platform::parse_json(std::string(bytes.begin(), bytes.end()));
        if (root.type() != platform::JsonValue::Type::Array) return {};

        std::vector<ImportedFirmware> result;
        for (size_t i = 0; i < root.size(); ++i)
            result.push_back(ImportedFirmware::from_json(root.at(i)));
        return result;
    } catch (const std::exception&) {
        // Swift's JSONDecoder failure makes the whole index empty.
        return {};
    }
}

} // namespace firmware
} // namespace podium
