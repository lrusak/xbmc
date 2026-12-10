set(SOURCES ShaderLutVulkan.cpp
            ShaderPresetVulkan.cpp
            ShaderSlang.cpp
            ShaderTextureVulkan.cpp
            ShaderVulkan.cpp
)

set(HEADERS ShaderLutVulkan.h
            ShaderPresetVulkan.h
            ShaderSlang.h
            ShaderTextureVulkan.h
            ShaderVulkan.h
)

core_add_library(rp-shaders-vulkan)
