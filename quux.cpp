#include <NoGraphicsAPI/NoGraphicsAPI.hpp>
#include <NoGraphicsAPIUtility/bump_allocator.hpp>
#include <NoGraphicsAPIUtility/math.hpp>
#include <NoGraphicsAPIUtility/texture_allocator.hpp>
#include <NoGraphicsAPIUtility/upload_queue.hpp>

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"
#include <errno.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client.h>

#include "imgui/imgui.h"
#include "imgui_impl_nographicsapi.h"

// Free the returned bytes after creating the PSO.
inline gpu::Span<byte> read_shader(const char* path) noexcept
{
    FILE* file = fopen(path, "rb");
    if (!file)
    {
        fprintf(stderr, "Cannot open shader: %s\n", path);
        return {};
    }
    fseek(file, 0, SEEK_END);
    const long size = ftell(file);
    rewind(file);
    if (size < 4 || size > 32 * 1024 * 1024)
    {
        fclose(file);
        return {};
    }
    byte* data = static_cast<byte*>(malloc(size_t(size)));
    const bool valid = fread(data, 1, size_t(size), file) == size_t(size);
    fclose(file);
    if (!valid)
    {
        free(data);
        return {};
    }
    return { data, uint64(size) };
}

void read_binary_file(const char* path, gpu::Span<byte> data) noexcept
{
    FILE* file = fopen(path, "rb");
    assert(file);
    fread(data.data, 1, data.size, file);
    fclose(file);
}

namespace {
    gpu::LinuxWindow native;

    struct Wayland
    {
        wl_display* display;
        wl_compositor* compositor;
        wl_surface* surface;
        wl_seat* seat;
        wl_keyboard* keyboard;
        xdg_wm_base* shell;
        xdg_surface* shell_surface;
        xdg_toplevel* toplevel;
        zxdg_decoration_manager_v1* manager;
        zxdg_toplevel_decoration_v1* decoration;
        gpu::uint32x2 size;
        bool configured, suspended, closed;
    } wl;

    void keymap(void*, wl_keyboard*, uint32, int32 fd, uint32)
    {
        close(fd);
    }
    void enter(void*, wl_keyboard*, uint32, wl_surface*, wl_array*)
    {
    }
    void leave(void*, wl_keyboard*, uint32, wl_surface*)
    {
    }
    void modifiers(void*, wl_keyboard*, uint32, uint32, uint32, uint32, uint32)
    {
    }
    void key(void*, wl_keyboard*, uint32, uint32, uint32 code, uint32 state)
    {
        if (code == KEY_ESC && state == WL_KEYBOARD_KEY_STATE_PRESSED)
            wl.closed = true;
    }

    void capabilities(void*, wl_seat* seat, uint32 flags)
    {
        if ((flags & WL_SEAT_CAPABILITY_KEYBOARD) && !wl.keyboard)
        {
            static const wl_keyboard_listener listener{ .keymap = keymap, .enter = enter, .leave = leave, .key = key, .modifiers = modifiers };
            wl.keyboard = wl_seat_get_keyboard(seat);
            wl_keyboard_add_listener(wl.keyboard, &listener, nullptr);
        }
        else if (!(flags & WL_SEAT_CAPABILITY_KEYBOARD) && wl.keyboard)
        {
            wl_keyboard_destroy(wl.keyboard);
            wl.keyboard = nullptr;
        }
    }

    void ping(void*, xdg_wm_base* shell, uint32 serial)
    {
        xdg_wm_base_pong(shell, serial);
    }

#ifdef XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION
    constexpr uint32 shell_version = XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION;
    void configure_bounds(void*, xdg_toplevel*, int32, int32)
    {
    }
    void window_capabilities(void*, xdg_toplevel*, wl_array*)
    {
    }
#else
    constexpr uint32 shell_version = 1;
#endif

    void global(void*, wl_registry* registry, uint32 name, const char* interface, uint32 version)
    {
        if (!strcmp(interface, "wl_compositor"))
            wl.compositor = static_cast<wl_compositor*>(wl_registry_bind(registry, name, &wl_compositor_interface, version < 4 ? version : 4));
        else if (!strcmp(interface, "xdg_wm_base"))
        {
            static const xdg_wm_base_listener listener{ .ping = ping };
            wl.shell = static_cast<xdg_wm_base*>(wl_registry_bind(registry, name, &xdg_wm_base_interface, version < shell_version ? version : shell_version));
            xdg_wm_base_add_listener(wl.shell, &listener, nullptr);
        }
        else if (!strcmp(interface, "wl_seat") && !wl.seat)
        {
            static const wl_seat_listener listener{ .capabilities = capabilities };
            wl.seat = static_cast<wl_seat*>(wl_registry_bind(registry, name, &wl_seat_interface, 1));
            wl_seat_add_listener(wl.seat, &listener, nullptr);
        }
        else if (!strcmp(interface, "zxdg_decoration_manager_v1"))
            wl.manager = static_cast<zxdg_decoration_manager_v1*>(wl_registry_bind(registry, name, &zxdg_decoration_manager_v1_interface, 1));
    }

    void global_remove(void*, wl_registry*, uint32)
    {
    }
    void close_toplevel(void*, xdg_toplevel*)
    {
        wl.closed = true;
    }

    void configure_toplevel(void*, xdg_toplevel*, int32 width, int32 height, [[maybe_unused]] wl_array* states)
    {
        if (width > 0)
            wl.size.x = uint32(width);
        if (height > 0)
            wl.size.y = uint32(height);
#ifdef XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION
        wl.suspended = false;
        for (size_t i = 0; i < states->size / sizeof(uint32); ++i)
            if (static_cast<const uint32*>(states->data)[i] == XDG_TOPLEVEL_STATE_SUSPENDED)
                wl.suspended = true;
#endif
    }

    void configure_surface(void*, xdg_surface* surface, uint32 serial)
    {
        xdg_surface_ack_configure(surface, serial);
        native.extent = wl.size;
        wl.configured = true;
    }

    bool open_wayland(const char* title)
    {
        static const wl_registry_listener registry_listener{ .global = global, .global_remove = global_remove };
        wl_registry* registry = wl_display_get_registry(wl.display);
        wl_registry_add_listener(registry, &registry_listener, nullptr);
        const int result = wl_display_roundtrip(wl.display);
        wl_registry_destroy(registry);
        if (result < 0 || !wl.compositor || (title && !wl.shell))
            return false;
        wl.surface = wl_compositor_create_surface(wl.compositor);
        native.display = wl.display;
        native.wayland_surface = wl.surface;
        if (!title)
            return true; // Leave the presentation test surface unmapped.

        static const xdg_surface_listener surface_listener{ .configure = configure_surface };
        static const xdg_toplevel_listener toplevel_listener{
            .configure = configure_toplevel,
            .close = close_toplevel,
#ifdef XDG_TOPLEVEL_STATE_SUSPENDED_SINCE_VERSION
            .configure_bounds = configure_bounds,
            .wm_capabilities = window_capabilities,
#endif
        };
        wl.size = native.extent;
        wl.shell_surface = xdg_wm_base_get_xdg_surface(wl.shell, wl.surface);
        xdg_surface_add_listener(wl.shell_surface, &surface_listener, nullptr);
        wl.toplevel = xdg_surface_get_toplevel(wl.shell_surface);
        xdg_toplevel_add_listener(wl.toplevel, &toplevel_listener, nullptr);
        xdg_toplevel_set_title(wl.toplevel, title);
        if (wl.manager)
        {
            wl.decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(wl.manager, wl.toplevel);
            zxdg_toplevel_decoration_v1_set_mode(wl.decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
        }
        // The first configure must be acknowledged before Vulkan can attach a buffer.
        wl_surface_commit(wl.surface);
        while (!wl.configured && !wl.closed)
            if (wl_display_dispatch(wl.display) < 0)
                return false;
        return !wl.closed;
    }

    bool pump_wayland()
    {
        while (!wl.closed)
        {
            // Vulkan shares this connection and may already have queued events for us.
            if (wl_display_prepare_read(wl.display) != 0)
            {
                if (wl_display_dispatch_pending(wl.display) < 0)
                    return false;
                continue;
            }
            pollfd fd{ .fd = wl_display_get_fd(wl.display), .events = POLLIN };
            if (wl_display_flush(wl.display) < 0)
            {
                if (errno != EAGAIN)
                {
                    wl_display_cancel_read(wl.display);
                    return false;
                }
                fd.events |= POLLOUT;
            }
            const int ready = poll(&fd, 1, wl.suspended ? -1 : 0);
            if (ready > 0 && (fd.revents & POLLIN))
            {
                if (wl_display_read_events(wl.display) < 0)
                    return false;
            }
            else
            {
                const bool interrupted = ready < 0 && errno == EINTR;
                wl_display_cancel_read(wl.display);
                if (ready == 0)
                    return true;
                if (!interrupted && !(fd.revents & POLLOUT))
                    return false;
            }
        }
        return false;
    }

    void close_wayland()
    {
        if (wl.decoration)
            zxdg_toplevel_decoration_v1_destroy(wl.decoration);
        if (wl.manager)
            zxdg_decoration_manager_v1_destroy(wl.manager);
        if (wl.toplevel)
            xdg_toplevel_destroy(wl.toplevel);
        if (wl.shell_surface)
            xdg_surface_destroy(wl.shell_surface);
        if (wl.shell)
            xdg_wm_base_destroy(wl.shell);
        if (wl.keyboard)
            wl_keyboard_destroy(wl.keyboard);
        if (wl.seat)
            wl_seat_destroy(wl.seat);
        if (wl.surface)
            wl_surface_destroy(wl.surface);
        if (wl.compositor)
            wl_compositor_destroy(wl.compositor);
        wl_display_disconnect(wl.display);
        wl = {};
    }
} // namespace

double example_time_seconds() noexcept
{
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return double(now.tv_sec) + double(now.tv_nsec) * 1.0e-9;
}

void* open_example_window(const char* title, uint32 width, uint32 height) noexcept
{
    assert(!native.display);
    native.extent = { .x = width, .y = height };

    if (getenv("WAYLAND_DISPLAY") || getenv("WAYLAND_SOCKET"))
    {
        wl.display = wl_display_connect(nullptr);
        if (wl.display)
        {
            if (open_wayland(title))
                return &native;
            close_wayland();
            native = {};
            return nullptr;
        }
    }

    fprintf(stderr, "Cannot connect to a Wayland or X11 display.\n");
    return nullptr;
}

bool pump_example_window(void*) noexcept
{
    if (wl.display)
        return pump_wayland();
    return false;
}

void close_example_window(void*& handle) noexcept
{
    if (!handle)
        return;
    if (wl.display)
        close_wayland();
    native = {};
    handle = nullptr;
}

////

#include "cube_shared.h"

namespace {
    constexpr uint64 cpu_visible_heap_size = 256 * 1024 * 1024;
    constexpr uint64 gpu_only_heap_size = 256 * 1024 * 1024;
    constexpr uint64 texture_heap_size = 256 * 1024 * 1024;
    constexpr uint64 cpu_visible_transient_frame_size = 1 * 1024 * 1024;

    constexpr uint64 texture_allocator_count = 256;
    constexpr uint64 texture_descriptor_count = 256;
    constexpr uint64 sampler_descriptor_count = 256;

    constexpr uint32 texture_width = 256;
    constexpr uint32 texture_height = 256;
    constexpr size_t texture_byte_count = size_t(texture_width) * texture_height * 4;
    constexpr float radians_per_frame = 4.0f * math::pi / 180.0f;

    constexpr CubeVertex cube_vertices[] = {
        { .position = { .x = -1.0f, .y = -1.0f, .z = -1.0f, .w = 1.0f }, .uv = { .x = 0.0f, .y = 1.0f } },
        { .position = { .x = -1.0f, .y = -1.0f, .z = 1.0f, .w = 1.0f }, .uv = { .x = 1.0f, .y = 1.0f } },
        { .position = { .x = -1.0f, .y = 1.0f, .z = 1.0f, .w = 1.0f }, .uv = { .x = 1.0f, .y = 0.0f } },
        { .position = { .x = -1.0f, .y = 1.0f, .z = -1.0f, .w = 1.0f }, .uv = { .x = 0.0f, .y = 0.0f } },

        { .position = { .x = -1.0f, .y = -1.0f, .z = -1.0f, .w = 1.0f }, .uv = { .x = 1.0f, .y = 1.0f } },
        { .position = { .x = -1.0f, .y = 1.0f, .z = -1.0f, .w = 1.0f }, .uv = { .x = 1.0f, .y = 0.0f } },
        { .position = { .x = 1.0f, .y = 1.0f, .z = -1.0f, .w = 1.0f }, .uv = { .x = 0.0f, .y = 0.0f } },
        { .position = { .x = 1.0f, .y = -1.0f, .z = -1.0f, .w = 1.0f }, .uv = { .x = 0.0f, .y = 1.0f } },

        { .position = { .x = -1.0f, .y = -1.0f, .z = -1.0f, .w = 1.0f }, .uv = { .x = 1.0f, .y = 0.0f } },
        { .position = { .x = 1.0f, .y = -1.0f, .z = -1.0f, .w = 1.0f }, .uv = { .x = 1.0f, .y = 1.0f } },
        { .position = { .x = 1.0f, .y = -1.0f, .z = 1.0f, .w = 1.0f }, .uv = { .x = 0.0f, .y = 1.0f } },
        { .position = { .x = -1.0f, .y = -1.0f, .z = 1.0f, .w = 1.0f }, .uv = { .x = 0.0f, .y = 0.0f } },

        { .position = { .x = -1.0f, .y = 1.0f, .z = -1.0f, .w = 1.0f }, .uv = { .x = 1.0f, .y = 0.0f } },
        { .position = { .x = -1.0f, .y = 1.0f, .z = 1.0f, .w = 1.0f }, .uv = { .x = 0.0f, .y = 0.0f } },
        { .position = { .x = 1.0f, .y = 1.0f, .z = 1.0f, .w = 1.0f }, .uv = { .x = 0.0f, .y = 1.0f } },
        { .position = { .x = 1.0f, .y = 1.0f, .z = -1.0f, .w = 1.0f }, .uv = { .x = 1.0f, .y = 1.0f } },

        { .position = { .x = 1.0f, .y = 1.0f, .z = -1.0f, .w = 1.0f }, .uv = { .x = 1.0f, .y = 0.0f } },
        { .position = { .x = 1.0f, .y = 1.0f, .z = 1.0f, .w = 1.0f }, .uv = { .x = 0.0f, .y = 0.0f } },
        { .position = { .x = 1.0f, .y = -1.0f, .z = 1.0f, .w = 1.0f }, .uv = { .x = 0.0f, .y = 1.0f } },
        { .position = { .x = 1.0f, .y = -1.0f, .z = -1.0f, .w = 1.0f }, .uv = { .x = 1.0f, .y = 1.0f } },

        { .position = { .x = -1.0f, .y = -1.0f, .z = 1.0f, .w = 1.0f }, .uv = { .x = 0.0f, .y = 1.0f } },
        { .position = { .x = 1.0f, .y = -1.0f, .z = 1.0f, .w = 1.0f }, .uv = { .x = 1.0f, .y = 1.0f } },
        { .position = { .x = 1.0f, .y = 1.0f, .z = 1.0f, .w = 1.0f }, .uv = { .x = 1.0f, .y = 0.0f } },
        { .position = { .x = -1.0f, .y = 1.0f, .z = 1.0f, .w = 1.0f }, .uv = { .x = 0.0f, .y = 0.0f } },
    };

    constexpr uint16 cube_indices[] = {
        0, 1, 2, 2, 3, 0, 4, 5, 6, 6, 7, 4, 8, 9, 10, 10, 11, 8, 12, 13, 14, 14, 15, 12, 16, 17, 18, 18, 19, 16, 20, 21, 22, 22, 23, 20,
    };

    constexpr size_t cube_vertex_count = sizeof(cube_vertices) / sizeof(cube_vertices[0]);
    constexpr uint32 cube_index_count = uint32(sizeof(cube_indices) / sizeof(cube_indices[0]));

    gpu::PSO* load_graphics_pso(gpu::Device* device, const char* vert_shader, const char* frag_shader)
    {
        const gpu::Span<byte> vertex_code = read_shader(vert_shader);
        const gpu::Span<byte> fragment_code = read_shader(frag_shader);
        gpu::PSO* new_pso = gpu::create_graphics_pso(
            device,
            {
                .vertex = { .code = { vertex_code.data, vertex_code.size }, .entry_point = "vertexMain" },
                .fragment = { .code = { fragment_code.data, fragment_code.size }, .entry_point = "fragmentMain" },
                .color_targets = { { .format = gpu::Format::bgra8_srgb } },
                .depth_format = gpu::Format::d32_float,
                .rasterization = { .cull = gpu::CullMode::clockwise },
            }
        );
        free(fragment_code.data);
        free(vertex_code.data);
        return new_pso;
    }

} // namespace

int main()
{
    constexpr uint32 width = 512;
    constexpr uint32 height = 512;

    void* window = open_example_window("NoGraphicsAPI triangle", width, height);
    if (!window)
    {
        return 1;
    }

    gpu::Device* device = gpu::create_device({ .window = window, .swapchain_format = gpu::Format::bgra8_srgb }).device;
    if (!device)
    {
        close_example_window(window);
        return 1;
    }

    const gpu::DeviceCaps& caps = get_device_caps(device);
    printf("Using %s\n", caps.device_name);

    //

    gpu::TimelinePoint latest_completion{ .semaphore = gpu::create_timeline_semaphore(device) };

    // Shaders
    gpu::PSO* cube_pso = load_graphics_pso(device, "cube.vert.shader", "cube.frag.shader");
    if (!cube_pso)
    {
        gpu::destroy_device(device);
        close_example_window(window);
        return 1;
    }

    // GPU resources
    gpu::CommandPool* command_pools[] = { gpu::create_command_pool(device), gpu::create_command_pool(device) };
    gpu::CommandBuffer* texture_commands = gpu::begin_commands(command_pools[0]);

    gpu::UploadQueue upload_queue(device);

    gpu::GpuHeap cpu_visible_heap = gpu::create_gpu_heap(device, cpu_visible_heap_size, gpu::MemoryType::cpu_visible);
    gpu::GpuHeap gpu_only_heap = gpu::create_gpu_heap(device, gpu_only_heap_size, gpu::MemoryType::gpu_only);
    gpu::TextureHeap texture_heap = gpu::create_texture_heap(device, texture_heap_size);
    gpu::TextureDescriptorHeap* texture_descriptor_heap = gpu::create_texture_descriptor_heap(device, texture_descriptor_count);
    gpu::SamplerDescriptorHeap* sampler_descriptor_heap = gpu::create_sampler_descriptor_heap(device, sampler_descriptor_count);

    gpu::TextureAllocator texture_allocator(device, texture_heap, texture_allocator_count);
    gpu::BumpAllocator cpu_visible_allocator(cpu_visible_heap.range);
    gpu::BumpAllocator gpu_only_allocator(gpu_only_heap.range);

    // Allocate cpu-gpu resources
    const gpu::GpuCpuRange<byte> cpu_visible_transient_frame_ranges[2]{ cpu_visible_allocator.allocate(cpu_visible_transient_frame_size),
                                                                        cpu_visible_allocator.allocate(cpu_visible_transient_frame_size) };

    // Allocate gpu resources
    const gpu::GpuCpuRange<CubeVertex> vertex_allocation = gpu_only_allocator.allocate<CubeVertex>(cube_vertex_count);
    const gpu::GpuCpuRange<uint16> index_allocation = gpu_only_allocator.allocate<uint16>(cube_index_count);

    gpu::PlacedTexture texture = texture_allocator.allocate(
        {
            .extent = { .x = texture_width, .y = texture_height, .z = 1 },
            .format = gpu::Format::rgba8_srgb,
            .usage = gpu::TextureUsage::sampled | gpu::TextureUsage::transfer_destination,
        }
    );

    // Creating the texture is a prerequisite to uploading the texture
    gpu::initialize_texture(texture_commands, texture.texture);
    gpu::write_texture_descriptor(texture_descriptor_heap, 0, texture.texture, gpu::TextureDescriptorType::sampled);
    gpu::write_sampler_descriptor(
        sampler_descriptor_heap,
        0,
        {
            .min_filter = gpu::Filter::nearest,
            .mag_filter = gpu::Filter::nearest,
            .address_u = gpu::AddressMode::clamp_to_edge,
            .address_v = gpu::AddressMode::clamp_to_edge,
        }
    );
    gpu::end_commands(texture_commands);

    latest_completion.value++;
    gpu::submit(device, { .commands = { texture_commands }, .completion = latest_completion });

    // Uploading
    byte* texture_bytes = new byte[texture_byte_count];
    read_binary_file("lunarg_logo_256x256.rgba8", gpu::Span<byte>(texture_bytes, texture_byte_count));
    upload_queue.upload_texture(texture.texture, { texture_bytes, texture_byte_count });
    delete[] texture_bytes; // the local data doesn't need to stick around

    upload_queue.upload_buffer(gpu::gpu_range(index_allocation), { cube_indices, sizeof(cube_indices) });
    upload_queue.upload_buffer(gpu::gpu_range(vertex_allocation), { cube_vertices, sizeof(cube_vertices) });

    upload_queue.wait();
    upload_queue.destroy();

    // Persistent frame data
    uint64 frame_index = 0;
    const float4x4 view = math::look_at_rh({ .x = 0.0f, .y = 3.0f, .z = 5.0f }, { .x = 0.0f, .y = 0.0f, .z = 0.0f }, { .x = 0.0f, .y = 1.0f, .z = 0.0f });

    //

    IMGUI_CHECKVERSION();

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();

    // Setup Dear ImGui style
    ImGuiStyle& style = ImGui::GetStyle();
    ImGui::StyleColorsDark();
    // ImGui::StyleColorsLight();
    // style.FontSizeBase = 16.0f;           // Default to 13.0f when unspecified, which allows crisp legacy font for non-4K screens.
    style.FrameRounding = 3.0f;
    style.GrabRounding = 3.0f;

    ImGui_ImplNoGraphicsAPIPlatform_Init();
    ImGui_ImplNoGraphicsAPIRender_Init();

    //

    while (pump_example_window(window))
    {
        // Transient frame data
        gpu::PlacedTexture depth{};
        gpu::RenderView* depth_render_view = nullptr;
        gpu::uint32x2 depth_extent{};

        // Block until a frame is availiable
        if (latest_completion.value >= 2)
        {
            gpu::wait_timeline({ .semaphore = latest_completion.semaphore, .value = latest_completion.value - 1 });
        }

        // Update imgui
        ImGui_ImplNoGraphicsAPIPlatform_NewFrame();
        ImGui_ImplNoGraphicsAPIRender_NewFrame();
        ImGui::NewFrame();
        ImGui::ShowDemoWindow(nullptr);
        ImGui::Render(); // TODO: get the draw data and upload buffers

        // Allocators for the frame
        gpu::BumpAllocator cpu_visible_transient_frame_data(
            cpu_visible_transient_frame_ranges[latest_completion.value % 2],
            gpu::get_device_caps(device).root_alignment
        );

        // Commands for the frame
        gpu::CommandPool* command_pool = command_pools[latest_completion.value % 2];
        gpu::reset_command_pool(command_pool);
        gpu::CommandBuffer* commands = gpu::begin_commands(command_pool);

        // Acquire the frame's swapchain
        // frame.extent should match what imgui was updated with
        const gpu::SwapchainFrame frame = gpu::acquire(commands);
        if (!frame.render_view)
        {
            continue;
        }

        // Handle window resize
        if (frame.extent.x != depth_extent.x || frame.extent.y != depth_extent.y)
        {
            if (depth.texture)
            {
                gpu::wait_timeline(latest_completion);
            }
            gpu::destroy_render_view(depth_render_view);

            // TODO: couldn't we simply skip the reallocation if the next size is smaller?
            // it would need reinitilization still
            texture_allocator.free(depth);
            depth = texture_allocator.allocate(
                {
                    .extent = { .x = frame.extent.x, .y = frame.extent.y, .z = 1 },
                    .format = gpu::Format::d32_float,
                    .usage = gpu::TextureUsage::depth_stencil_attachment,
                }
            );
            gpu::initialize_texture(commands, depth.texture);
            depth_render_view = gpu::create_render_view(depth.texture);
            depth_extent = frame.extent;
        }

        // Set descriptors for the cube's texture
        gpu::set_texture_descriptor_heap(commands, texture_descriptor_heap);
        gpu::set_sampler_descriptor_heap(commands, sampler_descriptor_heap);

        // Execution order barrier
        gpu::barrier(
            commands,
            gpu::Stage::depth_stencil_tests,
            gpu::Access::depth_stencil_write,
            gpu::Stage::depth_stencil_tests,
            gpu::Access::depth_stencil_write
        );

        // Begin render commands
        gpu::begin_render_pass(
        commands, {
                      .colors = {{
                          .render_view = frame.render_view,
                          .load = gpu::LoadOp::clear,
                          .clear = {.x = 0.2f, .y = 0.2f, .z = 0.2f, .w = 0.2f},
                      }},
                      .depth =
                          {
                              .render_view = depth_render_view,
                              .load = gpu::LoadOp::clear,
                              .store = gpu::StoreOp::discard,
                          },
                  });

        gpu::set_depth_stencil(commands, { .depth_test = true, .depth_write = true });
        gpu::bind_pso(commands, cube_pso);

        // Draw the cube
        float4x4 projection = math::perspective_rh_zo(45.0f * math::pi / 180.0f, float(frame.extent.x) / float(frame.extent.y), 0.1f, 100.0f);
        projection.rows[1].y = -projection.rows[1].y;
        const gpu::GpuCpuRange<CubeRootArguments> root = cpu_visible_transient_frame_data.allocate_root<CubeRootArguments>();
        *root.cpu = {
            .vertices = vertex_allocation.gpu,
            .transform = projection * view * math::rotation_y(radians_per_frame * float(frame_index++)),
        };

        gpu::draw_indexed(commands, root.gpu, gpu::gpu_range(index_allocation), gpu::IndexType::uint16, cube_index_count);

        // Complete the render commands
        gpu::end_render_pass(commands);
        gpu::end_commands(commands);

        // Submit frame
        latest_completion.value++;
        gpu::submit_and_present(device, { .commands = { commands }, .completion = latest_completion });
    }

    wait_idle(device);

    //
    ImGui_ImplNoGraphicsAPIRender_Shutdown();
    ImGui_ImplNoGraphicsAPIPlatform_Shutdown();
    ImGui::DestroyContext();
    //

    destroy_command_pool(command_pools[1]);
    destroy_command_pool(command_pools[0]);
    destroy_timeline_semaphore(latest_completion.semaphore);

    destroy_device(device);
    close_example_window(window);
    return 0;
}
