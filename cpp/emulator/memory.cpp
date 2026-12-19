#include "memory.h"

#include <cstring>
#include <cerrno>
#include <cstdio>
#include "platform/portable_os.h"

#ifndef PODIUM_ON_WINDOWS
static const int PODIUM_MAP_ANON = MAP_ANON;
#define PODIUM_MMAP_FIXED MAP_FIXED
#define PODIUM_MSYNC_SYNC MS_SYNC
#endif

namespace podium {
namespace emulator {

//=============================================================================
// MemoryAccessError
//=============================================================================

namespace {
const char* kind_string(MemoryAccessError::Kind k) {
    switch (k) {
        case MemoryAccessError::Kind::UnmappedAddress: return "unmapped address";
        case MemoryAccessError::Kind::OutOfBounds:     return "out of bounds";
        case MemoryAccessError::Kind::Misaligned:        return "misaligned";
        case MemoryAccessError::Kind::TranslationFault:  return "translation fault";
    }
    return "unknown";
}
} // namespace

MemoryAccessError::MemoryAccessError(Kind kind, uint32_t address,
                                     TranslationFaultReason reason,
                                     bool is_write, int length)
    : std::runtime_error(std::string(kind_string(kind)) + " at 0x" +
                         std::to_string(address)),
      kind_(kind), address_(address), reason_(reason),
      is_write_(is_write), length_(length) {}

//=============================================================================
// MemoryBus helpers
//=============================================================================

uint16_t MemoryBus::read_le16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t MemoryBus::read_le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0])
         | (static_cast<uint32_t>(p[1]) << 8)
         | (static_cast<uint32_t>(p[2]) << 16)
         | (static_cast<uint32_t>(p[3]) << 24);
}

void MemoryBus::write_le16(uint8_t* p, uint16_t value) {
    p[0] = static_cast<uint8_t>( value        & 0xFF);
    p[1] = static_cast<uint8_t>((value >> 8)  & 0xFF);
}

void MemoryBus::write_le32(uint8_t* p, uint32_t value) {
    p[0] = static_cast<uint8_t>( value        & 0xFF);
    p[1] = static_cast<uint8_t>((value >> 8)  & 0xFF);
    p[2] = static_cast<uint8_t>((value >> 16) & 0xFF);
    p[3] = static_cast<uint8_t>((value >> 24) & 0xFF);
}

void MemoryBus::write_bytes(const uint8_t* bytes, size_t count, uint32_t address) {
    for (size_t i = 0; i < count; ++i) {
        write_byte(bytes[i], address + static_cast<uint32_t>(i));
    }
}

void MemoryBus::read_bytes(uint8_t* out, size_t count, uint32_t address) {
    for (size_t i = 0; i < count; ++i) {
        out[i] = read_byte(address + static_cast<uint32_t>(i));
    }
}

MemoryBus::FastPathRegion MemoryBus::fast_path_region(uint32_t /*address*/) {
    FastPathRegion r = { nullptr, 0, 0 };
    return r;
}

//=============================================================================
// FlatPhysicalMemory
//=============================================================================

FlatPhysicalMemory::FlatPhysicalMemory(size_t length, uint32_t base_address)
    : base_address_(base_address), length_(length), pointer_(nullptr) {
    pthread_mutex_init(&mappings_lock_, nullptr);

    if (length == 0) {
        pthread_mutex_destroy(&mappings_lock_);
        throw MemoryAccessError(MemoryAccessError::Kind::OutOfBounds, 0);
    }

    void* mapped = nullptr;
#if defined(PODIUM_ON_WINDOWS) && PODIUM_ON_WINDOWS
    mapped = win32::mmap_any(length);
#else
    mapped = ::mmap(nullptr, length, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (mapped == MAP_FAILED) mapped = nullptr;
#endif
    if (mapped == nullptr) {
        pthread_mutex_destroy(&mappings_lock_);
        throw std::runtime_error("couldn't reserve guest memory");
    }
    pointer_ = static_cast<uint8_t*>(mapped);
}

FlatPhysicalMemory::~FlatPhysicalMemory() {
    if (pointer_) {
#if defined(PODIUM_ON_WINDOWS) && PODIUM_ON_WINDOWS
        win32::munmap_any(pointer_, length_);
#else
        ::munmap(pointer_, length_);
#endif
    }
    for (auto& m : shared_file_mappings_) {
        ::close(m.descriptor);
    }
    pthread_mutex_destroy(&mappings_lock_);
}

FlatPhysicalMemory::Window FlatPhysicalMemory::window() const {
    Window w;
    w.valid = true;
    w.first = base_address_;
    w.count = static_cast<uint64_t>(length_);
    return w;
}

size_t FlatPhysicalMemory::offset_for(uint32_t address, size_t width) const {
    if (address < base_address_) {
        throw MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address);
    }
    uint64_t relative = static_cast<uint64_t>(address - base_address_);
    if (relative >= static_cast<uint64_t>(length_)) {
        throw MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address);
    }
    if (relative + static_cast<uint64_t>(width) > static_cast<uint64_t>(length_)) {
        throw MemoryAccessError(MemoryAccessError::Kind::OutOfBounds, address,
                                TranslationFaultReason::SectionTranslation, false, static_cast<int>(width));
    }
    return static_cast<size_t>(relative);
}

uint8_t FlatPhysicalMemory::read_byte(uint32_t address) {
    return pointer_[offset_for(address, 1)];
}

uint16_t FlatPhysicalMemory::read_word16(uint32_t address) {
    return read_le16(pointer_ + offset_for(address, 2));
}

uint32_t FlatPhysicalMemory::read_word32(uint32_t address) {
    return read_le32(pointer_ + offset_for(address, 4));
}

void FlatPhysicalMemory::write_byte(uint8_t value, uint32_t address) {
    pointer_[offset_for(address, 1)] = value;
}

void FlatPhysicalMemory::write_word16(uint16_t value, uint32_t address) {
    write_le16(pointer_ + offset_for(address, 2), value);
}

void FlatPhysicalMemory::write_word32(uint32_t value, uint32_t address) {
    write_le32(pointer_ + offset_for(address, 4), value);
}

void FlatPhysicalMemory::write_bytes(const uint8_t* bytes, size_t count, uint32_t address) {
    if (count == 0) return;
    size_t index = offset_for(address, count);
    std::memcpy(pointer_ + index, bytes, count);
}

void FlatPhysicalMemory::read_bytes(uint8_t* out, size_t count, uint32_t address) {
    if (count == 0) return;
    size_t index = offset_for(address, count);
    std::memcpy(out, pointer_ + index, count);
}

FlatPhysicalMemory::FastPathRegion FlatPhysicalMemory::fast_path_region(uint32_t address) {
    if (address < base_address_) return { nullptr, 0, 0 };
    uint64_t relative = static_cast<uint64_t>(address - base_address_);
    if (relative >= static_cast<uint64_t>(length_)) return { nullptr, 0, 0 };
    FastPathRegion r;
    r.pointer = pointer_ + static_cast<size_t>(relative);
    r.region_base_address = base_address_;
    r.region_length = length_;
    return r;
}

void FlatPhysicalMemory::map_file(const std::string& path, uint32_t address, bool shared) {
    long page_size;
#if defined(PODIUM_ON_WINDOWS) && PODIUM_ON_WINDOWS
    SYSTEM_INFO system_info;
    GetSystemInfo(&system_info);
    page_size = static_cast<long>(system_info.dwPageSize);
#else
    page_size = ::getpagesize();
#endif
    if (address < base_address_ ||
        static_cast<uint64_t>(address - base_address_) % static_cast<uint64_t>(page_size) != 0) {
        throw MemoryAccessError(MemoryAccessError::Kind::Misaligned, address);
    }

    int fd = ::open(path.c_str(), shared ? O_RDWR : O_RDONLY);
    if (fd < 0) {
        throw MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address);
    }

    struct stat info;
    if (::fstat(fd, &info) != 0) {
        ::close(fd);
        throw MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address);
    }
    size_t size = static_cast<size_t>(info.st_size);
    size_t offset = static_cast<size_t>(address - base_address_);

    if (size == 0 || offset + size > length_) {
        ::close(fd);
        throw MemoryAccessError(MemoryAccessError::Kind::OutOfBounds, address,
                                TranslationFaultReason::SectionTranslation, false, static_cast<int>(size));
    }

    void* target = nullptr;
#if defined(PODIUM_ON_WINDOWS) && PODIUM_ON_WINDOWS
    target = win32::mmap_fixed(pointer_ + offset, size);
#else
    target = ::mmap(pointer_ + offset, size, PROT_READ | PROT_WRITE,
                    (shared ? MAP_SHARED : MAP_PRIVATE) | MAP_FIXED, fd, 0);
    if (target == MAP_FAILED) target = nullptr;
#endif
    if (target == nullptr) {
        ::close(fd);
        throw std::runtime_error("mmap failed");
    }

    if (shared) {
        pthread_mutex_lock(&mappings_lock_);
        SharedFileMapping m;
        m.path = path;
        m.descriptor = fd;
        m.offset = offset;
        m.length = size;
        shared_file_mappings_.push_back(m);
        pthread_mutex_unlock(&mappings_lock_);
    } else {
        ::close(fd);
    }
}

void FlatPhysicalMemory::flush_shared_file_mappings() {
    pthread_mutex_lock(&mappings_lock_);
    std::vector<SharedFileMapping> mappings = shared_file_mappings_;
    pthread_mutex_unlock(&mappings_lock_);

    for (auto& m : mappings) {
#if defined(PODIUM_ON_WINDOWS) && PODIUM_ON_WINDOWS
        win32::msync_all(pointer_ + m.offset, m.length);
        win32::fsync_fd(m.descriptor);
#else
        if (::msync(pointer_ + m.offset, m.length, MS_SYNC) != 0) {
            throw MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, 0);
        }
        if (::fsync(m.descriptor) != 0) {
            throw MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, 0);
        }
#endif
    }
}

//=============================================================================
// MMIORegion
//=============================================================================

MMIORegion::MMIORegion(MMIODevice* device, uint32_t base_address, uint32_t length)
    : device_(device), base_address_(base_address), length_(static_cast<size_t>(length)) {}

MMIORegion::Window MMIORegion::window() const {
    Window w;
    w.valid = true;
    w.first = base_address_;
    w.count = static_cast<uint64_t>(length_);
    return w;
}

uint32_t MMIORegion::offset_of(uint32_t address) const {
    if (address < base_address_ ||
        static_cast<uint64_t>(address - base_address_) >= static_cast<uint64_t>(length_)) {
        throw MemoryAccessError(MemoryAccessError::Kind::UnmappedAddress, address);
    }
    return address - base_address_;
}

uint32_t MMIORegion::read_word32(uint32_t address) {
    uint32_t offset = offset_of(address);
    uint32_t aligned = device_->read_register(offset & ~3u);
    return (offset & 3u) == 0 ? aligned : aligned >> ((offset & 3u) * 8);
}

uint16_t MMIORegion::read_word16(uint32_t address) {
    uint32_t offset = offset_of(address);
    return static_cast<uint16_t>(device_->read_register(offset & ~3u) >> ((offset & 3u) * 8));
}

uint8_t MMIORegion::read_byte(uint32_t address) {
    uint32_t offset = offset_of(address);
    return static_cast<uint8_t>(device_->read_register(offset & ~3u) >> ((offset & 3u) * 8));
}

void MMIORegion::write_word32(uint32_t value, uint32_t address) {
    uint32_t offset = offset_of(address);
    if ((offset & 3u) == 0) {
        device_->write_register(value, offset);
    } else {
        merge(value, 32, offset);
    }
}

void MMIORegion::write_word16(uint16_t value, uint32_t address) {
    merge(static_cast<uint32_t>(value), 16, offset_of(address));
}

void MMIORegion::write_byte(uint8_t value, uint32_t address) {
    merge(static_cast<uint32_t>(value), 8, offset_of(address));
}

void MMIORegion::merge(uint32_t value, uint32_t width, uint32_t offset) {
    uint32_t shift = (offset & 3u) * 8;
    uint32_t mask = (width == 32 ? 0xFFFFFFFFu : ((1u << width) - 1u)) << shift;
    uint32_t current = device_->read_register(offset & ~3u);
    device_->write_register((current & ~mask) | ((value << shift) & mask), offset & ~3u);
}

//=============================================================================
// SegmentedMemoryBus
//=============================================================================

SegmentedMemoryBus::SegmentedMemoryBus(
    std::vector<std::shared_ptr<MemoryBus>> regions)
    : regions_(std::move(regions)),
      has_undeclared_regions_(false) {
    if (regions_.empty()) {
        throw std::runtime_error("SegmentedMemoryBus needs at least one region");
    }
    rebuild_segments();
}

SegmentedMemoryBus::~SegmentedMemoryBus() {}

void SegmentedMemoryBus::add_region(std::shared_ptr<MemoryBus> region) {
    regions_.push_back(std::move(region));
    rebuild_segments();
}

size_t SegmentedMemoryBus::length() const {
    size_t total = 0;
    for (auto& r : regions_) total += r->length();
    return total;
}

void SegmentedMemoryBus::rebuild_segments() {
    has_undeclared_regions_ = false;
    for (auto& r : regions_) {
        if (!r->window().valid) { has_undeclared_regions_ = true; break; }
    }

    std::vector<uint64_t> boundaries;
    for (auto& r : regions_) {
        auto w = r->window();
        if (!w.valid) continue;
        boundaries.push_back(static_cast<uint64_t>(w.first));
        boundaries.push_back(static_cast<uint64_t>(w.first) + w.count);
    }
    std::sort(boundaries.begin(), boundaries.end());
    boundaries.erase(std::unique(boundaries.begin(), boundaries.end()), boundaries.end());

    segment_starts_.clear();
    segment_ends_.clear();
    segment_regions_.clear();

    for (size_t i = 0; i + 1 < boundaries.size(); ++i) {
        uint64_t low = boundaries[i];
        uint64_t high = boundaries[i + 1];

        int owner = -1;
        for (size_t r = 0; r < regions_.size(); ++r) {
            auto w = regions_[r]->window();
            if (!w.valid) continue;
            uint64_t r_first = static_cast<uint64_t>(w.first);
            uint64_t r_last = r_first + w.count;
            if (r_first <= low && high <= r_last) {
                owner = static_cast<int>(r);
                break;
            }
        }
        if (owner < 0) continue;

        if (!segment_regions_.empty() && segment_regions_.back() == owner &&
            segment_ends_.back() == low) {
            segment_ends_.back() = high;
        } else {
            segment_starts_.push_back(low);
            segment_ends_.push_back(high);
            segment_regions_.push_back(owner);
        }
    }
}

int SegmentedMemoryBus::region_containing(uint32_t address) const {
    uint64_t a = static_cast<uint64_t>(address);
    int low = 0, high = static_cast<int>(segment_starts_.size()) - 1;
    while (low <= high) {
        int mid = (low + high) / 2;
        if (a < segment_starts_[mid]) {
            high = mid - 1;
        } else if (a >= segment_ends_[mid]) {
            low = mid + 1;
        } else {
            return segment_regions_[mid];
        }
    }
    return -1;
}

uint8_t SegmentedMemoryBus::read_byte(uint32_t address) {
    return dispatch<uint8_t>(address, [address](MemoryBus* r) {
        return r->read_byte(address);
    });
}

uint16_t SegmentedMemoryBus::read_word16(uint32_t address) {
    return dispatch<uint16_t>(address, [address](MemoryBus* r) {
        return r->read_word16(address);
    });
}

uint32_t SegmentedMemoryBus::read_word32(uint32_t address) {
    return dispatch<uint32_t>(address, [address](MemoryBus* r) {
        return r->read_word32(address);
    });
}

void SegmentedMemoryBus::write_byte(uint8_t value, uint32_t address) {
    dispatch<void>(address, [value, address](MemoryBus* r) {
        r->write_byte(value, address);
    });
}

void SegmentedMemoryBus::write_word16(uint16_t value, uint32_t address) {
    dispatch<void>(address, [value, address](MemoryBus* r) {
        r->write_word16(value, address);
    });
}

void SegmentedMemoryBus::write_word32(uint32_t value, uint32_t address) {
    dispatch<void>(address, [value, address](MemoryBus* r) {
        r->write_word32(value, address);
    });
}

void SegmentedMemoryBus::write_bytes(const uint8_t* bytes, size_t count, uint32_t address) {
    dispatch<void>(address, [bytes, count, address](MemoryBus* r) {
        r->write_bytes(bytes, count, address);
    });
}

void SegmentedMemoryBus::read_bytes(uint8_t* out, size_t count, uint32_t address) {
    dispatch<void>(address, [out, count, address](MemoryBus* r) {
        r->read_bytes(out, count, address);
    });
}

SegmentedMemoryBus::FastPathRegion SegmentedMemoryBus::fast_path_region(uint32_t address) {
    for (auto& r : regions_) {
        auto fp = r->fast_path_region(address);
        if (fp.pointer != nullptr) return fp;
    }
    return { nullptr, 0, 0 };
}

} // namespace emulator
} // namespace podium
