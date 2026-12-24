// Zero-copy Vulkan presentation on the display GPU (RTX 5070).
//
// The PVC copies each finished frame into pinned host memory (SYCL host USM).
// Here those host buffers are imported into Vulkan with
// VK_EXT_external_memory_host, so the display GPU reads them directly over
// PCIe with vkCmdCopyBufferToImage into the swapchain image. The CPU never
// touches the pixels (XPutImage cost 3-5 ms of CPU per 1080p frame).
//
// Pixels are 0x00RRGGBB (bytes B,G,R,X), already gamma-encoded, so they are
// copied raw into a B8G8R8A8 swapchain (UNORM or SRGB: a buffer->image copy
// does no conversion, and the display interprets the bytes as sRGB either way).
#pragma once
#include <vulkan/vulkan.h>
#include <X11/Xlib.h>
#include <vulkan/vulkan_xlib.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

class VkPresenter {
 public:
  static constexpr int kBuffers = 4;  // one per host frame buffer (see displaythread.hpp)

  // hostPtrs: kBuffers pointers to host memory, each `bytes` long (rounded up
  // to the import alignment by the caller; see importAlignment()).
  VkPresenter(Display *dpy, Window win, int w, int h, bool vsync) : dpy_(dpy), win_(win), w_(w), h_(h), vsync_(vsync) {
    createInstance();
    createSurface();
    pickDevice();
    createDevice();
    createSwapchain();
    createCommands();
  }
  ~VkPresenter() {
    if (!dev_) return;
    vkDeviceWaitIdle(dev_);
    for (int i = 0; i < kBuffers; ++i) {
      if (buf_[i]) vkDestroyBuffer(dev_, buf_[i], nullptr);
      if (mem_[i]) vkFreeMemory(dev_, mem_[i], nullptr);
      vkDestroyFence(dev_, fence_[i], nullptr);
      vkDestroySemaphore(dev_, acquired_[i], nullptr);
    }
    for (auto s : renderDone_) vkDestroySemaphore(dev_, s, nullptr);
    vkDestroyCommandPool(dev_, pool_, nullptr);
    destroyScaleImage();
    vkDestroySwapchainKHR(dev_, swap_, nullptr);
    vkDestroyDevice(dev_, nullptr);
    vkDestroySurfaceKHR(inst_, surf_, nullptr);
    vkDestroyInstance(inst_, nullptr);
  }

  // Minimum alignment (and size granularity) for imported host pointers.
  size_t importAlignment() const { return align_; }
  const char *deviceName() const { return devName_.c_str(); }

  void importHostBuffer(int i, void *ptr, size_t bytes) {
    if ((uintptr_t)ptr % align_ || bytes % align_)
      throw std::runtime_error("host buffer not aligned for VK_EXT_external_memory_host");
    VkMemoryHostPointerPropertiesEXT hpp{VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT};
    check(pGetHostPtrProps_(dev_, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, ptr, &hpp), "host pointer properties");

    VkExternalMemoryBufferCreateInfo ebci{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO};
    ebci.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
    VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bci.pNext = &ebci; bci.size = bytes; bci.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    check(vkCreateBuffer(dev_, &bci, nullptr, &buf_[i]), "create import buffer");
    VkMemoryRequirements req; vkGetBufferMemoryRequirements(dev_, buf_[i], &req);

    uint32_t bits = hpp.memoryTypeBits & req.memoryTypeBits, type = UINT32_MAX;
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(phys_, &mp);
    for (uint32_t t = 0; t < mp.memoryTypeCount; ++t)
      if ((bits & (1u << t)) && (mp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) { type = t; break; }
    if (type == UINT32_MAX) throw std::runtime_error("no memory type for imported host pointer");

    VkImportMemoryHostPointerInfoEXT imp{VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT};
    imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT; imp.pHostPointer = ptr;
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.pNext = &imp; mai.allocationSize = bytes; mai.memoryTypeIndex = type;
    check(vkAllocateMemory(dev_, &mai, nullptr, &mem_[i]), "import host memory");
    check(vkBindBufferMemory(dev_, buf_[i], mem_[i], 0), "bind import buffer");
  }

  // Block until the display GPU has finished reading host buffer i, so the
  // PVC may overwrite it.
  void waitBufferFree(int i) {
    if (inFlight_[i]) { vkWaitForFences(dev_, 1, &fence_[i], VK_TRUE, UINT64_MAX); inFlight_[i] = false; }
  }

  // Queue a copy of host buffer i (W x H pixels, tightly packed) to the screen.
  // CPU time spent per phase (ms, accumulated) for profiling.
  double tWait = 0, tAcquire = 0, tSubmit = 0, tPresent = 0;

  void present(int i) {
    using clk = std::chrono::steady_clock;
    auto ms = [](clk::time_point a, clk::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); };
    auto t0 = clk::now();
    waitBufferFree(i);
    auto t1 = clk::now();
    uint32_t img;
    VkResult r = vkAcquireNextImageKHR(dev_, swap_, UINT64_MAX, acquired_[i], VK_NULL_HANDLE, &img);
    auto t2 = clk::now();
    tWait += ms(t0, t1); tAcquire += ms(t1, t2);
    if (r == VK_ERROR_OUT_OF_DATE_KHR) { recreateSwapchain(); return; }
    // the window changed size (resized, fullscreen): a swapchain of its new size from the next frame
    // (not every driver reports it as out of date on X11)
    if (++sizeCheck_ % 8 == 0) {
      VkSurfaceCapabilitiesKHR caps; vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys_, surf_, &caps);
      if (caps.currentExtent.width != UINT32_MAX && (caps.currentExtent.width != extent_.width || caps.currentExtent.height != extent_.height))
        resizePending_ = true;
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) check(r, "acquire");

    VkCommandBuffer cb = cmd_[i];
    vkResetCommandBuffer(cb, 0);
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cb, &bi);
    barrier(cb, images_[img], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            0, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkBufferImageCopy reg{};
    reg.bufferRowLength = w_;
    reg.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    if (extent_.width == uint32_t(w_) && extent_.height == uint32_t(h_)) {  // the window is the frame's size: a straight copy
      reg.imageExtent = {uint32_t(w_), uint32_t(h_), 1};
      vkCmdCopyBufferToImage(cb, buf_[i], images_[img], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
    } else {
      // another size: the frame into an image of its own, then scaled to fit the window (its shape kept, black
      // bars on the sides or top and bottom), filtered on the display GPU
      if (!scaleImg_) createScaleImage();
      barrier(cb, scaleImg_, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
              VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
      reg.imageExtent = {uint32_t(w_), uint32_t(h_), 1};
      vkCmdCopyBufferToImage(cb, buf_[i], scaleImg_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg);
      barrier(cb, scaleImg_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
              VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
      VkClearColorValue black{}; VkImageSubresourceRange all{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      vkCmdClearColorImage(cb, images_[img], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &all);
      barrier(cb, images_[img], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
              VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
      const Fit f = fit(int(extent_.width), int(extent_.height));
      VkImageBlit bl{};
      bl.srcSubresource = bl.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      bl.srcOffsets[1] = {w_, h_, 1};
      bl.dstOffsets[0] = {f.x, f.y, 0}; bl.dstOffsets[1] = {f.x + f.w, f.y + f.h, 1};
      vkCmdBlitImage(cb, scaleImg_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, images_[img], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_LINEAR);
    }
    barrier(cb, images_[img], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_ACCESS_TRANSFER_WRITE_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    vkEndCommandBuffer(cb);

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = 1; si.pWaitSemaphores = &acquired_[i]; si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1; si.pCommandBuffers = &cb;
    si.signalSemaphoreCount = 1; si.pSignalSemaphores = &renderDone_[img];
    vkResetFences(dev_, 1, &fence_[i]);
    check(vkQueueSubmit(queue_, 1, &si, fence_[i]), "submit");
    inFlight_[i] = true;
    auto t3 = clk::now();
    tSubmit += ms(t2, t3);

    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1; pi.pWaitSemaphores = &renderDone_[img];
    pi.swapchainCount = 1; pi.pSwapchains = &swap_; pi.pImageIndices = &img;
    r = vkQueuePresentKHR(queue_, &pi);
    tPresent += ms(t3, clk::now());
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR || resizePending_) { resizePending_ = false; recreateSwapchain(); }
    else if (r != VK_SUCCESS) check(r, "present");
  }

  // Where a w x h frame goes in a window of ww x wh: as large as fits, its shape kept, centred
  struct Fit { int x, y, w, h; };
  static Fit fit(int fw, int fh, int ww, int wh) {
    if (fw <= 0 || fh <= 0 || ww <= 0 || wh <= 0) return {0, 0, fw, fh};
    const double s = std::min(double(ww) / fw, double(wh) / fh);
    const int w = std::max(1, int(fw * s + 0.5)), h = std::max(1, int(fh * s + 0.5));
    return {(ww - w) / 2, (wh - h) / 2, w, h};
  }
  Fit fit(int ww, int wh) const { return fit(w_, h_, ww, wh); }

  const char *presentModeName() const {
    switch (mode_) {
      case VK_PRESENT_MODE_MAILBOX_KHR: return "mailbox";
      case VK_PRESENT_MODE_IMMEDIATE_KHR: return "immediate";
      case VK_PRESENT_MODE_FIFO_KHR: return "fifo/vsync";
      default: return "other";
    }
  }

 private:
  static void check(VkResult r, const char *what) {
    if (r != VK_SUCCESS) throw std::runtime_error(std::string("Vulkan: ") + what + " failed (" + std::to_string(r) + ")");
  }

  static void barrier(VkCommandBuffer cb, VkImage img, VkImageLayout from, VkImageLayout to, VkAccessFlags srcA,
                      VkAccessFlags dstA, VkPipelineStageFlags srcS, VkPipelineStageFlags dstS) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.oldLayout = from; b.newLayout = to; b.srcAccessMask = srcA; b.dstAccessMask = dstA;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img; b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdPipelineBarrier(cb, srcS, dstS, 0, 0, nullptr, 0, nullptr, 1, &b);
  }

  void createInstance() {
    const char *exts[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_XLIB_SURFACE_EXTENSION_NAME};
    VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    ai.pApplicationName = "pvc-compute-game"; ai.apiVersion = VK_API_VERSION_1_1;
    VkInstanceCreateInfo ci{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ci.pApplicationInfo = &ai; ci.enabledExtensionCount = 2; ci.ppEnabledExtensionNames = exts;
    check(vkCreateInstance(&ci, nullptr, &inst_), "create instance");
  }

  void createSurface() {
    VkXlibSurfaceCreateInfoKHR sci{VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR};
    sci.dpy = dpy_; sci.window = win_;
    check(vkCreateXlibSurfaceKHR(inst_, &sci, nullptr, &surf_), "create xlib surface");
  }

  // Prefer a discrete GPU (the RTX 5070) that can present to our window and
  // import host memory. Never pick software renderers.
  void pickDevice() {
    uint32_t n = 0; vkEnumeratePhysicalDevices(inst_, &n, nullptr);
    std::vector<VkPhysicalDevice> devs(n); vkEnumeratePhysicalDevices(inst_, &n, devs.data());
    int best = -1;
    for (auto p : devs) {
      VkPhysicalDeviceProperties pr; vkGetPhysicalDeviceProperties(p, &pr);
      if (pr.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) continue;
      uint32_t e = 0; vkEnumerateDeviceExtensionProperties(p, nullptr, &e, nullptr);
      std::vector<VkExtensionProperties> ex(e); vkEnumerateDeviceExtensionProperties(p, nullptr, &e, ex.data());
      bool hostImport = false, swapchain = false;
      for (auto &x : ex) {
        if (!strcmp(x.extensionName, VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME)) hostImport = true;
        if (!strcmp(x.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) swapchain = true;
      }
      if (!hostImport || !swapchain) continue;
      uint32_t qn = 0; vkGetPhysicalDeviceQueueFamilyProperties(p, &qn, nullptr);
      for (uint32_t f = 0; f < qn; ++f) {
        VkBool32 ok = VK_FALSE; vkGetPhysicalDeviceSurfaceSupportKHR(p, f, surf_, &ok);
        if (!ok) continue;
        int score = pr.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : 1;
        if (score > best) { best = score; phys_ = p; family_ = f; devName_ = pr.deviceName; }
        break;
      }
    }
    if (!phys_) throw std::runtime_error("no Vulkan device can present to this window with host-memory import");
    VkPhysicalDeviceExternalMemoryHostPropertiesEXT hp{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_MEMORY_HOST_PROPERTIES_EXT};
    VkPhysicalDeviceProperties2 p2{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2}; p2.pNext = &hp;
    vkGetPhysicalDeviceProperties2(phys_, &p2);
    align_ = std::max<size_t>(hp.minImportedHostPointerAlignment, 4096);
  }

  void createDevice() {
    float prio = 1.f;
    VkDeviceQueueCreateInfo qci{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    qci.queueFamilyIndex = family_; qci.queueCount = 1; qci.pQueuePriorities = &prio;
    const char *exts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME, VK_KHR_EXTERNAL_MEMORY_EXTENSION_NAME,
                          VK_EXT_EXTERNAL_MEMORY_HOST_EXTENSION_NAME};
    VkDeviceCreateInfo dci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
    dci.queueCreateInfoCount = 1; dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 3; dci.ppEnabledExtensionNames = exts;
    check(vkCreateDevice(phys_, &dci, nullptr, &dev_), "create device");
    vkGetDeviceQueue(dev_, family_, 0, &queue_);
    pGetHostPtrProps_ = (PFN_vkGetMemoryHostPointerPropertiesEXT)vkGetDeviceProcAddr(dev_, "vkGetMemoryHostPointerPropertiesEXT");
    if (!pGetHostPtrProps_) throw std::runtime_error("vkGetMemoryHostPointerPropertiesEXT missing");
  }

  void createSwapchain() {
    VkSurfaceCapabilitiesKHR caps; vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys_, surf_, &caps);
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT))
      throw std::runtime_error("swapchain images cannot be transfer destinations");

    uint32_t fn = 0; vkGetPhysicalDeviceSurfaceFormatsKHR(phys_, surf_, &fn, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fn); vkGetPhysicalDeviceSurfaceFormatsKHR(phys_, surf_, &fn, fmts.data());
    VkSurfaceFormatKHR fmt{VK_FORMAT_UNDEFINED, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    for (auto f : fmts) if (f.format == VK_FORMAT_B8G8R8A8_UNORM) { fmt = f; break; }
    if (fmt.format == VK_FORMAT_UNDEFINED)
      for (auto f : fmts) if (f.format == VK_FORMAT_B8G8R8A8_SRGB) { fmt = f; break; }
    if (fmt.format == VK_FORMAT_UNDEFINED) throw std::runtime_error("no BGRA8 swapchain format");
    if (scaleImg_ && fmt.format != format_) { vkDeviceWaitIdle(dev_); destroyScaleImage(); }
    format_ = fmt.format;  // (the scale image matches it: the blit then copies the bytes as they are)

    uint32_t pn = 0; vkGetPhysicalDeviceSurfacePresentModesKHR(phys_, surf_, &pn, nullptr);
    std::vector<VkPresentModeKHR> modes(pn); vkGetPhysicalDeviceSurfacePresentModesKHR(phys_, surf_, &pn, modes.data());
    auto has = [&](VkPresentModeKHR m) { return std::find(modes.begin(), modes.end(), m) != modes.end(); };
    mode_ = VK_PRESENT_MODE_FIFO_KHR;
    if (!vsync_) {
      if (has(VK_PRESENT_MODE_MAILBOX_KHR)) mode_ = VK_PRESENT_MODE_MAILBOX_KHR;
      else if (has(VK_PRESENT_MODE_IMMEDIATE_KHR)) mode_ = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }

    extent_ = caps.currentExtent;
    if (extent_.width == UINT32_MAX) extent_ = {uint32_t(w_), uint32_t(h_)};
    uint32_t count = std::max(caps.minImageCount, 3u);
    if (caps.maxImageCount) count = std::min(count, caps.maxImageCount);

    VkSwapchainKHR old = swap_;
    VkSwapchainCreateInfoKHR sci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
    sci.surface = surf_; sci.minImageCount = count; sci.imageFormat = fmt.format; sci.imageColorSpace = fmt.colorSpace;
    sci.imageExtent = extent_; sci.imageArrayLayers = 1; sci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;  // (copies, clears and blits)
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE; sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR; sci.presentMode = mode_; sci.clipped = VK_TRUE;
    sci.oldSwapchain = old;
    check(vkCreateSwapchainKHR(dev_, &sci, nullptr, &swap_), "create swapchain");
    if (old) vkDestroySwapchainKHR(dev_, old, nullptr);

    uint32_t n = 0; vkGetSwapchainImagesKHR(dev_, swap_, &n, nullptr);
    images_.resize(n); vkGetSwapchainImagesKHR(dev_, swap_, &n, images_.data());
    for (auto s : renderDone_) vkDestroySemaphore(dev_, s, nullptr);
    renderDone_.assign(n, VK_NULL_HANDLE);
    VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (auto &s : renderDone_) check(vkCreateSemaphore(dev_, &sem, nullptr, &s), "semaphore");
  }

  void createScaleImage() {
    VkImageCreateInfo ici{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ici.imageType = VK_IMAGE_TYPE_2D; ici.format = format_; ici.extent = {uint32_t(w_), uint32_t(h_), 1};
    ici.mipLevels = 1; ici.arrayLayers = 1; ici.samples = VK_SAMPLE_COUNT_1_BIT; ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT; ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    check(vkCreateImage(dev_, &ici, nullptr, &scaleImg_), "scale image");
    VkMemoryRequirements req; vkGetImageMemoryRequirements(dev_, scaleImg_, &req);
    VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(phys_, &mp);
    uint32_t type = UINT32_MAX;
    for (uint32_t t = 0; t < mp.memoryTypeCount; ++t)
      if ((req.memoryTypeBits & (1u << t)) && (mp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) { type = t; break; }
    if (type == UINT32_MAX) throw std::runtime_error("no device memory for the scale image");
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO}; mai.allocationSize = req.size; mai.memoryTypeIndex = type;
    check(vkAllocateMemory(dev_, &mai, nullptr, &scaleMem_), "scale image memory");
    check(vkBindImageMemory(dev_, scaleImg_, scaleMem_, 0), "bind scale image");
  }
  void destroyScaleImage() {
    if (scaleImg_) vkDestroyImage(dev_, scaleImg_, nullptr);
    if (scaleMem_) vkFreeMemory(dev_, scaleMem_, nullptr);
    scaleImg_ = VK_NULL_HANDLE; scaleMem_ = VK_NULL_HANDLE;
  }

  void recreateSwapchain() {
    vkDeviceWaitIdle(dev_);
    for (int i = 0; i < kBuffers; ++i) inFlight_[i] = false;
    createSwapchain();
  }

  void createCommands() {
    VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pci.queueFamilyIndex = family_;
    check(vkCreateCommandPool(dev_, &pci, nullptr, &pool_), "command pool");
    VkCommandBufferAllocateInfo cai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cai.commandPool = pool_; cai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; cai.commandBufferCount = kBuffers;
    check(vkAllocateCommandBuffers(dev_, &cai, cmd_), "command buffers");
    VkSemaphoreCreateInfo sem{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    for (int i = 0; i < kBuffers; ++i) {
      check(vkCreateSemaphore(dev_, &sem, nullptr, &acquired_[i]), "semaphore");
      check(vkCreateFence(dev_, &fci, nullptr, &fence_[i]), "fence");
    }
  }

  Display *dpy_; Window win_; int w_, h_; bool vsync_;
  VkInstance inst_ = VK_NULL_HANDLE;
  VkSurfaceKHR surf_ = VK_NULL_HANDLE;
  VkPhysicalDevice phys_ = VK_NULL_HANDLE;
  uint32_t family_ = 0;
  std::string devName_;
  size_t align_ = 4096;
  VkDevice dev_ = VK_NULL_HANDLE;
  VkQueue queue_ = VK_NULL_HANDLE;
  PFN_vkGetMemoryHostPointerPropertiesEXT pGetHostPtrProps_ = nullptr;
  VkSwapchainKHR swap_ = VK_NULL_HANDLE;
  VkExtent2D extent_{};
  VkPresentModeKHR mode_ = VK_PRESENT_MODE_FIFO_KHR;
  std::vector<VkImage> images_;
  std::vector<VkSemaphore> renderDone_;
  VkCommandPool pool_ = VK_NULL_HANDLE;
  VkCommandBuffer cmd_[kBuffers]{};
  VkSemaphore acquired_[kBuffers]{};
  VkFence fence_[kBuffers]{};
  bool inFlight_[kBuffers]{};
  VkBuffer buf_[kBuffers]{};
  VkFormat format_ = VK_FORMAT_B8G8R8A8_UNORM;
  VkImage scaleImg_ = VK_NULL_HANDLE; VkDeviceMemory scaleMem_ = VK_NULL_HANDLE;
  unsigned sizeCheck_ = 0; bool resizePending_ = false;
  VkDeviceMemory mem_[kBuffers]{};
};
