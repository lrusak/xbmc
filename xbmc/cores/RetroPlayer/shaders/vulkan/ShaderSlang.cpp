/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "ShaderSlang.h"

#include "utils/URIUtils.h"

#include <cstdlib>
#include <regex>
#include <sstream>
#include <string_view>

namespace KODI::SHADER::SLANG
{
namespace
{
//! \return the size and the alignment of a type in std140, or 0 for one that is not handled
std::pair<uint32_t, uint32_t> GetTypeLayout(std::string_view type)
{
  if (type == "float" || type == "int" || type == "uint")
    return {4, 4};
  if (type == "vec2" || type == "ivec2" || type == "uvec2")
    return {8, 8};
  if (type == "vec3" || type == "ivec3" || type == "uvec3")
    return {12, 16};
  if (type == "vec4" || type == "ivec4" || type == "uvec4")
    return {16, 16};
  if (type == "mat4")
    return {64, 16};
  return {0, 0};
}

std::string StripComments(const std::string& source)
{
  static const std::regex comments(R"(//[^\n]*|/\*[\s\S]*?\*/)");
  return std::regex_replace(source, comments, " ");
}

void ReadMembers(const std::string& body, Block& block)
{
  static const std::regex declaration(R"((?:\b(?:highp|mediump|lowp)\s+)?(\w+)\s+([^;]+);)");
  static const std::regex declarator(R"(\w+)");

  uint32_t offset = 0;
  for (std::sregex_iterator it(body.begin(), body.end(), declaration), end; it != end; ++it)
  {
    const auto [size, alignment] = GetTypeLayout((*it)[1].str());
    if (size == 0)
      continue;

    // one type can declare several members
    const std::string names = (*it)[2].str();
    for (std::sregex_iterator name(names.begin(), names.end(), declarator); name != end; ++name)
    {
      offset = (offset + alignment - 1) / alignment * alignment;
      block.members.push_back({name->str(), offset, size});
      offset += size;
    }
  }

  block.size = (offset + 15) / 16 * 16;
}
} // namespace

bool ExpandIncludes(const std::string& path,
                    const std::string& source,
                    const std::function<bool(const std::string&, std::string&)>& readFile,
                    std::string& expanded)
{
  static constexpr int MAX_DEPTH = 16;
  static const std::regex include(R"re(^\s*#\s*include\s+"([^"]+)"\s*$)re");

  std::function<bool(const std::string&, const std::string&, int)> expand =
      [&](const std::string& filePath, const std::string& text, int depth)
  {
    if (depth > MAX_DEPTH)
      return false;

    const std::string dir = URIUtils::GetDirectory(filePath);
    std::istringstream stream(text);
    for (std::string line; std::getline(stream, line);)
    {
      if (!line.empty() && line.back() == '\r')
        line.pop_back();

      std::smatch match;
      if (!std::regex_match(line, match, include))
      {
        expanded.append(line).append("\n");
        continue;
      }

      const std::string included =
          URIUtils::CanonicalizePath(URIUtils::AddFileToFolder(dir, match[1].str()));
      std::string content;
      if (!readFile(included, content) || !expand(included, content, depth + 1))
        return false;
    }
    return true;
  };

  expanded.clear();
  return expand(path, source, 0);
}

std::map<std::string, float> ParseParameterDefaults(const std::string& source)
{
  static const std::regex parameter(R"re(^\s*#pragma\s+parameter\s+(\w+)\s+"[^"]*"\s+(\S+))re");

  std::map<std::string, float> defaults;
  std::istringstream stream(source);
  for (std::string line; std::getline(stream, line);)
  {
    std::smatch match;
    if (!std::regex_search(line, match, parameter))
      continue;

    const std::string value = match[2].str();
    char* end{nullptr};
    const float initial = std::strtof(value.c_str(), &end);
    if (end != value.c_str())
      defaults.emplace(match[1].str(), initial);
  }
  return defaults;
}

bool SplitStages(const std::string& source, StageSources& stages)
{
  std::string common;
  std::string* current = &common;
  bool hasVertex = false;
  bool hasFragment = false;
  StageSources parts;

  std::istringstream stream(source);
  for (std::string line; std::getline(stream, line);)
  {
    if (line.starts_with("#pragma stage"))
    {
      if (line.find("vertex") != std::string::npos)
      {
        current = &parts.vertex;
        hasVertex = true;
      }
      else if (line.find("fragment") != std::string::npos)
      {
        current = &parts.fragment;
        hasFragment = true;
      }
      continue;
    }

    current->append(line).append("\n");
  }

  if (!hasVertex || !hasFragment)
    return false;

  stages.vertex = common + parts.vertex;
  stages.fragment = common + parts.fragment;
  return true;
}

Reflection Reflect(const std::string& source)
{
  Reflection reflection;
  const std::string text = StripComments(source);

  static const std::regex blockRegex(R"(layout\s*\(([^)]*)\)\s*uniform\s+\w+\s*\{([^}]*)\})");
  static const std::regex bindingRegex(R"(binding\s*=\s*(\d+))");
  for (std::sregex_iterator it(text.begin(), text.end(), blockRegex), end; it != end; ++it)
  {
    const std::string qualifiers = (*it)[1].str();
    Block* block = nullptr;
    if (qualifiers.find("push_constant") != std::string::npos)
      block = &reflection.pushConstants;
    else if (qualifiers.find("binding") != std::string::npos)
      block = &reflection.uniforms;
    if (block == nullptr || block->present)
      continue;

    block->present = true;
    if (std::smatch binding; std::regex_search(qualifiers, binding, bindingRegex))
      block->binding = static_cast<uint32_t>(std::stoul(binding[1].str()));
    ReadMembers((*it)[2].str(), *block);
  }

  static const std::regex samplerRegex(
      R"(layout\s*\([^)]*binding\s*=\s*(\d+)[^)]*\)\s*uniform\s+(?:(?:highp|mediump|lowp)\s+)?sampler2D\s+(\w+)\s*;)");
  for (std::sregex_iterator it(text.begin(), text.end(), samplerRegex), end; it != end; ++it)
    reflection.samplers.push_back({(*it)[2].str(), static_cast<uint32_t>(std::stoul((*it)[1]))});

  return reflection;
}

} // namespace KODI::SHADER::SLANG
