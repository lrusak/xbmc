/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "OptionalsReg.h"

#include <cstdlib>

#include <fcntl.h>
#include <xf86drm.h>

//-----------------------------------------------------------------------------
// VAAPI
//-----------------------------------------------------------------------------
#if defined(HAVE_LIBVA) && (defined(HAS_EGL) || defined(HAS_VULKAN))
#include "cores/VideoPlayer/DVDCodecs/Video/VAAPI.h"

#include <va/va_drm.h>
#include <va/va_wayland.h>
#if defined(HAS_GL)
#include "cores/VideoPlayer/VideoRenderers/HwDecRender/RendererVAAPIGL.h"
#endif
#if defined(HAS_GLES)
#include "cores/VideoPlayer/VideoRenderers/HwDecRender/RendererVAAPIGLES.h"
#endif
#if defined(HAS_VULKAN)
#include "cores/VideoPlayer/VideoRenderers/HwDecRender/RendererVAAPIVulkan.h"
#endif

namespace KODI
{
namespace WINDOWING
{
namespace WAYLAND
{

class CVaapiProxy : public VAAPI::IVaapiWinSystem
{
public:
  CVaapiProxy() = default;
  virtual ~CVaapiProxy() = default;
  VADisplay GetVADisplay() override
  {
    return drmFd >= 0 ? vaGetDisplayDRM(drmFd) : vaGetDisplayWl(dpy);
  };
  void *GetEGLDisplay() override { return eglDisplay; };

  wl_display *dpy;
  void *eglDisplay;
  //! \brief A render node to use instead of the compositor's device, set by KODI_RENDER_NODE
  int drmFd{-1};
};

CVaapiProxy* VaapiProxyCreate()
{
  return new CVaapiProxy();
}

void VaapiProxyDelete(CVaapiProxy* proxy)
{
  delete proxy;
}

void VaapiProxyConfig(CVaapiProxy* proxy, void* dpy, void* eglDpy)
{
  proxy->dpy = static_cast<wl_display*>(dpy);
  proxy->eglDisplay = eglDpy;
}

void VAAPIRegister(CVaapiProxy* winSystem, bool deepColor)
{
  VAAPI::CDecoder::Register(winSystem, deepColor);
}

#if defined(HAS_GL)
void VAAPIRegisterRenderGL(CVaapiProxy* winSystem, bool& general, bool& deepColor)
{
  EGLDisplay eglDpy = winSystem->eglDisplay;
  VADisplay vaDpy = vaGetDisplayWl(winSystem->dpy);
  CRendererVAAPIGL::Register(winSystem, vaDpy, eglDpy, general, deepColor);
}
#endif

#if defined(HAS_GLES)
void VAAPIRegisterRenderGLES(CVaapiProxy* winSystem, bool& general, bool& deepColor)
{
  EGLDisplay eglDpy = winSystem->eglDisplay;
  VADisplay vaDpy = vaGetDisplayWl(winSystem->dpy);
  CRendererVAAPIGLES::Register(winSystem, vaDpy, eglDpy, general, deepColor);
}
#endif

#if defined(HAS_VULKAN)
void VAAPIRegisterRenderVulkan(CVaapiProxy* winSystem,
                               dev_t renderNode,
                               bool& general,
                               bool& deepColor)
{
  // the decoder has to be on the GPU that draws, the compositor's device is not necessarily it
  if (const char* node = std::getenv("KODI_RENDER_NODE"))
    winSystem->drmFd = open(node, O_RDWR | O_CLOEXEC);
  else if (renderNode != 0)
  {
    drmDevicePtr device;
    if (drmGetDeviceFromDevId(renderNode, 0, &device) == 0)
    {
      if (device->available_nodes & (1 << DRM_NODE_RENDER))
        winSystem->drmFd = open(device->nodes[DRM_NODE_RENDER], O_RDWR | O_CLOEXEC);
      drmFreeDevice(&device);
    }
  }

  VADisplay vaDpy = winSystem->GetVADisplay();
  CRendererVAAPIVulkan::Register(winSystem, vaDpy, general, deepColor);
}
#endif

} // namespace WAYLAND
} // namespace WINDOWING
} // namespace KODI

#else

namespace KODI
{
namespace WINDOWING
{
namespace WAYLAND
{

class CVaapiProxy
{
};

CVaapiProxy* VaapiProxyCreate()
{
  return nullptr;
}

void VaapiProxyDelete(CVaapiProxy* proxy)
{
}

void VaapiProxyConfig(CVaapiProxy* proxy, void* dpy, void* eglDpy)
{

}

void VAAPIRegister(CVaapiProxy* winSystem, bool deepColor)
{

}

#if defined(HAS_GL)
void VAAPIRegisterRenderGL(CVaapiProxy* winSystem, bool& general, bool& deepColor)
{

}
#endif

#if defined(HAS_GLES)
void VAAPIRegisterRenderGLES(CVaapiProxy* winSystem, bool& general, bool& deepColor)
{
}
#endif

#if defined(HAS_VULKAN)
void VAAPIRegisterRenderVulkan(CVaapiProxy* winSystem,
                               dev_t renderNode,
                               bool& general,
                               bool& deepColor)
{
}
#endif

} // namespace WAYLAND
} // namespace WINDOWING
} // namespace KODI

#endif

