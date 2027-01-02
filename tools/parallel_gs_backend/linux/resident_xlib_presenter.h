#pragma once
#include "device.hpp"
#include "command_buffer.hpp"
#include "../presentation_mode.h"
#include "../../../runtime/gs/performance.h"
#include "../shader_location.hpp"
#include "smaa/resident_smaa.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

// Keep Xlib's global macros out of the runtime and Vulkan/GS C++ interfaces.
struct _XDisplay;
extern "C" _XDisplay* XOpenDisplay(const char*);
extern "C" int XCloseDisplay(_XDisplay*);

namespace reo_gpu_present {
class ResidentXlibPresenter {
    Vulkan::Device& device_;
    _XDisplay* display_ = nullptr;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    uintptr_t window_ = 0;
    unsigned width_ = 0, height_ = 0, requestedWidth_ = 0, requestedHeight_ = 0;
    bool outdated_ = false;
    uint64_t submitted_ = 0;
    reo::performance::Meter performance_;
    Vulkan::Program* program_ = nullptr;
    std::unique_ptr<ResidentSmaa> smaa_;
    std::vector<Vulkan::ImageHandle> images_;
    std::vector<Vulkan::ImageViewHandle> views_;
    std::vector<Vulkan::Semaphore> presented_;
    Vulkan::ImageHandle heldSource_;
    // Presentation warp (docs/native-gameplay/FRAME_DECOUPLING.md): the Z buffer of the shown
    // frame, one uint per pixel. The final-pass shaders read it at binding 1 (SMAA blend: 2).
    static constexpr uint32_t depthCapacity = 1024u * 1024u; // Pixels.
    Vulkan::BufferHandle depth_;
    // The same of a finished frame that is not shown yet, when the game clears its Z buffer
    // before the flip.
    Vulkan::BufferHandle nextDepth_;
    bool nextDepthReady_ = false;
    Vulkan::Program* depthProgram_ = nullptr;
    const Vulkan::Buffer* depthVram_ = nullptr;
    // Subtitles and other flat drawings, which the warp leaves in place (overlay_mask.comp).
    struct MaskControls {
        uint32_t base, stride, width, height;
    };
    Vulkan::Program* maskProgram_ = nullptr;
    Vulkan::BufferHandle scene_; // The picture before the first of them, and where it is drawn.
    uint32_t sceneBase_ = 0;
    bool sceneReady_ = false;
    uint32_t colorBase_ = 0, colorStride_ = 0, colorPsm_ = 0;
    // Base, stride, format, width and height, as camera_depth.comp reads them.
    uint32_t depthSource_[5] = {};
    uint32_t depthWidth_ = 0, depthHeight_ = 0; // Of the current snapshot; 0 without one.
    uint32_t warpLastFbp_ = ~0u;
    uint64_t warpFlipSerial_ = 0;
    uint64_t scanoutTick_ = 0; // Guest vertical blank of the picture to present.
    bool warpApplied_ = false;
    reo::performance::warp::Result warp_{};
    struct Parameters {
        uint32_t sourceWidth, sourceHeight, destinationWidth, destinationHeight, flags;
        // Match the shared final-pass shader ABI.
        uint32_t fps = 0, frameMs = 0, ups = 0;
        float warp[12] = {};
        float warpParams[4] = {};
        uint32_t warpInfo[4] = {};
    };
    static_assert(sizeof(Parameters) == 112, "present push constants");
    static uint32_t layoutFlags() {
        const char* aspect = std::getenv("REO_DISPLAY_ASPECT");
        const char* fit = std::getenv("REO_DISPLAY_FIT");
        const uint32_t ratio = !aspect                             ? 0u
                              : std::strcmp(aspect, "16:9") == 0 ? 1u
                              : std::strcmp(aspect, "21:9") == 0 ? 2u
                              : std::strcmp(aspect, "32:9") == 0 ? 3u
                                                                 : 0u;
        const uint32_t mode = !fit                               ? 0u
                              : std::strcmp(fit, "stretch") == 0 ? 1u
                              : std::strcmp(fit, "center") == 0  ? 2u
                              : std::strcmp(fit, "fill") == 0    ? 3u
                                                                 : 0u;
        return (ratio << 24u) | (mode << 26u);
    }
    static uint32_t colorPercent(const char* name, float minimum, float maximum) {
        const char* value = std::getenv(name);
        if (!value)
            return 100;
        char* end = nullptr;
        const float parsed = std::strtof(value, &end);
        if (end == value || *end || !std::isfinite(parsed))
            return 100;
        return uint32_t(std::lround(std::fmin(maximum, std::fmax(minimum, parsed)) * 100.0f));
    }
    static void require(VkResult result, const char* operation) {
        if (result != VK_SUCCESS)
            throw std::runtime_error(std::string(operation) + " failed: " + std::to_string(result));
    }
    VkQueue queue() const {
        return device_.get_queue_info().queues[Vulkan::QUEUE_INDEX_GRAPHICS];
    }
    void destroySwapchain() {
        device_.wait_idle();
        heldSource_.reset();
        presented_.clear();
        views_.clear();
        images_.clear();
        if (swapchain_)
            device_.get_device_table().vkDestroySwapchainKHR(device_.get_device(), swapchain_,
                                                             nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
    void destroySurface() {
        destroySwapchain();
        if (surface_)
            vkDestroySurfaceKHR(device_.get_instance(), surface_, nullptr);
        surface_ = VK_NULL_HANDLE;
    }
    void createSurface(uintptr_t window) {
        struct XlibSurfaceInfo {
            VkStructureType sType;
            const void* next;
            VkFlags flags;
            _XDisplay* display;
            unsigned long window;
        };
        using Create = VkResult(VKAPI_PTR*)(VkInstance, const XlibSurfaceInfo*,
                                            const VkAllocationCallbacks*, VkSurfaceKHR*);
        if (!display_)
            display_ = XOpenDisplay(nullptr);
        if (!display_)
            throw std::runtime_error("Cannot open the Linux X11 display");
        const auto create = reinterpret_cast<Create>(
            vkGetInstanceProcAddr(device_.get_instance(), "vkCreateXlibSurfaceKHR"));
        if (!create)
            throw std::runtime_error("VK_KHR_xlib_surface was not enabled");
        const XlibSurfaceInfo info{VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR, nullptr, 0,
                                   display_, static_cast<unsigned long>(window)};
        require(create(device_.get_instance(), &info, nullptr, &surface_), "Xlib Vulkan surface");
        VkBool32 supported = VK_FALSE;
        require(vkGetPhysicalDeviceSurfaceSupportKHR(
                    device_.get_physical_device(),
                    device_.get_queue_info().family_indices[Vulkan::QUEUE_INDEX_GRAPHICS], surface_,
                    &supported),
                "Vulkan present support");
        if (!supported)
            throw std::runtime_error(
                "The existing graphics queue cannot present to this X11 window");
    }
    void createDepth() {
        Vulkan::BufferCreateInfo info{};
        info.domain = Vulkan::BufferDomain::Device;
        info.size = VkDeviceSize(depthCapacity) * 4u;
        info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        depth_ = device_.create_buffer(info);
        nextDepth_ = device_.create_buffer(info);
        if (!depth_ || !nextDepth_)
            throw std::runtime_error("Linux presentation depth buffer unavailable");
        // Without the snapshot only the first-person view can be reprojected.
        depthProgram_ = loadCompute("camera_depth.spv", 2, sizeof(depthSource_));
        if (!depthProgram_)
            return;
        // Without the mask, subtitles move with the scenery on repeated frames.
        maskProgram_ = loadCompute("overlay_mask.spv", 3, sizeof(MaskControls));
        scene_ = device_.create_buffer(info);
        if (!scene_)
            maskProgram_ = nullptr;
    }
    Vulkan::Program* loadCompute(const char* name, unsigned buffers, uint32_t pushSize) {
        const auto path = reo_shader_location::find(
            std::filesystem::path(__FILE__).parent_path().parent_path(), name);
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        const auto size = file ? std::streamoff(file.tellg()) : std::streamoff(0);
        std::vector<uint32_t> code(size >= 20 && size <= 1 << 20 && size % 4 == 0 ? size_t(size) / 4
                                                                                  : 0);
        if (!code.empty()) {
            file.seekg(0);
            file.read(reinterpret_cast<char*>(code.data()), size);
        }
        if (code.empty() || !file || code[0] != 0x07230203) {
            std::fprintf(stderr, "[CAMERA-WARP] %s missing or invalid\n", name);
            return nullptr;
        }
        Vulkan::ResourceLayout layout{};
        layout.sets[0].storage_buffer_mask = (1u << buffers) - 1u;
        for (unsigned i = 0; i < buffers; ++i)
            layout.sets[0].meta[i].array_size = 1;
        layout.push_constant_size = pushSize;
        return device_.request_program(code.data(), code.size() * 4, &layout);
    }
    bool depthReadable() const {
        const uint32_t width = depthSource_[3], height = depthSource_[4];
        return reo::performance::warp::depth_mapping().on && depthProgram_ && depthVram_ && width &&
               height && width <= 2048 && height <= 2048 &&
               uint64_t(width) * height <= depthCapacity;
    }
    // Copies a GS buffer of the depth source's size, by default the Z buffer itself.
    void copyDepth(Vulkan::CommandBufferHandle& command, const Vulkan::Buffer& target) {
        copyLinear(command, target, depthSource_);
    }
    void copyLinear(Vulkan::CommandBufferHandle& command, const Vulkan::Buffer& target,
                    const uint32_t (&from)[5]) {
        command->buffer_barrier(
            *depthVram_, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
        command->buffer_barrier(target, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                                VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                                VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        command->set_program(depthProgram_);
        command->set_storage_buffer(0, 0, *depthVram_);
        command->set_storage_buffer(0, 1, target);
        command->push_constants(from, 0, sizeof(from));
        command->dispatch((from[3] + 7u) / 8u, (from[4] + 7u) / 8u, 1);
    }
    // The Z buffer of the shown frame: kept earlier, or still in place until the next frame.
    void snapshotDepth() {
        depthWidth_ = depthHeight_ = 0;
        const bool kept = std::exchange(nextDepthReady_, false);
        const bool overlay = std::exchange(sceneReady_, false) && sceneBase_ == colorBase_;
        if (!depthReadable())
            return;
        const uint32_t width = depthSource_[3], height = depthSource_[4];
        auto command = device_.request_command_buffer();
        if (kept) {
            std::swap(depth_, nextDepth_);
            command->buffer_barrier(
                *depth_, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
        } else {
            copyDepth(command, *depth_);
        }
        if (overlay && maskProgram_ && colorPsm_ <= 1u) { // PSMCT32 or PSMCT24
            const MaskControls controls{colorBase_, colorStride_, width, height};
            const VkPipelineStageFlags2 compute = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
            command->barrier(compute, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT, compute,
                             VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                                 VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
            command->set_program(maskProgram_);
            command->set_storage_buffer(0, 0, *depthVram_);
            command->set_storage_buffer(0, 1, *depth_);
            command->set_storage_buffer(0, 2, *scene_);
            command->push_constants(&controls, 0, sizeof(controls));
            command->dispatch((width + 7u) / 8u, (height + 7u) / 8u, 1);
        }
        command->buffer_barrier(
            *depth_, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_STORAGE_READ_BIT);
        device_.submit(command);
        depthWidth_ = width;
        depthHeight_ = height;
    }
    // Once per present: a new game frame, or the repeated one that shows the camera halfway to
    // the next update.
    void prepareWarp() {
        namespace warp = reo::performance::warp;
        const uint32_t fbp = warp::scanout_fbp.load(std::memory_order_relaxed);
        const bool repeat = fbp == warpLastFbp_;
        warpLastFbp_ = fbp;
        if (!repeat) {
            const uint64_t shown = warp::shown_serial(scanoutTick_);
            warpFlipSerial_ = shown ? shown + warp::lag() : 0;
            // The serial stays 0 until the modern camera publishes a view.
            if (warp::current_serial() && warp::enabled())
                snapshotDepth();
        }
        warpApplied_ =
            warp::test(warp_) || warp::compute(repeat, warpFlipSerial_, depthWidth_ != 0, warp_);
        static const bool log = [] {
            const char* value = std::getenv("REO_CAMERA_WARP_LOG");
            return value && *value == '1';
        }();
        static uint64_t repeats = 0, applied = 0;
        repeats += repeat && warpFlipSerial_;
        applied += warpApplied_;
        if (log && submitted_ % 300 == 0)
            std::fprintf(stderr, "[CAMERA-WARP] repeats=%llu applied=%llu mode=%u depth=%ux%u\n",
                         (unsigned long long)repeats, (unsigned long long)applied, warp_.mode,
                         depthWidth_, depthHeight_);
    }
    // A frame that is not shown still returns a fence ordering the reuse of its source.
    Vulkan::Fence skip(const Vulkan::ImageHandle& source) {
        auto command = device_.request_command_buffer();
        command->image_barrier(*source, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                               VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
                               VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
                               VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_READ_BIT);
        Vulkan::Fence complete;
        device_.submit(command, &complete);
        return complete;
    }

  public:
    ResidentXlibPresenter(Vulkan::Device& device, const std::vector<uint32_t>& vertex,
                          const std::vector<uint32_t>& fragment)
        : device_(device) {
        if (vertex.empty() || fragment.empty())
            throw std::invalid_argument("Empty Linux presentation shader");
        Vulkan::ResourceLayout vs{}, fs{};
        fs.sets[0].sampled_image_mask = fs.sets[0].fp_mask = 1;
        fs.sets[0].meta[0].array_size = 1;
        fs.sets[0].storage_buffer_mask = 2u;
        fs.sets[0].meta[1].array_size = 1;
        fs.output_mask = 1;
        fs.push_constant_size = sizeof(Parameters);
        program_ = device_.request_program(vertex.data(), vertex.size() * 4, fragment.data(),
                                           fragment.size() * 4, &vs, &fs);
        if (!program_)
            throw std::runtime_error("Linux presentation shader unavailable");
        const char* aa = std::getenv("REO_POST_AA");
        if (aa && std::strcmp(aa, "smaa") == 0)
            smaa_ = std::make_unique<ResidentSmaa>(device_, vertex, uint32_t(sizeof(Parameters)));
        createDepth();
    }
    ResidentXlibPresenter(const ResidentXlibPresenter&) = delete;
    ~ResidentXlibPresenter() {
        destroySurface();
        if (display_)
            XCloseDisplay(display_);
    }
    void setDepthSource(const Vulkan::Buffer* vram, uint32_t base, uint32_t stride, uint32_t psm,
                        uint32_t width, uint32_t height) {
        depthVram_ = vram;
        const uint32_t source[5] = {base, stride, psm, width, height};
        std::copy(std::begin(source), std::end(source), depthSource_);
    }
    // The game is about to clear the Z buffer of a frame it has not shown yet. All drawing
    // before that is submitted.
    void keepDepth() {
        if (nextDepthReady_ || !reo::performance::warp::enabled() ||
            !reo::performance::warp::current_serial() || !depthReadable())
            return;
        auto command = device_.request_command_buffer();
        copyDepth(command, *nextDepth_);
        device_.submit(command);
        nextDepthReady_ = true;
    }
    // Whether the first flat drawing over the scene comes next: the picture has to be kept.
    bool sceneWanted() const {
        return !sceneReady_ && maskProgram_ && reo::performance::warp::enabled() && depthReadable();
    }
    // All drawing of the scene is submitted.
    void keepScene(uint32_t base, uint32_t stride) {
        auto command = device_.request_command_buffer();
        copyLinear(command, *scene_,
                   {base, stride, 0 /* PSMCT32 */, depthSource_[3], depthSource_[4]});
        device_.submit(command);
        sceneBase_ = base;
        sceneReady_ = true;
    }
    // More of the scene was drawn. Once its Z buffer is kept, only flat drawings follow.
    void sceneDrawn() {
        if (!nextDepthReady_)
            sceneReady_ = false;
    }
    void setScanoutTick(uint64_t tick) {
        scanoutTick_ = tick;
    }
    void setColorSource(uint32_t base, uint32_t stride, uint32_t psm) {
        colorBase_ = base;
        colorStride_ = stride;
        colorPsm_ = psm;
    }
    void attach(uintptr_t window, unsigned width, unsigned height) {
        if (!window || !width || !height || width > 16384 || height > 16384)
            throw std::invalid_argument("Invalid Linux presentation target");
        if (!outdated_ && window_ == window && requestedWidth_ == width &&
            requestedHeight_ == height)
            return;
        destroySwapchain();
        if (window_ != window || !surface_) {
            destroySurface();
            createSurface(window);
        }
        VkSurfaceCapabilitiesKHR capabilities{};
        require(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(device_.get_physical_device(), surface_,
                                                          &capabilities),
                "Surface capabilities");
        if (!(capabilities.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
            throw std::runtime_error("The Linux surface cannot receive GPU rendering");
        uint32_t count = 0;
        require(vkGetPhysicalDeviceSurfaceFormatsKHR(device_.get_physical_device(), surface_,
                                                     &count, nullptr),
                "Surface format count");
        std::vector<VkSurfaceFormatKHR> formats(count);
        require(vkGetPhysicalDeviceSurfaceFormatsKHR(device_.get_physical_device(), surface_,
                                                     &count, formats.data()),
                "Surface formats");
        VkFormat format = VK_FORMAT_UNDEFINED;
        for (const auto& entry : formats)
            if ((entry.format == VK_FORMAT_B8G8R8A8_UNORM ||
                 entry.format == VK_FORMAT_R8G8B8A8_UNORM || entry.format == VK_FORMAT_UNDEFINED) &&
                entry.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                format =
                    entry.format == VK_FORMAT_UNDEFINED ? VK_FORMAT_B8G8R8A8_UNORM : entry.format;
                break;
            }
        if (format == VK_FORMAT_UNDEFINED)
            throw std::runtime_error("Linux presentation requires a byte-preserving UNORM surface");
        VkExtent2D extent = capabilities.currentExtent;
        if (extent.width == std::numeric_limits<uint32_t>::max())
            extent = {std::clamp(width, capabilities.minImageExtent.width,
                                 capabilities.maxImageExtent.width),
                      std::clamp(height, capabilities.minImageExtent.height,
                                 capabilities.maxImageExtent.height)};
        uint32_t imageCount = std::max(3u, capabilities.minImageCount);
        if (capabilities.maxImageCount)
            imageCount = std::min(imageCount, capabilities.maxImageCount);
        VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
        info.surface = surface_;
        info.minImageCount = imageCount;
        info.imageFormat = format;
        info.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        info.imageExtent = extent;
        info.imageArrayLayers = 1;
        info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.preTransform = capabilities.currentTransform;
        info.compositeAlpha = static_cast<VkCompositeAlphaFlagBitsKHR>(
            capabilities.supportedCompositeAlpha & (~capabilities.supportedCompositeAlpha + 1u));
        // Guest VBlank remains the simulation clock. FIFO is the universal WSI fallback.
        uint32_t modeCount = 0;
        require(vkGetPhysicalDeviceSurfacePresentModesKHR(device_.get_physical_device(), surface_,
                                                          &modeCount, nullptr),
                "Present mode count");
        std::vector<VkPresentModeKHR> modes(modeCount);
        require(vkGetPhysicalDeviceSurfacePresentModesKHR(device_.get_physical_device(), surface_,
                                                          &modeCount, modes.data()),
                "Present modes");
        info.presentMode = configuredPresentMode(modes);
        info.clipped = VK_TRUE;
        const auto& table = device_.get_device_table();
        require(table.vkCreateSwapchainKHR(device_.get_device(), &info, nullptr, &swapchain_),
                "Linux swapchain");
        require(table.vkGetSwapchainImagesKHR(device_.get_device(), swapchain_, &count, nullptr),
                "Swapchain image count");
        std::vector<VkImage> handles(count);
        require(
            table.vkGetSwapchainImagesKHR(device_.get_device(), swapchain_, &count, handles.data()),
            "Swapchain images");
        for (auto handle : handles) {
            auto imageInfo =
                Vulkan::ImageCreateInfo::render_target(extent.width, extent.height, format);
            imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            imageInfo.initial_layout = VK_IMAGE_LAYOUT_UNDEFINED;
            auto image = device_.wrap_image(imageInfo, handle);
            if (!image)
                throw std::runtime_error("Cannot wrap Linux swapchain image");
            Vulkan::ImageViewCreateInfo viewInfo{};
            viewInfo.image = image.get();
            viewInfo.format = format;
            viewInfo.view_type = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.levels = 1;
            viewInfo.layers = 1;
            auto view = device_.create_image_view(viewInfo);
            if (!view)
                throw std::runtime_error("Cannot create Linux swapchain image view");
            images_.push_back(std::move(image));
            views_.push_back(std::move(view));
        }
        presented_.resize(images_.size());
        window_ = window;
        width_ = extent.width;
        height_ = extent.height;
        requestedWidth_ = width;
        requestedHeight_ = height;
        if (smaa_)
            smaa_->resize(width_, height_);
        outdated_ = false;
    }
    Vulkan::Fence present(const Vulkan::ImageHandle& source, bool = false, bool linear = false,
                          unsigned retries = 0) {
        if (!source || !swapchain_)
            throw std::invalid_argument("Missing native Linux scanout");
        const auto& description = source->get_create_info();
        if (description.format != VK_FORMAT_R8G8B8A8_UNORM &&
            description.format != VK_FORMAT_B8G8R8A8_UNORM)
            throw std::runtime_error("Linux presentation requires merged UNORM bytes");
        // Before the acquisition: a skipped frame still counts as a flip.
        if (retries == 0)
            prepareWarp();
        auto acquire = device_.request_legacy_semaphore();
        uint32_t index = 0;
        const auto& table = device_.get_device_table();
        // Never wait for an image. Wayland compositors return the images of a window on a
        // hidden workspace about once a second, and a FIFO wait would hold the GS thread, and
        // the game waiting for its frames, until the window is shown again. A frame with no
        // free image is skipped; NVIDIA reports VK_TIMEOUT for it even with a zero timeout.
        auto result = table.vkAcquireNextImageKHR(device_.get_device(), swapchain_, 0,
                                                  acquire->get_semaphore(), VK_NULL_HANDLE, &index);
        if (result == VK_NOT_READY || result == VK_TIMEOUT)
            return skip(source);
        if (result == VK_ERROR_OUT_OF_DATE_KHR) {
            if (retries >= 2)
                throw std::runtime_error("Linux surface changed repeatedly during acquisition");
            outdated_ = true;
            attach(window_, requestedWidth_, requestedHeight_);
            return present(source, false, linear, retries + 1);
        }
        if (result != VK_SUBOPTIMAL_KHR)
            require(result, "Acquire Linux swapchain image");
        outdated_ = result == VK_SUBOPTIMAL_KHR;
        acquire->signal_external();
        acquire->set_signal_is_foreign_queue();
        device_.add_wait_semaphore(Vulkan::CommandBuffer::Type::Generic, std::move(acquire),
                                   VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, true);
        // The acquire wait orders reuse of the previous presentation semaphore.
        auto priorPresent = std::move(presented_.at(index));
        auto command = device_.request_command_buffer();
        command->image_barrier(
            *source, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        if (smaa_)
            smaa_->prepare(*command, *source, program_, linear, layoutFlags());
        auto& image = images_.at(index);
        command->image_barrier(
            *image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        Vulkan::RenderPassInfo pass{};
        pass.num_color_attachments = 1;
        pass.color_attachments[0] = views_.at(index).get();
        pass.store_attachments = 1;
        command->begin_render_pass(pass);
        command->set_opaque_state();
        command->set_cull_mode(VK_CULL_MODE_NONE);
        command->set_depth_test(false, false);
        command->set_blend_enable(false);
        const char* aa = std::getenv("REO_POST_AA");
        const bool fxaa = aa && std::strcmp(aa, "fxaa") == 0;
        if (smaa_) {
            smaa_->bindBlend(*command);
            command->set_storage_buffer(0, 2, *depth_);
        } else {
            command->set_program(program_);
            command->set_storage_buffer(0, 1, *depth_);
            command->set_texture(0, 0, source->get_view(),
                                 (linear || fxaa) ? Vulkan::StockSampler::LinearClamp
                                                  : Vulkan::StockSampler::NearestClamp);
        }
        const uint32_t color = (colorPercent("REO_BRIGHTNESS", 0.5f, 1.5f) << 8u) |
                               (colorPercent("REO_GAMMA", 0.5f, 2.0f) << 16u);
        Parameters parameters{description.width, description.height, width_, height_,
                                    (linear ? 1u : 0u) | (fxaa ? 2u : 0u) | color | layoutFlags()};
        if (reo::performance::enabled()) {
            const auto now = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch()).count());
            const auto reading = performance_.sample(now, submitted_,
                reo::performance::updates.load(std::memory_order_relaxed));
            parameters.fps = reading.fps | 0x80000000u;
            parameters.frameMs = reading.frameMs;
            parameters.ups = reading.ups;
            const char* diagnostic = std::getenv("REO_PERFORMANCE_DIAG");
            if (diagnostic && diagnostic[0] == '1' && submitted_ % 120 == 0)
                std::fprintf(stderr, "[PERFORMANCE-OVERLAY] fps=%.1f frame_ms=%.1f ups=%.1f\n",
                    reading.fps / 10.0, reading.frameMs / 10.0, reading.ups / 10.0);
        }
        if (reo::performance::crosshair_visible())
            parameters.fps |= 0x40000000u;
        if (warpApplied_) {
            std::memcpy(parameters.warp, warp_.rows, sizeof(parameters.warp));
            std::memcpy(parameters.warpParams, warp_.params, sizeof(parameters.warpParams));
            parameters.warpInfo[0] = warp_.mode;
            parameters.warpInfo[1] = depthWidth_;
            parameters.warpInfo[2] = depthHeight_;
        }
        command->push_constants(&parameters, 0, sizeof(parameters));
        command->draw(3);
        command->end_render_pass();
        command->image_barrier(
            *image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
        device_.submit(command);
        auto release = device_.request_legacy_semaphore();
        Vulkan::Fence complete;
        device_.submit_empty(Vulkan::CommandBuffer::Type::Generic, &complete, release.get());
        const VkSemaphore signal = release->get_semaphore();
        VkPresentInfoKHR presentInfo{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        presentInfo.waitSemaphoreCount = 1;
        presentInfo.pWaitSemaphores = &signal;
        presentInfo.swapchainCount = 1;
        presentInfo.pSwapchains = &swapchain_;
        presentInfo.pImageIndices = &index;
        result = table.vkQueuePresentKHR(queue(), &presentInfo);
        release->wait_external();
        presented_[index] = std::move(release);
        if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
            outdated_ = true;
        else
            require(result, "Linux queue presentation");
        heldSource_ = source;
        ++submitted_;
        return complete;
    }
    void retireSource() {
        heldSource_.reset();
    }
    uint64_t submittedFrames() const {
        return submitted_;
    }
    std::vector<uint8_t> diagnosticShaderOutput() {
        throw std::runtime_error("Linux swapchain diagnostic capture is not implemented");
    }
};
} // namespace reo_gpu_present
