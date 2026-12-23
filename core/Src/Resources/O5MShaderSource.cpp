#include "Resources/O5MShaderSource.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {

bool tryReadFile(const std::string& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    out = buffer.str();
    return true;
}

bool fileExists(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return static_cast<bool>(in);
}

std::string dirName(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? std::string(".") : path.substr(0, slash);
}

std::string expandIncludes(const std::string& source,
                           const std::string& sourceDir,
                           const std::vector<std::string>& includeDirs,
                           std::vector<std::string>& includeStack,
                           uint32_t depth) {
    constexpr uint32_t kMaxIncludeDepth = 16;
    if (depth > kMaxIncludeDepth) {
        throw std::runtime_error("shader #include nested too deeply");
    }

    std::string out;
    size_t pos = 0;
    uint32_t lineNo = 0;

    while (pos < source.size()) {
        size_t eol = source.find('\n', pos);
        if (eol == std::string::npos) {
            eol = source.size();
        }
        const std::string line = source.substr(pos, eol - pos);
        pos = eol + 1;
        ++lineNo;

        bool isInclude = false;
        bool angled = false;
        std::string name;
        size_t p = line.find_first_not_of(" \t");
        if (p != std::string::npos && line[p] == '#') {
            p = line.find_first_not_of(" \t", p + 1);
            if (p != std::string::npos && line.compare(p, 7, "include") == 0) {
                p = line.find_first_not_of(" \t", p + 7);
                if (p != std::string::npos && (line[p] == '"' || line[p] == '<')) {
                    angled = (line[p] == '<');
                    const size_t close = line.find(angled ? '>' : '"', p + 1);
                    if (close == std::string::npos) {
                        throw std::runtime_error("malformed #include: " + line);
                    }
                    name = line.substr(p + 1, close - p - 1);
                    isInclude = true;
                }
            }
        }

        if (!isInclude) {
            out += line;
            out += '\n';
            continue;
        }

        std::string resolved;
        bool found = false;
        if (!angled) {
            const std::string candidate = sourceDir + "/" + name;
            if (fileExists(candidate)) {
                resolved = candidate;
                found = true;
            }
        }
        if (!found) {
            for (const std::string& dir : includeDirs) {
                const std::string candidate = dir + "/" + name;
                if (fileExists(candidate)) {
                    resolved = candidate;
                    found = true;
                    break;
                }
            }
        }
        if (!found) {
            throw std::runtime_error("shader #include not found: \"" + name +
                                     "\" (from " + sourceDir + ", line " +
                                     std::to_string(lineNo) + ")");
        }

        if (std::find(includeStack.begin(), includeStack.end(), resolved) !=
            includeStack.end()) {
            throw std::runtime_error("circular shader #include: " + resolved);
        }

        includeStack.push_back(resolved);
        out += "#line 1\n";
        out += expandIncludes(O5MReadTextFile(resolved), dirName(resolved),
                              includeDirs, includeStack, depth + 1);
        includeStack.pop_back();
        out += "#line " + std::to_string(lineNo + 1) + "\n";
    }

    return out;
}

} // namespace

std::string O5MReadTextFile(const std::string& path) {
    std::string out;
    if (!tryReadFile(path, out)) {
        throw std::runtime_error("cannot open shader file: " + path);
    }
    return out;
}

std::string O5MReadShaderSource(const std::string& path,
                                const std::string& shaderRoot) {
    std::vector<std::string> includeStack;
    return expandIncludes(O5MReadTextFile(path), dirName(path), { shaderRoot },
                          includeStack, 0);
}
