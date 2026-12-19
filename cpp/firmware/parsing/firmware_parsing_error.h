#ifndef PODIUM_FIRMWARE_PARSING_FIRMWARE_PARSING_ERROR_H
#define PODIUM_FIRMWARE_PARSING_FIRMWARE_PARSING_ERROR_H

// was FirmwareParsingError.swift

#include "podium_shared.h"

#include <exception>
#include <string>

namespace podium {
namespace firmware {

/// Everything that can go wrong while reading an IPSW, translated into
/// language a non-technical user can act on. Technical detail is preserved
/// for the "Details" disclosure rather than discarded.
class FirmwareParsingError : public FriendlyError {
public:
    enum class Kind {
        NotAZipArchive,
        MissingEntry,
        CorruptPropertyList,
        UnreadableFile,
        UnsupportedZipFeature,
    };

    FirmwareParsingError(Kind kind, const std::string& name_or_detail,
                         const std::string& underlying)
        : FriendlyError(user_message_for(kind),
                        developer_detail_for(kind, name_or_detail, underlying)),
          kind_(kind) {}

    Kind kind() const { return kind_; }

    static FirmwareParsingError not_a_zip_archive() {
        return FirmwareParsingError(Kind::NotAZipArchive, "", "");
    }
    static FirmwareParsingError missing_entry(const std::string& name) {
        return FirmwareParsingError(Kind::MissingEntry, name, "");
    }
    static FirmwareParsingError corrupt_property_list(const std::string& entry_name,
                                                      const std::exception& underlying) {
        return FirmwareParsingError(Kind::CorruptPropertyList, entry_name, describe(underlying));
    }
    static FirmwareParsingError unreadable_file(const std::exception& underlying) {
        return FirmwareParsingError(Kind::UnreadableFile, "", describe(underlying));
    }
    static FirmwareParsingError unsupported_zip_feature(const std::string& detail) {
        return FirmwareParsingError(Kind::UnsupportedZipFeature, detail, "");
    }

private:
    static const char* user_message_for(Kind kind) {
        switch (kind) {
            case Kind::NotAZipArchive:      return "This file doesn't look like a valid IPSW.";
            case Kind::MissingEntry:        return "This file is missing data Podium needs to read it as firmware.";
            case Kind::CorruptPropertyList: return "Podium couldn't read this firmware's build information.";
            case Kind::UnreadableFile:      return "Podium couldn't read this file.";
            case Kind::UnsupportedZipFeature: return "This firmware uses a format Podium doesn't support yet.";
        }
        return "Podium couldn't read this file.";
    }

    static std::string developer_detail_for(Kind kind, const std::string& name_or_detail,
                                            const std::string& underlying) {
        switch (kind) {
            case Kind::NotAZipArchive:
                return "No valid End Of Central Directory record found.";
            case Kind::MissingEntry:
                return "Archive does not contain \"" + name_or_detail + "\".";
            case Kind::CorruptPropertyList:
                return "Failed to decode " + name_or_detail + " as a property list: " + underlying;
            case Kind::UnreadableFile:
                return underlying;
            case Kind::UnsupportedZipFeature:
                return name_or_detail;
        }
        return {};
    }

    static std::string describe(const std::exception& error) {
        const auto* friendly = dynamic_cast<const FriendlyError*>(&error);
        return friendly ? friendly->user_message() : std::string(error.what());
    }

    Kind kind_;
};

} // namespace firmware
} // namespace podium

#endif // PODIUM_FIRMWARE_PARSING_FIRMWARE_PARSING_ERROR_H
