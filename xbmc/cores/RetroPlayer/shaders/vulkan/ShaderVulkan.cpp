/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "ShaderVulkan.h"

#include "ServiceBroker.h"
#include "ShaderLutVulkan.h"
#include "filesystem/File.h"
#include "guilib/Texture.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "rendering/vulkan/VertexBuffer.h"
#include "rendering/vulkan/VulkanResources.h"
#include "rendering/vulkan/VulkanShaderCompiler.h"
#include "utils/log.h"

#include <algorithm>
#include <cstring>

#include <glm/glm.hpp>

using namespace KODI;
using namespace KODI::SHADER;
using namespace KODI::RENDERING::VULKAN;

namespace
{
constexpr vk::ShaderStageFlags BOTH_STAGES =
    vk::ShaderStageFlagBits::eVertex | vk::ShaderStageFlagBits::eFragment;
// the guaranteed minimum of the device
constexpr uint32_t MAX_PUSH_CONSTANTS = 128;

bool StartsWithNumber(const std::string& name, std::string_view prefix, unsigned int& number)
{
  if (!name.starts_with(prefix) || name.size() == prefix.size())
    return false;

  const std::string digits = name.substr(prefix.size());
  if (!std::ranges::all_of(digits, [](unsigned char c) { return std::isdigit(c); }))
    return false;

  number = static_cast<unsigned int>(std::stoul(digits));
  return true;
}
} // namespace

CShaderVulkan::CShaderVulkan()
  : m_device(&static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem())->GetDevice())
{
}

CShaderVulkan::~CShaderVulkan()
{
  // the frames in flight can still use the pipelines and the descriptors
  if (m_pipelineLayout)
    m_device->WaitIdle();
}

bool CShaderVulkan::Create(unsigned int passIdx,
                           std::string passAlias,
                           std::string shaderPath,
                           std::string shaderSource,
                           ShaderParameterMap shaderParameters,
                           std::vector<std::shared_ptr<IShaderLut>> luts,
                           unsigned int frameCountMod)
{
  m_passIdx = passIdx;
  m_alias = std::move(passAlias);
  m_path = std::move(shaderPath);
  m_parameters = std::move(shaderParameters);
  m_luts = std::move(luts);
  m_frameCountMod = frameCountMod;

  const auto readFile = [](const std::string& file, std::string& content)
  {
    std::vector<uint8_t> data;
    if (XFILE::CFile{}.LoadFile(file, data) <= 0)
      return false;
    content.assign(data.begin(), data.end());
    return true;
  };

  std::string expanded;
  if (!SLANG::ExpandIncludes(m_path, shaderSource, readFile, expanded))
  {
    CLog::LogF(LOGERROR, "cannot read the includes of pass {} of {}", m_passIdx, m_path);
    return false;
  }

  // the add-on only reads the parameters that the file declares itself, not its includes
  for (const auto& [name, initial] : SLANG::ParseParameterDefaults(expanded))
    m_parameters.try_emplace(name, initial);

  SLANG::StageSources stages;
  if (!SLANG::SplitStages(expanded, stages))
  {
    CLog::LogF(LOGERROR,
               "pass {} of {} is not a slang shader: it needs a vertex and a fragment stage",
               m_passIdx, m_path);
    return false;
  }

  auto& compiler = m_device->GetShaderCompiler();
  const auto vertex =
      compiler.CompileSource(stages.vertex, m_path, vk::ShaderStageFlagBits::eVertex);
  const auto fragment =
      compiler.CompileSource(stages.fragment, m_path, vk::ShaderStageFlagBits::eFragment);
  if (vertex.empty() || fragment.empty())
    return false;

  const std::string fragmentText =
      compiler.PreprocessSource(stages.fragment, m_path, vk::ShaderStageFlagBits::eFragment);
  const std::string vertexText =
      compiler.PreprocessSource(stages.vertex, m_path, vk::ShaderStageFlagBits::eVertex);
  if (fragmentText.empty() || vertexText.empty())
    return false;

  m_reflection = SLANG::Reflect(fragmentText);
  const SLANG::Reflection vertexReflection = SLANG::Reflect(vertexText);
  if (!m_reflection.uniforms.present)
    m_reflection.uniforms = vertexReflection.uniforms;
  if (!m_reflection.pushConstants.present)
    m_reflection.pushConstants = vertexReflection.pushConstants;
  if (m_reflection.pushConstants.size > MAX_PUSH_CONSTANTS)
  {
    CLog::LogF(LOGERROR, "pass {} of {} has {} bytes of push constants", m_passIdx, m_path,
               m_reflection.pushConstants.size);
    return false;
  }

  try
  {
    auto& device = m_device->GetDevice();
    m_vertexModule = std::make_unique<vk::raii::ShaderModule>(
        device, vk::ShaderModuleCreateInfo({}, vertex.size() * sizeof(uint32_t), vertex.data()));
    m_fragmentModule = std::make_unique<vk::raii::ShaderModule>(
        device,
        vk::ShaderModuleCreateInfo({}, fragment.size() * sizeof(uint32_t), fragment.data()));

    if (!CreateLayouts())
      return false;

    auto& resources = m_device->GetResources();
    std::tie(m_indexBuffer, m_indexMemory) = resources.CreateUniqueIndexBuffer(6);
    resources.UpdateIndexBuffer(*m_indexMemory, {0, 1, 2, 2, 3, 0});
  }
  catch (const vk::SystemError& err)
  {
    CLog::LogF(LOGERROR, "cannot create pass {} of {}: {}", m_passIdx, m_path, err.what());
    return false;
  }

  return true;
}

bool CShaderVulkan::CreateLayouts()
{
  auto& device = m_device->GetDevice();

  std::vector<vk::DescriptorSetLayoutBinding> bindings;
  if (m_reflection.uniforms.present)
    bindings.emplace_back(m_reflection.uniforms.binding, vk::DescriptorType::eUniformBuffer, 1,
                          BOTH_STAGES);
  for (const SLANG::Sampler& sampler : m_reflection.samplers)
    bindings.emplace_back(sampler.binding, vk::DescriptorType::eCombinedImageSampler, 1,
                          BOTH_STAGES);

  m_setLayout = std::make_unique<vk::raii::DescriptorSetLayout>(
      device, vk::DescriptorSetLayoutCreateInfo({}, bindings));

  vk::PipelineLayoutCreateInfo layoutInfo;
  layoutInfo.setSetLayouts(**m_setLayout);
  vk::PushConstantRange pushRange(BOTH_STAGES, 0, m_reflection.pushConstants.size);
  if (m_reflection.pushConstants.present)
    layoutInfo.setPushConstantRanges(pushRange);
  m_pipelineLayout = std::make_unique<vk::raii::PipelineLayout>(device, layoutInfo);

  return true;
}

void CShaderVulkan::SetSampling(FilterType filter, WrapType wrap)
{
  m_sampler = CreateShaderSampler(filter, wrap);
}

void CShaderVulkan::SetSizes(const float2& nextSize,
                             const float2& prevSize,
                             const float2& /*prevTextureSize*/)
{
  m_outputSize = nextSize;
  if (prevSize.x > 0 && prevSize.y > 0)
    m_inputSize = prevSize;
}

bool CShaderVulkan::PrepareParameters(
    IShaderTexture& sourceTexture,
    const std::vector<std::unique_ptr<IShaderTexture>>& pShaderTextures,
    const std::vector<std::unique_ptr<IShader>>& pShaders,
    uint64_t frameCount)
{
  m_original = static_cast<const IShaderImageVulkan*>(&sourceTexture);

  m_passOutputs.clear();
  for (unsigned int i = 0; i < m_passIdx && i < pShaderTextures.size(); i++)
    m_passOutputs.emplace_back(static_cast<const IShaderImageVulkan*>(pShaderTextures[i].get()));

  m_passes.clear();
  for (const auto& shader : pShaders)
    m_passes.emplace_back(static_cast<const CShaderVulkan*>(shader.get()));

  m_originalSize = m_passes.front()->m_inputSize;
  m_finalSize = m_passes.back()->m_outputSize;
  m_frameCount = m_frameCountMod != 0 ? frameCount % m_frameCountMod : frameCount;
  return true;
}

void CShaderVulkan::SetSize(float* value, const float2& size)
{
  value[0] = size.x;
  value[1] = size.y;
  value[2] = size.x > 0 ? 1.0f / size.x : 0.0f;
  value[3] = size.y > 0 ? 1.0f / size.y : 0.0f;
}

bool CShaderVulkan::GetValue(const std::string& name, float* value, uint32_t& size) const
{
  size = 16;
  unsigned int number{0};

  if (name == "MVP")
  {
    // the quad is 0..1 and the framebuffer is -1..1
    const glm::mat4 mvp(2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f,
                        -1.0f, -1.0f, 0.0f, 1.0f);
    std::memcpy(value, &mvp[0][0], sizeof(mvp));
    size = 64;
    return true;
  }
  if (name == "SourceSize")
  {
    SetSize(value, m_inputSize);
    return true;
  }
  if (name == "OutputSize")
  {
    SetSize(value, m_outputSize);
    return true;
  }
  if (name == "OriginalSize" || name.starts_with("OriginalHistorySize"))
  {
    SetSize(value, m_originalSize);
    return true;
  }
  if (name == "FinalViewportSize")
  {
    SetSize(value, m_finalSize);
    return true;
  }
  if (name == "FrameCount")
  {
    const auto count = static_cast<uint32_t>(m_frameCount);
    std::memcpy(value, &count, sizeof(count));
    size = 4;
    return true;
  }
  if (name == "FrameDirection")
  {
    const int32_t direction = 1;
    std::memcpy(value, &direction, sizeof(direction));
    size = 4;
    return true;
  }
  if (StartsWithNumber(name, "PassOutputSize", number) && number < m_passes.size())
  {
    SetSize(value, m_passes[number]->m_outputSize);
    return true;
  }

  if (name.ends_with("Size") && name.size() > 4)
  {
    const std::string id = name.substr(0, name.size() - 4);
    for (const auto& lut : m_luts)
    {
      if (lut->GetID() != id)
        continue;
      if (CTexture* texture = lut->GetTexture())
        SetSize(value, float2(texture->GetWidth(), texture->GetHeight()));
      return true;
    }
    for (unsigned int i = 0; i < m_passIdx && i < m_passes.size(); i++)
    {
      if (!m_passes[i]->m_alias.empty() && m_passes[i]->m_alias == id)
      {
        SetSize(value, m_passes[i]->m_outputSize);
        return true;
      }
    }
  }

  if (const auto it = m_parameters.find(name); it != m_parameters.end())
  {
    value[0] = it->second;
    size = 4;
    return true;
  }

  return false;
}

void CShaderVulkan::FillBlock(const SLANG::Block& block, std::vector<uint8_t>& data) const
{
  data.assign(block.size, 0);

  for (const SLANG::BlockMember& member : block.members)
  {
    float value[16] = {};
    uint32_t size{0};
    if (GetValue(member.name, value, size))
      std::memcpy(data.data() + member.offset, value, std::min(size, member.size));
    else if (m_warned.insert(member.name).second)
      CLog::LogF(LOGDEBUG, "pass {} of {}: no value for {}", m_passIdx, m_path, member.name);
  }
}

bool CShaderVulkan::Resolve(const std::string& name,
                            vk::ImageView& view,
                            vk::Sampler& sampler,
                            uint32_t fb)
{
  sampler = GetSampler();
  unsigned int number{0};

  for (const auto& lut : m_luts)
  {
    if (lut->GetID() == name)
    {
      auto& vulkanLut = static_cast<CShaderLutVulkan&>(*lut);
      view = vulkanLut.GetView();
      sampler = vulkanLut.GetSampler();
      return view != vk::ImageView{};
    }
  }

  if (name == "Source")
  {
    const IShaderImageVulkan* source = m_passIdx == 0 ? m_original : m_passOutputs.back();
    view = source->GetView(fb);
    return true;
  }
  if (name == "Original" || name.starts_with("OriginalHistory"))
  {
    view = m_original->GetView(fb);
    return true;
  }
  if (StartsWithNumber(name, "PassOutput", number) && number < m_passOutputs.size())
  {
    view = m_passOutputs[number]->GetView(fb);
    return true;
  }
  for (unsigned int i = 0; i < m_passOutputs.size(); i++)
  {
    if (!m_passes[i]->m_alias.empty() && m_passes[i]->m_alias == name)
    {
      view = m_passOutputs[i]->GetView(fb);
      return true;
    }
  }

  // the feedback of a pass and the history of the frames are not kept
  if (m_warned.insert(name).second)
    CLog::LogF(LOGWARNING, "pass {} of {}: no texture for {}, using the original", m_passIdx,
               m_path, name);
  view = m_original->GetView(fb);
  return true;
}

CShaderVulkan::DrawResources& CShaderVulkan::NextDrawResources(uint32_t framebufferIndex)
{
  if (m_frames.size() != m_device->GetSwapchainImagesSize())
  {
    m_device->WaitIdle();
    m_frames.clear();
    m_frames.resize(m_device->GetSwapchainImagesSize());
  }

  if (m_drawFrame != m_device->GetFrameNumber())
  {
    m_drawFrame = m_device->GetFrameNumber();
    m_drawIndex = 0;
  }

  auto& draws = m_frames[framebufferIndex];
  if (m_drawIndex == draws.size())
  {
    auto& device = m_device->GetDevice();
    DrawResources& draw = draws.emplace_back();

    std::vector<vk::DescriptorPoolSize> sizes;
    if (m_reflection.uniforms.present)
      sizes.emplace_back(vk::DescriptorType::eUniformBuffer, 1);
    if (!m_reflection.samplers.empty())
      sizes.emplace_back(vk::DescriptorType::eCombinedImageSampler,
                         static_cast<uint32_t>(m_reflection.samplers.size()));

    draw.pool = std::make_unique<vk::raii::DescriptorPool>(
        device, vk::DescriptorPoolCreateInfo(vk::DescriptorPoolCreateFlagBits::eFreeDescriptorSet,
                                             1, sizes));
    vk::raii::DescriptorSets sets(device,
                                  vk::DescriptorSetAllocateInfo(**draw.pool, **m_setLayout));
    draw.set = std::make_unique<vk::raii::DescriptorSet>(std::move(sets.front()));

    if (m_reflection.uniforms.present)
    {
      std::tie(draw.uniformBuffer, draw.uniformMemory) = m_device->GetResources().CreateBuffer(
          m_reflection.uniforms.size, vk::BufferUsageFlagBits::eUniformBuffer,
          vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
      draw.uniformMapped = draw.uniformMemory->mapMemory(0, m_reflection.uniforms.size);
    }
  }

  return draws[m_drawIndex++];
}

const vk::raii::Pipeline& CShaderVulkan::GetPipeline(vk::Format format)
{
  if (const auto it = m_pipelines.find(format); it != m_pipelines.end())
    return it->second;

  const std::array<vk::PipelineShaderStageCreateInfo, 2> stages{
      vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eVertex, **m_vertexModule,
                                        "main"),
      vk::PipelineShaderStageCreateInfo({}, vk::ShaderStageFlagBits::eFragment, **m_fragmentModule,
                                        "main")};

  const auto binding = Vertex::GetBindingDescription();
  // Position and TexCoord of the slang vertex shaders
  const std::array<vk::VertexInputAttributeDescription, 2> attributes{
      vk::VertexInputAttributeDescription(0, 0, vk::Format::eR32G32B32Sfloat,
                                          offsetof(Vertex, pos)),
      vk::VertexInputAttributeDescription(1, 0, vk::Format::eR32G32Sfloat,
                                          offsetof(Vertex, texCoord0))};
  vk::PipelineVertexInputStateCreateInfo vertexInput;
  vertexInput.setVertexBindingDescriptions(binding).setVertexAttributeDescriptions(attributes);

  vk::PipelineInputAssemblyStateCreateInfo inputAssembly({}, vk::PrimitiveTopology::eTriangleList);
  vk::PipelineViewportStateCreateInfo viewport({}, 1, nullptr, 1, nullptr);

  vk::PipelineRasterizationStateCreateInfo rasterizer;
  rasterizer.setPolygonMode(vk::PolygonMode::eFill)
      .setCullMode({})
      .setFrontFace(vk::FrontFace::eCounterClockwise)
      .setLineWidth(1.0f);

  vk::PipelineMultisampleStateCreateInfo multisampling;
  multisampling.setRasterizationSamples(vk::SampleCountFlagBits::e1);

  vk::PipelineColorBlendAttachmentState attachment;
  attachment.setBlendEnable(false).setColorWriteMask(
      vk::ColorComponentFlagBits::eR | vk::ColorComponentFlagBits::eG |
      vk::ColorComponentFlagBits::eB | vk::ColorComponentFlagBits::eA);
  vk::PipelineColorBlendStateCreateInfo blending;
  blending.setAttachments(attachment);

  const std::array<vk::DynamicState, 2> dynamicStates{vk::DynamicState::eViewport,
                                                      vk::DynamicState::eScissor};
  vk::PipelineDynamicStateCreateInfo dynamicState;
  dynamicState.setDynamicStates(dynamicStates);

  vk::GraphicsPipelineCreateInfo info;
  info.setStages(stages)
      .setPVertexInputState(&vertexInput)
      .setPInputAssemblyState(&inputAssembly)
      .setPViewportState(&viewport)
      .setPRasterizationState(&rasterizer)
      .setPMultisampleState(&multisampling)
      .setPColorBlendState(&blending)
      .setPDynamicState(&dynamicState)
      .setLayout(**m_pipelineLayout)
      .setRenderPass(*m_device->GetRenderTarget().GetRenderPass())
      .setSubpass(0);

  return m_pipelines
      .emplace(format,
               vk::raii::Pipeline(m_device->GetDevice(), m_device->GetPipelineCache(), info))
      .first->second;
}

void CShaderVulkan::Render(IShaderTexture& /*sourceTexture*/, IShaderTexture& /*targetTexture*/)
{
  if (m_original == nullptr)
    return;

  const uint32_t fb = m_device->GetFramebufferIndex();
  DrawResources& frame = NextDrawResources(fb);

  std::vector<uint8_t> data;
  if (m_reflection.uniforms.present)
  {
    FillBlock(m_reflection.uniforms, data);
    std::memcpy(frame.uniformMapped, data.data(), data.size());
  }

  // the descriptors of this framebuffer are not in use, as its previous frame is done
  std::vector<vk::DescriptorImageInfo> images;
  images.reserve(m_reflection.samplers.size());
  std::vector<vk::WriteDescriptorSet> writes;
  const vk::DescriptorBufferInfo bufferInfo(m_reflection.uniforms.present ? **frame.uniformBuffer
                                                                          : vk::Buffer{},
                                            0, m_reflection.uniforms.size);
  if (m_reflection.uniforms.present)
    writes.emplace_back(**frame.set, m_reflection.uniforms.binding, 0, 1,
                        vk::DescriptorType::eUniformBuffer, nullptr, &bufferInfo);

  for (const SLANG::Sampler& sampler : m_reflection.samplers)
  {
    vk::ImageView view;
    vk::Sampler vkSampler;
    if (!Resolve(sampler.name, view, vkSampler, fb))
      continue;

    images.emplace_back(vkSampler, view, vk::ImageLayout::eShaderReadOnlyOptimal);
    writes.emplace_back(**frame.set, sampler.binding, 0, 1,
                        vk::DescriptorType::eCombinedImageSampler, &images.back());
  }
  m_device->GetDevice().updateDescriptorSets(writes, {});

  std::vector<Vertex> vertices(4);
  const float corners[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
  for (int i = 0; i < 4; i++)
  {
    vertices[i].pos = glm::vec3(corners[i][0], corners[i][1], 0.0f);
    vertices[i].color = glm::vec4(1.0f);
    vertices[i].texCoord0 = glm::vec2(corners[i][0], corners[i][1]);
    vertices[i].texCoord1 = glm::vec2(0.0f);
  }

  vk::Buffer vertexBuffer;
  vk::DeviceSize vertexOffset{0};
  if (!m_device->AllocateFrameVertices(vertices, vertexBuffer, vertexOffset))
  {
    CLog::LogF(LOGWARNING, "the vertex buffer of the frame is full");
    return;
  }

  const auto& target = m_device->GetRenderTarget();
  const vk::raii::Pipeline* pipeline{nullptr};
  try
  {
    pipeline = &GetPipeline(target.GetFormat());
  }
  catch (const vk::SystemError& err)
  {
    CLog::LogF(LOGERROR, "cannot create the pipeline of pass {} of {}: {}", m_passIdx, m_path,
               err.what());
    return;
  }

  auto& commandBuffer = m_device->AcquireFrameCommandBuffer();
  vk::CommandBufferInheritanceInfo inheritance(*target.GetRenderPass(), 0,
                                               *target.GetFramebuffer(fb));
  commandBuffer.begin(
      vk::CommandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eRenderPassContinue |
                                     vk::CommandBufferUsageFlagBits::eOneTimeSubmit,
                                 &inheritance));
  commandBuffer.bindPipeline(vk::PipelineBindPoint::eGraphics, **pipeline);
  commandBuffer.setViewport(0, m_device->GetViewport());
  commandBuffer.setScissor(0, m_device->GetScissor());
  commandBuffer.bindVertexBuffers(0, vertexBuffer, vertexOffset);
  commandBuffer.bindIndexBuffer(**m_indexBuffer, 0, vk::IndexType::eUint16);
  commandBuffer.bindDescriptorSets(vk::PipelineBindPoint::eGraphics, **m_pipelineLayout, 0,
                                   **frame.set, {});
  if (m_reflection.pushConstants.present)
  {
    FillBlock(m_reflection.pushConstants, data);
    commandBuffer.pushConstants<uint8_t>(**m_pipelineLayout, BOTH_STAGES, 0, data);
  }
  commandBuffer.drawIndexed(6, 1, 0, 0, 0);
  commandBuffer.end();
  m_device->AddFrameCommandBuffer(commandBuffer);
}
