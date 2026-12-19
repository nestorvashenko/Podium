#ifndef PODIUM_EMULATOR_MEMORY_H
#define PODIUM_EMULATOR_MEMORY_H

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include <memory>
#include <stdexcept>
#include <algorithm>
#include <functional>
#include "platform/portable_os.h"

namespace podium {
namespace emulator {

//=============================================================================
// MemoryAccessError  (was MemoryAccessError.swift)
//=============================================================================

enum class TranslationFaultReason {
    SectionTranslation,
    PageTranslation,
    DomainFaultIsPage,
    DomainFaultSection,
    PermissionFaultIsPage,
    PermissionFaultSection,
};

/// Failure reading or writing guest memory. Thrown by MemoryBus methods.
class MemoryAccessError : public std::runtime_error {
public:
    enum class Kind {
        UnmappedAddress,
        OutOfBounds,
        Misaligned,
        TranslationFault,
    };

    MemoryAccessError(Kind kind, uint32_t address,
                      TranslationFaultReason reason = TranslationFaultReason::SectionTranslation,
                      bool is_write = false, int length = 0);

    Kind kind() const { return kind_; }
    uint32_t address() const { return address_; }
    TranslationFaultReason reason() const { return reason_; }
    bool is_write() const { return is_write_; }
    int length() const { return length_; }

private:
    Kind kind_;
    uint32_t address_;
    TranslationFaultReason reason_;
    bool is_write_;
    int length_;
};

//=============================================================================
// MMIODevice  (was MMIODevice.swift)
//=============================================================================

class MMIODevice {
public:
    virtual ~MMIODevice() {}
    virtual uint32_t read_register(uint32_t offset) = 0;
    virtual void write_register(uint32_t value, uint32_t offset) = 0;
};

//=============================================================================
// MemoryBus  (was MemoryBus.swift)
//=============================================================================

class MemoryBus {
public:
    virtual ~MemoryBus() {}

    virtual size_t length() const = 0;

    virtual uint8_t  read_byte(uint32_t address) = 0;
    virtual uint16_t read_word16(uint32_t address) = 0;
    virtual uint32_t read_word32(uint32_t address) = 0;

    virtual void write_byte(uint8_t value, uint32_t address) = 0;
    virtual void write_word16(uint16_t value, uint32_t address) = 0;
    virtual void write_word32(uint32_t value, uint32_t address) = 0;

    virtual void write_bytes(const uint8_t* bytes, size_t count, uint32_t address);
    virtual void read_bytes(uint8_t* out, size_t count, uint32_t address);

    struct FastPathRegion {
        uint8_t* pointer;
        uint32_t region_base_address;
        size_t region_length;
    };
    virtual FastPathRegion fast_path_region(uint32_t address);

    struct Window {
        bool valid;
        uint32_t first;
        uint64_t count;
    };
    virtual Window window() const { return { false, 0, 0 }; }

protected:
    static uint16_t read_le16(const uint8_t* p);
    static uint32_t read_le32(const uint8_t* p);
    static void write_le16(uint8_t* p, uint16_t value);
    static void write_le32(uint8_t* p, uint32_t value);
};

//=============================================================================
// FlatPhysicalMemory  (was FlatPhysicalMemory.swift)
//=============================================================================

class FlatPhysicalMemory : public MemoryBus {
public:
    FlatPhysicalMemory(size_t length, uint32_t base_address = 0);
    ~FlatPhysicalMemory();

    size_t length() const override { return length_; }
    Window window() const override;

    uint8_t read_byte(uint32_t address) override;
    uint16_t read_word16(uint32_t address) override;
    uint32_t read_word32(uint32_t address) override;

    void write_byte(uint8_t value, uint32_t address) override;
    void write_word16(uint16_t value, uint32_t address) override;
    void write_word32(uint32_t value, uint32_t address) override;

    void write_bytes(const uint8_t* bytes, size_t count, uint32_t address) override;
    void read_bytes(uint8_t* out, size_t count, uint32_t address) override;

    FastPathRegion fast_path_region(uint32_t address) override;

    void map_file(const std::string& path, uint32_t address, bool shared);
    void flush_shared_file_mappings();

private:
    size_t offset_for(uint32_t address, size_t width) const;

    uint32_t base_address_;
    size_t length_;
    uint8_t* pointer_;
    pthread_mutex_t mappings_lock_;

    struct SharedFileMapping {
        std::string path;
        int descriptor;
        size_t offset;
        size_t length;
    };
    std::vector<SharedFileMapping> shared_file_mappings_;
};

//=============================================================================
// MMIORegion  (was MMIORegion.swift)
//=============================================================================

class MMIORegion : public MemoryBus {
public:
    MMIORegion(MMIODevice* device, uint32_t base_address, uint32_t length);

    size_t length() const override { return length_; }
    Window window() const override;

    uint8_t read_byte(uint32_t address) override;
    uint16_t read_word16(uint32_t address) override;
    uint32_t read_word32(uint32_t address) override;

    void write_byte(uint8_t value, uint32_t address) override;
    void write_word16(uint16_t value, uint32_t address) override;
    void write_word32(uint32_t value, uint32_t address) override;

private:
    uint32_t offset_of(uint32_t address) const;
    void merge(uint32_t value, uint32_t width, uint32_t offset);

    MMIODevice* device_;
    uint32_t base_address_;
    size_t length_;
};

//=============================================================================
// SegmentedMemoryBus  (was SegmentedMemoryBus.swift)
//=============================================================================

class SegmentedMemoryBus : public MemoryBus {
public:
    explicit SegmentedMemoryBus(std::vector<std::shared_ptr<MemoryBus>> regions);
    ~SegmentedMemoryBus();

    void add_region(std::shared_ptr<MemoryBus> region);

    size_t length() const override;
    Window window() const override { return { false, 0, 0 }; }

    uint8_t read_byte(uint32_t address) override;
    uint16_t read_word16(uint32_t address) override;
    uint32_t read_word32(uint32_t address) override;

    void write_byte(uint8_t value, uint32_t address) override;
    void write_word16(uint16_t value, uint32_t address) override;
    void write_word32(uint32_t value, uint32_t address) override;

    void write_bytes(const uint8_t* bytes, size_t count, uint32_t address) override;
    void read_bytes(uint8_t* out, size_t count, uint32_t address) override;

    FastPathRegion fast_path_region(uint32_t address) override;

private:
    void rebuild_segments();
    int region_containing(uint32_t address) const;

    template <typename T>
    T dispatch(uint32_t address, std::function<T(MemoryBus*)> op) {
        int idx = region_containing(address);
        if (idx >= 0) {
            return op(regions_[idx].get());
        }
        if (!has_undeclared_regions_) {
            throw MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address);
        }
        MemoryAccessError last_err(MemoryAccessError::Kind::UnmappedAddress, address);
        for (size_t r = 0; r < regions_.size(); ++r) {
            auto w = regions_[r]->window();
            if (w.valid) continue;
            try {
                return op(regions_[r].get());
            } catch (const MemoryAccessError& e) {
                if (e.kind() == MemoryAccessError::Kind::UnmappedAddress) {
                    last_err = e;
                } else {
                    throw;
                }
            }
        }
        throw last_err;
    }

    std::vector<std::shared_ptr<MemoryBus>> regions_;
    std::vector<uint64_t> segment_starts_;
    std::vector<uint64_t> segment_ends_;
    std::vector<int> segment_regions_;
    bool has_undeclared_regions_;
};

} // namespace emulator
} // namespace podium

#endif // PODIUM_EMULATOR_MEMORY_H
