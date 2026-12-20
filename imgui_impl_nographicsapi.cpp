#include "imgui/imgui.h"
#ifndef IMGUI_DISABLE
#include "imgui_impl_nographicsapi.h"

// Clang/GCC warnings with -Weverything
#if defined(__clang__)
#pragma clang diagnostic ignored "-Wold-style-cast"         // warning: use of old-style cast                            // yes, they are more terse.
#endif

IMGUI_IMPL_API bool ImGui_ImplNoGraphicsAPI_Init()
{
    ImGui_ImplNoGraphicsAPIPlatform_Init();
    ImGui_ImplNoGraphicsAPIRender_Init();
    return true;
}

IMGUI_IMPL_API void ImGui_ImplNoGraphicsAPI_Shutdown()
{
    ImGui_ImplNoGraphicsAPIRender_Shutdown();
    ImGui_ImplNoGraphicsAPIPlatform_Shutdown();
}

IMGUI_IMPL_API void ImGui_ImplNoGraphicsAPI_NewFrame()
{
    ImGui_ImplNoGraphicsAPIPlatform_NewFrame();
    ImGui_ImplNoGraphicsAPIRender_NewFrame();
}

IMGUI_IMPL_API bool ImGui_ImplNoGraphicsAPIPlatform_Init()
{
    ImGuiIO& io = ImGui::GetIO();
    io.BackendFlags |= ImGuiBackendFlags_HasMouseCursors;
    return true;
}

IMGUI_IMPL_API void ImGui_ImplNoGraphicsAPIPlatform_Shutdown()
{
    ImGuiIO& io = ImGui::GetIO();
    io.BackendFlags &= ~ImGuiBackendFlags_HasMouseCursors;
}

IMGUI_IMPL_API void ImGui_ImplNoGraphicsAPIPlatform_NewFrame()
{
    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2(1920, 1080);
    io.DeltaTime = 1.0f / 60.0f;
}

IMGUI_IMPL_API bool ImGui_ImplNoGraphicsAPIRender_Init()
{
    ImGuiIO& io = ImGui::GetIO();
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
    return true;
}

IMGUI_IMPL_API void ImGui_ImplNoGraphicsAPIRender_Shutdown()
{
    ImGuiIO& io = ImGui::GetIO();
    io.BackendFlags &= ~ImGuiBackendFlags_RendererHasVtxOffset;
    io.BackendFlags &= ~ImGuiBackendFlags_RendererHasTextures;
}

IMGUI_IMPL_API void ImGui_ImplNoGraphicsAPIRender_NewFrame()
{
}

static void ImGui_ImplNoGraphicsAPIRender_UpdateTexture(ImTextureData* tex)
{
    if (tex->Status == ImTextureStatus_WantCreate || tex->Status == ImTextureStatus_WantDestroy)
        tex->SetStatus(ImTextureStatus_OK);
    if (tex->Status == ImTextureStatus_WantDestroy)
    {
        tex->SetTexID(ImTextureID_Invalid);
        tex->SetStatus(ImTextureStatus_Destroyed);
    }
}

IMGUI_IMPL_API void ImGui_ImplNoGraphicsAPIRender_RenderDrawData(ImDrawData* draw_data)
{
    if (draw_data->Textures != nullptr)
        for (ImTextureData* tex : *draw_data->Textures)
            if (tex->Status != ImTextureStatus_OK)
                ImGui_ImplNoGraphicsAPIRender_UpdateTexture(tex);
}

#endif // #ifndef IMGUI_DISABLE
