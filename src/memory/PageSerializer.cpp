#include <memory/PageSerializer.hpp>

#include <algorithm>
#include <cctype>
#include <sstream>

namespace PageSerializer {

std::string serialize(const std::vector<uint8_t>& data)
{
    static const char hexChars[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(data.size() * 2);
    for (uint8_t b : data)
    {
        out.push_back(hexChars[(b >> 4) & 0x0F]);
        out.push_back(hexChars[b & 0x0F]);
    }
    return out;
}

std::vector<uint8_t> deserialize(const std::string& content, size_t pageSize)
{
    std::vector<uint8_t> data(pageSize, 0);
    if (content.empty())
    {
        return data;
    }

    // Continuous 2-char hex encoding
    if (content.size() == pageSize * 2)
    {
        bool allHex = true;
        for (char c : content)
        {
            if (!std::isxdigit(static_cast<unsigned char>(c)))
            {
                allHex = false;
                break;
            }
        }
        if (allHex)
        {
            for (size_t i = 0; i < pageSize; ++i)
            {
                const std::string byteStr = content.substr(i * 2, 2);
                data[i] = static_cast<uint8_t>(std::stoul(byteStr, nullptr, 16));
            }
            return data;
        }
    }

    // Space-separated tokens fallback
    std::stringstream ss(content);
    std::string token;
    std::vector<std::string> tokens;
    while (ss >> token)
    {
        tokens.push_back(token);
    }
    if (tokens.size() == pageSize)
    {
        bool valid = true;
        std::vector<uint8_t> parsed(pageSize, 0);
        for (size_t i = 0; i < pageSize; ++i)
        {
            try
            {
                size_t idx = 0;
                unsigned long v = std::stoul(tokens[i], &idx, 16);
                if (idx != tokens[i].size() || v > 255)
                {
                    valid = false;
                    break;
                }
                parsed[i] = static_cast<uint8_t>(v);
            }
            catch (...)
            {
                valid = false;
                break;
            }
        }
        if (valid)
        {
            return parsed;
        }
    }

    // Raw bytes fallback
    const size_t copyLen = std::min(content.size(), pageSize);
    for (size_t i = 0; i < copyLen; ++i)
    {
        data[i] = static_cast<uint8_t>(content[i]);
    }
    return data;
}

} 