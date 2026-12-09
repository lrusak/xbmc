set(SOURCES DisplayPacing.cpp
            RPProcessInfo.cpp
)

set(HEADERS DisplayPacing.h
            RPProcessInfo.h
)

if(TARGET ${APP_NAME_LC}::EGL)
  list(APPEND SOURCES egl/RPProcessInfoEGL.cpp)
  list(APPEND HEADERS egl/RPProcessInfoEGL.h)
endif()

if(TARGET ${APP_NAME_LC}::Vulkan)
  list(APPEND SOURCES vulkan/RPProcessInfoVulkan.cpp)
  list(APPEND HEADERS vulkan/RPProcessInfoVulkan.h)
endif()

core_add_library(rp-process)
