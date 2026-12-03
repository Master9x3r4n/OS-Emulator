#include <utils/Input.hpp>

#include <cctype>

std::vector<std::string> getInput() {
    std::string line;
    std::vector<std::string> buffer;

    std::cout << "root:\\>";
    if (std::getline(std::cin, line)) {
        size_t i = 0;
        while (i < line.size()) {
            while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i]))) {
                ++i;
            }
            if (i >= line.size()) {
                break;
            }

            std::string token;
            bool inQuotes = false;
            while (i < line.size()) {
                const char c = line[i];
                if (inQuotes) {
                    if (c == '\\' && i + 1 < line.size() && line[i + 1] == '"') {
                        token.push_back('"');
                        i += 2;
                    } else if (c == '"') {
                        inQuotes = false;
                        ++i;
                    } else {
                        token.push_back(c);
                        ++i;
                    }
                } else {
                    if (std::isspace(static_cast<unsigned char>(c))) {
                        break;
                    } else if (c == '"') {
                        inQuotes = true;
                        ++i;
                    } else {
                        token.push_back(c);
                        ++i;
                    }
                }
            }

            buffer.push_back(std::move(token));
        }
    }

    if (buffer.empty()) {
        buffer.push_back("");
    }

    return buffer;
}