// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The OpenTMF authors. The plugin SDK headers are MIT (docs/plugin-api/LICENSE); the rest of
// OpenTMF is GPLv3.
// opentmf_imgui.h - attach a plugin's Dear ImGui copy to OpenTMF's context (C++ only). DRAFT rev. 2, 20.12.2026.
//
// Same idea as horizon_imgui.h: every plugin library links its own static Dear ImGui 1.91.5 and therefore has its
// own global "current context" (GImGui) and, with a static C/C++ runtime, its own heap. Once in otmf_plugin_init a
// plugin must
//   1. check that it was built with exactly the host's ImGui (version number AND struct layout),
//   2. use the host's allocator (memory ImGui allocates in the plugin is freed by the host and back),
//   3. make the host's context current.
// otmf_imgui_attach() does all three. It is platform neutral: Windows x64 and Android arm64 / Linux x86_64 alike.
//
// Linux/Android (ELF) only: build the plugin with -fvisibility=hidden, -Wl,--exclude-libs,ALL and -Wl,-Bsymbolic and
// link libc++ statically (ANDROID_STL=c++_static), so its ImGui symbols can never interpose with the host's copy. The
// host loads plugins with RTLD_NOW | RTLD_LOCAL. Windows needs nothing extra (DLL symbols are per module).
//
// Include imgui.h before this header. Keep the default imconfig.h: in 1.91.5 ImTextureID is ImU64, which is what
// create_texture_rgba returns.
#pragma once

#include "opentmf_plugin.h"

#ifndef IMGUI_VERSION_NUM
#error "include imgui.h before opentmf_imgui.h"
#endif

#if IMGUI_VERSION_NUM != OTMF_IMGUI_VERSION_NUM
#error "this plugin's Dear ImGui differs from OpenTMF's (OTMF_IMGUI_VERSION_NUM, 1.91.5)"
#endif

// The sizes the host reports through imgui_layout, in this order. New types are only appended.
#define OTMF_IMGUI_LAYOUT_COUNT 13u
inline void otmf_imgui_layout_mine(uint32_t out[OTMF_IMGUI_LAYOUT_COUNT]) {
    const uint32_t mine[OTMF_IMGUI_LAYOUT_COUNT] = {
        sizeof(ImGuiIO), sizeof(ImGuiStyle), sizeof(ImVec2), sizeof(ImVec4), sizeof(ImDrawVert), sizeof(ImDrawIdx),
        sizeof(ImTextureID), sizeof(ImDrawList), sizeof(ImDrawCmd), sizeof(ImFont), sizeof(ImFontGlyph),
        sizeof(ImWchar), sizeof(ImGuiTableSortSpecs)};
    for (uint32_t i = 0; i < OTMF_IMGUI_LAYOUT_COUNT; i++) out[i] = mine[i];
}

// True when the plugin may draw. On false, log it and do not draw (return early in draw_menu/draw_overlay).
inline bool otmf_imgui_attach(const OtmfHostApi* host) {
    if (!host || !host->imgui_context || !host->imgui_version || !host->imgui_layout ||
        host->imgui_version() != IMGUI_VERSION_NUM)
        return false;
    // Layout check: catches a changed imconfig.h (32-bit ImDrawIdx, ImWchar32, another ImTextureID) on either side.
    // Only the types both sides know are compared; the host must know at least the first 13.
    uint32_t sizes[OTMF_IMGUI_LAYOUT_COUNT] = {0};
    uint32_t mine[OTMF_IMGUI_LAYOUT_COUNT];
    otmf_imgui_layout_mine(mine);
    if (host->imgui_layout(sizes, OTMF_IMGUI_LAYOUT_COUNT) < OTMF_IMGUI_LAYOUT_COUNT) return false;
    for (uint32_t i = 0; i < OTMF_IMGUI_LAYOUT_COUNT; i++)
        if (sizes[i] != mine[i]) return false;
    void* allocFn = nullptr;
    void* freeFn = nullptr;
    void* user = nullptr;
    host->imgui_allocators(&allocFn, &freeFn, &user);
    if (!allocFn || !freeFn) return false;
    ImGui::SetAllocatorFunctions(reinterpret_cast<ImGuiMemAllocFunc>(allocFn),
                                 reinterpret_cast<ImGuiMemFreeFunc>(freeFn), user);
    ImGui::SetCurrentContext(static_cast<ImGuiContext*>(host->imgui_context()));
    return ImGui::GetCurrentContext() != nullptr;
}

// Same as HorizonImGuiFrame: put one at the top of a panel draw that may run inside another context (video frames,
// ABI 1.1 at the earliest). Switches to the context the host names now and back at the end of the scope.
struct OtmfImGuiFrame {
    ImGuiContext* previous;
    explicit OtmfImGuiFrame(const OtmfHostApi* host) : previous(ImGui::GetCurrentContext()) {
        ImGuiContext* now = host && host->imgui_context ? static_cast<ImGuiContext*>(host->imgui_context()) : nullptr;
        if (now && now != previous) ImGui::SetCurrentContext(now);
    }
    ~OtmfImGuiFrame() {
        if (ImGui::GetCurrentContext() != previous) ImGui::SetCurrentContext(previous);
    }
    OtmfImGuiFrame(const OtmfImGuiFrame&) = delete;
    OtmfImGuiFrame& operator=(const OtmfImGuiFrame&) = delete;
};

inline ImVec4 otmf_color(const OtmfColor& c) { return ImVec4(c.r, c.g, c.b, c.a); }

// The game's own list font (its own atlas and texture, read from the player's install), or nullptr. Latin-1 only.
inline ImFont* otmf_game_font(const OtmfHostApi* host) {
    const OtmfStyle* s = host && host->style ? host->style() : nullptr;
    return OTMF_HAS(OtmfStyle, s, font_game) ? static_cast<ImFont*>(s->font_game) : nullptr;
}

// Draws text in the game font. The font has its own texture, so a bare draw_list->AddText(font, ...) would sample the
// main atlas; this pushes the font's texture around the call (as Horizon's iconText does). ImGui::PushFont(f) is the
// other correct way (it switches the texture itself). Falls back to the current font when the game font is missing.
inline void otmf_game_text(const OtmfHostApi* host, ImDrawList* dl, float size_px, ImVec2 pos, ImU32 col,
                           const char* text, const char* text_end = nullptr) {
    ImFont* f = otmf_game_font(host);
    if (!f) {
        dl->AddText(nullptr, size_px, pos, col, text, text_end);
        return;
    }
    dl->PushTextureID(f->ContainerAtlas->TexID);
    dl->AddText(f, size_px, pos, col, text, text_end);
    dl->PopTextureID();
}

// Icons: OpenTMF merges the same Lucide subset into every font of its main atlas, with the same codepoints as
// Horizon. otmf_icons.h is generated by the Horizon side from horizon_imgui.h's HZ_ICON_* list (OTMF_ICON_<NAME>,
// OTMF_ICON_<NAME>_U8, same values) and ships with every horizon-ui-core tag; HZ_ICON_* can be used unchanged through
// the adapter.

// ImGui context settings the host fixes (a plugin must not change them): IniFilename = nullptr (panel positions are
// kept by horizon-ui-core in host.json), MouseDrawCursor set by the host (on while the plugin menu, layout mode, the bar
// or a free plugin window is open, as Horizon), clipboard through the host's
// PlatformIO.Platform_GetClipboardTextFn/SetClipboardTextFn (winit/arboard; Android: ClipboardManager), Android soft
// keyboard and IME through io.WantTextInput -> the host opens the keyboard and feeds AddInputCharacterUTF16.
