#ifndef O5M_SHADER_SOURCE_H
#define O5M_SHADER_SOURCE_H

#include <string>

// Reads a UTF-8 text file, throwing if it cannot be opened.
std::string O5MReadTextFile(const std::string& path);

// Reads a GLSL file and expands its `#include "..."` lines: relative to the
// including file first, then to shaderRoot. Throws on missing/cyclic includes.
std::string O5MReadShaderSource(const std::string& path,
                                const std::string& shaderRoot);

#endif // O5M_SHADER_SOURCE_H
