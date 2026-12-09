set(SOURCES)
set(HEADERS)

if(TARGET ${APP_NAME_LC}::EGL)
  list(APPEND SOURCES RPProcessInfoWaylandEGL.cpp)
  list(APPEND HEADERS RPProcessInfoWaylandEGL.h)
endif()

if(TARGET ${APP_NAME_LC}::Vulkan)
  list(APPEND SOURCES RPProcessInfoWaylandVulkan.cpp)
  list(APPEND HEADERS RPProcessInfoWaylandVulkan.h)
endif()

core_add_library(rp-process-wayland)
