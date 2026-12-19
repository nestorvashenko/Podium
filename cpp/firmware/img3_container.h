#ifndef PODIUM_FIRMWARE_IMG3_CONTAINER_H
#define PODIUM_FIRMWARE_IMG3_CONTAINER_H

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace podium { namespace firmware {

class IMG3Error : public std::runtime_error {
public:
    enum class Kind { NotIMG3, Truncated, MissingDataTag };
    explicit IMG3Error(Kind kind);
    Kind kind() const { return kind_; }
private:
    Kind kind_;
};

struct IMG3Container {
    std::string identifier;
    bool is_encrypted;
    std::vector<uint8_t> payload;
    uint32_t declared_data_length;

    explicit IMG3Container(const std::vector<uint8_t>& data);
};

} }
#endif
