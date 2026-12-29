/* SPDX-License-Identifier: GPL-2.0-or-later
 * GUITEST's checks all run in the order set by start() in tests/guitest.c. */
#ifndef GUITEST_H
#define GUITEST_H

#include <windows.h>

/* guitest.c */
int len(const char *s);
int same(const char *a, const char *b);
void fail(int n, const char *what);
void note(const char *what);
void check_pixel(int n, HDC dc, int x, int y, COLORREF want, const char *what);
void pump(void);

/* process.c */
void child_main(HINSTANCE inst);
void launcher_main(void);
void test_processes(HINSTANCE inst);
void test_fault(void);
void test_limits(HINSTANCE inst);
void test_threads(HINSTANCE inst, HWND mine);
void hung_main(HINSTANCE inst);
void stuck_main(void);
void test_hung(HWND w);

/* sends.c */
void test_sends(void);

/* turns.c */
void test_turns(void);

/* defer.c */
void test_defer(void);

/* paints.c */
void test_paints(void);

/* scrolls.c */
void test_scrolls(void);

/* fields.c */
void test_fields(void);

/* fieldmenu.c */
void test_field_menu(void);
void menu_child_main(void);

/* clicks.c */
void test_clicks(void);

/* states.c */
void test_states(void);

/* dialogs.c */
void test_dialogs(void);

/* lists.c */
void test_lists(void);

/* texts.c */
void test_texts(void);

/* commctl.c */
void test_commctl(void);
void test_pager(void);

/* listview.c */
void test_listview(void);
void test_ccevents(void);
void test_toolkeys(void);
void test_smallctl(void);
void test_tabsizes(void);
void test_framectl(void);
void test_scrolbar(void);

/* hotkeys.c */
void test_hotkeys(void);

/* typing.c */
void test_typing(void);

/* combolook.c */
void test_combolook(void);

/* params.c */
void test_params(void);

/* moves.c */
void test_moves(void);

/* updates.c */
void test_updates(void);
/* mdi.c */
void test_saves(void);
void test_mdi(void);

/* edits.c */
void test_edits(HWND parent);

/* titles.c */
void test_titles(void);

/* frames.c */
void test_frames(HWND parent);

/* strange.c */
void test_strange(HWND parent);

/* layers.c */
void test_layers(void);

/* dde.c */
void dde_child_main(HINSTANCE inst);
void test_dde(void);

/* pointers.c */
void test_cursors(void);

/* formats.c */
void test_formats(void);
void test_mode_pointer(void);
void test_dragdrop(HWND w);

/* drawing.c */
void test_halftone(void);
int stretch_at(int i, int src, int dst, int across);     /* drawing.c */
void test_stretch_blt(void);
void test_gdi_curves(void);
void test_gdi_metafiles(void);

/* pixels.c */
DWORD palette_hash(const PALETTEENTRY *p, UINT n);
void test_system_palette(HDC dc, int indexed);
void test_rounded_shapes(HDC screen);
void test_stretch16(HDC screen);
void test_stretch8(HDC screen);
void test_comb(HDC screen);
void test_mixes(HDC screen);
void test_stretch_rows(HDC screen);
void test_from8(HDC screen);
void test_small_mixes(HDC screen);
void test_text24(HDC screen);
void test_rows16(HDC screen);
void test_dib_rows(HDC screen);
void test_brush_fills(HDC screen);
void test_pixel_colours(HDC screen);
void test_inverting(HDC screen);
void test_other_colours(HDC screen);
void test_dib_words(HDC screen);
void test_palette_windows(void);
void test_copy_around(void);
void test_screen_copies(void);

#endif
