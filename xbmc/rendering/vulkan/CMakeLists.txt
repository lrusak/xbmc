set(SOURCES RenderSystemVulkan.cpp
            ScreenshotSurfaceVulkan.cpp
            VulkanCapabilities.cpp
            VulkanDebug.cpp
            VulkanDevice.cpp
            VulkanDmaBuf.cpp
            VulkanRenderTarget.cpp
            VulkanResources.cpp
            VulkanShader.cpp
            VulkanShaderCompiler.cpp)

set(HEADERS RenderSystemVulkan.h
            ScreenshotSurfaceVulkan.h
            VertexBuffer.h
            VulkanCapabilities.h
            VulkanDebug.h
            VulkanDevice.h
            VulkanDmaBuf.h
            VulkanRenderTarget.h
            VulkanResources.h
            VulkanShader.h
            VulkanShaderCompiler.h
            VulkanShaders.h)

core_add_library(rendering_vulkan)
