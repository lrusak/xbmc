/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace KODI::SHADER::SLANG
{
//! \brief The vertex and fragment stage of a slang pass
struct StageSources
{
  std::string vertex;
  std::string fragment;
};

//! \brief A member of the uniform or the push constant block
struct BlockMember
{
  std::string name;
  uint32_t offset{0};
  uint32_t size{0};
};

struct Block
{
  bool present{false};
  uint32_t binding{0};
  uint32_t size{0};
  std::vector<BlockMember> members;
};

struct Sampler
{
  std::string name;
  uint32_t binding{0};
};

//! \brief What a pass declares, which the values of the pass are matched to by name
struct Reflection
{
  Block uniforms; //!< layout(std140, set = 0, binding = N) uniform
  Block pushConstants; //!< layout(push_constant) uniform
  std::vector<Sampler> samplers;
};

/*!
 * \brief Replace the `#include "file"` lines with the content of the file
 * \details A pass can have its stages in an included file, so this is done before splitting.
 * \param source the text of the file at path
 * \param path the path of the file, which relative includes are resolved against
 * \param readFile reads a file to a string, returns false if it can't
 * \return false if an include can't be read or they are nested too deep
 */
bool ExpandIncludes(const std::string& path,
                    const std::string& source,
                    const std::function<bool(const std::string&, std::string&)>& readFile,
                    std::string& expanded);

/*!
 * \brief Read the initial values of the `#pragma parameter` lines
 * \param source the source with its includes expanded, as the parameters can be declared there
 */
std::map<std::string, float> ParseParameterDefaults(const std::string& source);

/*!
 * \brief Split a slang pass at its `#pragma stage` lines
 * \details What is before the first one, like the version, the blocks and the parameters, is
 * in both stages. The pragma lines themselves are dropped.
 * \return false if there is not one of each stage
 */
bool SplitStages(const std::string& source, StageSources& stages);

/*!
 * \brief Read the blocks and the samplers a pass declares
 * \details The offsets follow std140, which is also what the push constants of these types use.
 */
Reflection Reflect(const std::string& source);

} // namespace KODI::SHADER::SLANG
