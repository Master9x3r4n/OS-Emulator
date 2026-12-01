#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace PageSerializer {

std::string serialize(const std::vector<uint8_t>& data);
std::vector<uint8_t> deserialize(const std::string& content, size_t pageSize);

} 