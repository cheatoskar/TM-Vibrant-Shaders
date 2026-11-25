horizon_plugin.h and horizon_imgui.h: the Horizon Host plugin ABI 1.9 (MIT, see LICENSE),
copied from horizon-host branch theme-switch (host 0.3.3 with themes, before its commit). 1.3 = open_page, toasts, bridge and
post_present; 1.4 = ui_metrics (menu size, content scale, the room of the container a page is drawn
in); 1.5-1.7 = suspend_widgets, ghost replays, panel flags; 1.8 = themes (HorizonStyle.theme and the
fields after it, read with HORIZON_STYLE_HAS); 1.9 = the menu's glass (menu_blur, menu_tint),
font_display, select_panel, HORIZON_PANEL_OWN_TABS and HORIZON_THEME_CLASSIC. Copy them again when the ABI grows.
