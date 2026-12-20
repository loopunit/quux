#pragma once
#include "imgui/imgui.h"      // IMGUI_IMPL_API
#ifndef IMGUI_DISABLE

IMGUI_IMPL_API bool     ImGui_ImplNoGraphicsAPI_Init();
IMGUI_IMPL_API void     ImGui_ImplNoGraphicsAPI_Shutdown();
IMGUI_IMPL_API void     ImGui_ImplNoGraphicsAPI_NewFrame();

IMGUI_IMPL_API bool     ImGui_ImplNoGraphicsAPIPlatform_Init();
IMGUI_IMPL_API void     ImGui_ImplNoGraphicsAPIPlatform_Shutdown();
IMGUI_IMPL_API void     ImGui_ImplNoGraphicsAPIPlatform_NewFrame();

IMGUI_IMPL_API bool     ImGui_ImplNoGraphicsAPIRender_Init();
IMGUI_IMPL_API void     ImGui_ImplNoGraphicsAPIRender_Shutdown();
IMGUI_IMPL_API void     ImGui_ImplNoGraphicsAPIRender_NewFrame();
IMGUI_IMPL_API void     ImGui_ImplNoGraphicsAPIRender_RenderDrawData(ImDrawData* draw_data);

#endif // #ifndef IMGUI_DISABLE
