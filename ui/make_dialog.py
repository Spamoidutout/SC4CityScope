#!/usr/bin/env python3
"""CityScope: confirmation box for the change of city (5 lines, 4 choices one above the other), built with the SC4 Maxis window kit."""
import os, sys, struct
import maxis_ui as ui

PNG_GROUP = 0x7C3A9E10
UI_GROUP = 0x7C3A9E11
DIALOG = 0x1
DIALOG_ROOT = 0x7C3A0001
TEXT_FIRST = 0x10
CAPS = (0x21, 0x22, 0x23, 0x24)   # 0.9.28: "Save and go", "Save, photograph and go", "Go without saving", "Cancel"
HITS = (0x40, 0x41, 0x42, 0x43)
BG_OUTER, BG_PANEL = 0x100, 0x110
BTNS = (0x30, 0x33, 0x36, 0x39)
# 0.9.27: loading screen of the traversals (the DLL sizes it to the game window and centres the text)
SCREEN, SCREEN_ROOT = 0x2, 0x7C3A0002
SCREEN_BG, SCREEN_TITLE, SCREEN_SUBTITLE = 0x200, 0x210, 0x211
TITLE_FONT, SUBTITLE_FONT = 'GenButton', 'GenButton'  # replaced by the DLL with the game's Arta 20 / Arta 12 (a script cannot name them)
PNG_SCREEN_BG = 0x40   # the game's background, made tileable (loading_background.png)
# 0.9.28: region view button, added by the DLL to the game's button panel (no DAT replacing the panel's UI script)
# script 3 (the button of the region panel, in place of the Internet button, 0.9.28 to test22): dropped in test23
LTEXT_GROUP = 0x7C3A9E12
T_LTEXT = 0x2026960B
# test22: CityScope menu of the region view, bottom right (the DLL places both windows from the corner of the region view
# and turns the background upside down in memory: the game's pictures are named by their key, never copied here)
MENU, MENU_ROOT, MENU_BG = 0x4, 0x7C3A0004, 0x400
MBUTTON, MBUTTON_ROOT, MBUTTON_ID = 0x5, 0x7C3A0005, 0x6F480D10
GAME_MENU_BG = (0x1ABE787D, 0x1441630D)       # 271 x 138, the game's own (menu of its top right button), shown upside down
GAME_MENU_BUTTON = (0x1ABE787D, 0x14416304)   # 240 x 46: disabled, normal, open (pressed), hover
MENU_W, MENU_H, MBUTTON_W, MBUTTON_H = 271, 138, 60, 46
SLOT_CX, SLOT_STEP, SLOT_CY = 27, 46, 22      # centres of the 5 item slots in the menu (as the game's own menu, upside down)
# id, icon file (4 states side by side), PNG instance, slot, tooltip (LTEXT instance = PNG instance - 0x50)
MENU_ITEMS = [
    (0x6F480D11, 'item_neighbors.png', 0x60, 0, 'Neighbors of the selected city|Photographs the cities around the selected city (none selected: around the last city played). Same as a right click on the CityScope button.'),
    (0x6F480D12, 'item_region.png', 0x61, 1, 'Update the region|Photographs the cities changed since their last photo, as usual (lower resolution for the cities without connections).'),
    (0x6F480D13, 'item_full.png', 0x62, 2, 'Full render|Photographs every city of the region again, at full resolution and whole at zoom 4, then builds the html maps. Long: Esc stops it.'),
    (0x6F480D14, 'item_map.png', 0x63, 3, 'Open the html map|Opens the html map of this region in your web browser.'),
    (0x6F480D15, 'item_south_view.png', 0x64, 4, 'View rotations|Now: the south view only (N). Click for the four views (up to four times longer).'),
    (0x6F480D16, 'item_four_views.png', 0x65, 4, 'View rotations|Now: the four views (4, or the ones listed in CityScope.ini). Click for the south view only.'),
]
MBUTTON_TIP, MBUTTON_TIP_LTEXT = 'CityScope|Left click: menu. Right click: photograph the neighbors of the selected city.', 0x20

D_BUTTON_W, D_BUTTON_STEP = 260, 34
DIALOG_W, DIALOG_H = 460, 156 + 3 * D_BUTTON_STEP + ui.BUTTON_H + 14
D_PANEL = (14, 14, 432, 128)
D_LINES = [(28, 24 + 20 * i, 404, 18) for i in range(5)]
D_BUTTONS = [((DIALOG_W - D_BUTTON_W) // 2, 156 + D_BUTTON_STEP * i) for i in range(4)]

def dialog_script(s):
    kids = s.frame(BG_OUTER, DIALOG_W, DIALOG_H)
    kids += s.panel(BG_PANEL, *D_PANEL)
    for i, (l, t, w, h) in enumerate(D_LINES):
        kids += s.text(TEXT_FIRST + i, l, t, w, h, ui.TEXT_FILL_PANEL)
    for (bx, by), first, cap, hit in zip(D_BUTTONS, BTNS, CAPS, HITS):
        kids += s.button(first, bx, by, cap, hit, D_BUTTON_W, 'center')
    return s.root(DIALOG_ROOT, DIALOG_W, DIALOG_H, kids, 'CityScope: change of city')

def screen_script(s):
    w, h = 1920, 1080
    kids = s.tiled(SCREEN_BG, 0, 0, w, h, PNG_SCREEN_BG)
    for wid, top, hh, font in ((SCREEN_TITLE, h // 2 - 30, 40, TITLE_FONT), (SCREEN_SUBTITLE, h // 2 + 8, 24, SUBTITLE_FONT)):
        s.font = font
        kids += s.text(wid, 0, top, w, hh, (52, 55, 74), 'center')  # centred by the game: full-width line
    s.font = 'GenButton'
    return s.root(SCREEN_ROOT, w, h, kids, 'CityScope: loading screen')

def game_button(wid, l, t, w, h, image, tip, tip_instance, style='standard', visible='yes'):
    """A button with 4 states side by side in its picture (disabled, normal, pressed, hover), as the game's own."""
    return ('   <LEGACY clsid=GZWinBtn iid=IGZWinBtn id=0x%08x %s fillcolor=(204,204,204) winflag_visible=%s '
            'winflag_enabled=yes winflag_moveable=no winflag_sizeable=no winflag_sortable=no winflag_pbuff=yes winflag_pbufftrans=yes '
            'winflag_pbufferase=yes winflag_pbuffvid=no winflag_alphablend=yes winflag_acceptfocus=yes winflag_mousetrans=no '
            'winflag_ignoremouse=no image={%08x,%08x} colorfontnormal=(0,0,0) colorfontdisabled=(0,0,0) colorfonthilited=(0,0,0) '
            'colorfontnormalbkg=(0,0,0) colorfontdisabledbkg=(0,0,0) colorfonthilitedbkg=(0,0,0) toggle=off triggerondown=off '
            'showcaption=no fill=yes autosize=no wrapcaption=no shiftcaption=yes tips=yes tipsdelay=no tipstimeout=no style=%s '
            'gutters=(0,0,0,0) tiptext="%s" tipres={%08x,%08x} tipoffsets=(0,0) tipflag=0x01000000 align=center '
            'btnclicksnd={ca47efd9,4a5c31d7} >\r\n' % (wid, ui.area(l, t, w, h), visible, image[0], image[1], style, tip, LTEXT_GROUP, tip_instance))

def menu_script(s, icon_sizes):
    """The menu (shown by the DLL on a left click): the game's background (its picture turned upside down by the DLL)
    and the 5 item slots, the last one with two icons (south view / four views), one shown at a time."""
    bg = ('   <LEGACY clsid=GZWinBMP iid=IGZWinBMP id=0x%08x %s fillcolor=(0,0,0) %s image={%08x,%08x} '
          'imagerect=(0,0,%d,%d) notify=no transparentbkg=yes edgeimage=no >\r\n'
          % (MENU_BG, ui.area(0, 0, MENU_W, MENU_H), ui.flags(), GAME_MENU_BG[0], GAME_MENU_BG[1], MENU_W, MENU_H))
    kids = bg
    for (wid, name, png, slot, tip), (w, h) in zip(MENU_ITEMS, icon_sizes):
        l, t = SLOT_CX + SLOT_STEP * slot - w // 2, SLOT_CY - h // 2
        kids += game_button(wid, l, t, w, h, (PNG_GROUP, png), tip, png - 0x50, visible='no' if wid == 0x6F480D16 else 'yes')
    return s.root(MENU_ROOT, MENU_W, MENU_H, kids, 'CityScope: menu of the region view')

def menu_button_script(s):
    """The CityScope button, bottom right of the region view: the game's own picture (by its key)."""
    btn = game_button(MBUTTON_ID, 0, 0, MBUTTON_W, MBUTTON_H, GAME_MENU_BUTTON, MBUTTON_TIP, MBUTTON_TIP_LTEXT, style='togglebtn')
    return s.root(MBUTTON_ROOT, MBUTTON_W, MBUTTON_H, btn, 'CityScope: button of the region view (bottom right)')

pieces = ui.Pieces('maxis_dialog_source.png', 'maxis_buttons_source.png')
s = ui.Script(PNG_GROUP, font='GenButton')
text = dialog_script(s)
screen = screen_script(s)
here = os.path.dirname(os.path.abspath(__file__))
icons = []
for wid, name, png, slot, tip in MENU_ITEMS:
    data = open(os.path.join(here, 'menu_icons', name), 'rb').read()
    w, h = struct.unpack('>II', data[16:24])     # PNG IHDR: the 4 states side by side
    assert w % 4 == 0, name
    icons.append((data, (w // 4, h)))
menu = menu_script(s, [size for data, size in icons])
mbutton = menu_button_script(s)
background = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'loading_background.png'), 'rb').read()
records = pieces.records(PNG_GROUP) + [ui.ui_record(UI_GROUP, DIALOG, text),
                                       (ui.T_PNG, PNG_GROUP, PNG_SCREEN_BG, background), ui.ui_record(UI_GROUP, SCREEN, screen),
                                       ui.ui_record(UI_GROUP, MENU, menu), ui.ui_record(UI_GROUP, MBUTTON, mbutton)]
def ltext(instance, text):  # tooltip: character count, then 00 10 (UTF-16 marker of Maxis LTEXT)
    return (T_LTEXT, LTEXT_GROUP, instance, struct.pack('<HH', len(text), 0x1000) + text.encode('utf-16-le'))
records.append(ltext(MBUTTON_TIP_LTEXT, MBUTTON_TIP))
for (wid, name, png, slot, tip), (data, size) in zip(MENU_ITEMS, icons):
    records.append((ui.T_PNG, PNG_GROUP, png, data))
    records.append(ltext(png - 0x50, tip))
open(sys.argv[1], 'wb').write(ui.dbpf(records))
open(sys.argv[1] + '.txt', 'w', newline='').write(text + screen + menu + mbutton)
print(len(records), 'records')
