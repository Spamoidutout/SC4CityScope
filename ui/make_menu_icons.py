#!/usr/bin/env python3
"""test23: the menu icons (menu_icons/item_*.png) from the player's icon sheets, nothing drawn or changed: each icon is
cut from its sheet as it is (shadow included) and put in its cell of 46 x 45, 4 states side by side (disabled, normal,
pressed, hover). The disabled state is the player's disabled icon, the three others his normal icon; the two gears
(N: south view only, 4: the four views) have no disabled icon and use the same picture in the 4 states.
Placement: the centre of the light part of the icon (without its shadow; for the gears the ring alone, without the N / 4
badge) on x = 27 + 46 i, y = 21 in the menu (as the icons of the game's own menu, 1 px above the centre of the
rectangle), half pixels rounded towards the top left.
Usage: python3 make_menu_icons.py   (sheets in menu_source/, output in menu_icons/)"""
import os
import numpy as np
from PIL import Image
from scipy import ndimage

HERE = os.path.dirname(os.path.abspath(__file__))
SRC, OUT = os.path.join(HERE, 'menu_source'), os.path.join(HERE, 'menu_icons')
CELL_W, CELL_H, STEP, CX, CY = 46, 45, 46, 27, 21


def segments(sheet):
    """Columns of each icon of a sheet (separated by empty columns)."""
    alpha = np.array(sheet)[:, :, 3]
    used = alpha.max(axis=0) > 0
    out, start = [], None
    for x, v in enumerate(list(used) + [False]):
        if v and start is None:
            start = x
        if not v and start is not None:
            out.append((start, x - 1))
            start = None
    return out


def box(sheet, x0, x1):
    alpha = np.array(sheet)[:, x0:x1 + 1, 3]
    ys = np.nonzero(alpha.max(axis=1) > 0)[0]
    return (x0, int(ys.min()), x1 + 1, int(ys.max()) + 1)


def body_centre(sheet, x0, x1, ring_only=False):
    a = np.array(sheet).astype(int)[:, x0:x1 + 1]
    light = (a[:, :, :3].min(axis=2) > 120) & (a[:, :, 3] > 100)
    if ring_only:  # the gear: its largest light part without the badge (the 4 is apart, the N touches the ring)
        lab, n = ndimage.label(light, structure=np.ones((3, 3)))
        sizes = [(lab == i).sum() for i in range(1, n + 1)]
        light = lab == (int(np.argmax(sizes)) + 1)
    ys, xs = np.nonzero(light)
    return (xs.min() + xs.max()) / 2 + x0, (ys.min() + ys.max()) / 2


def main():
    normal = Image.open(os.path.join(SRC, 'user_icons_v2_normal.png')).convert('RGBA')
    disabled = Image.open(os.path.join(SRC, 'user_icons_v2_disabled.png')).convert('RGBA')
    four = Image.open(os.path.join(SRC, 'user_icon_v2_four_views.png')).convert('RGBA')
    ns, ds, fs = segments(normal), segments(disabled), segments(four)
    assert len(ns) == 5 and len(ds) == 4 and len(fs) == 1, (ns, ds, fs)
    # the ring of the gears, measured on the 4 gear (its badge is apart; the N of the other one touches the ring)
    fx, fy = body_centre(four, *fs[0], ring_only=True)
    items = [('item_neighbors.png', normal, ns[0], disabled, None), ('item_region.png', normal, ns[1], disabled, None),
             ('item_full.png', normal, ns[2], disabled, None), ('item_map.png', normal, ns[3], disabled, None),
             ('item_south_view.png', normal, ns[4], None, None), ('item_four_views.png', four, fs[0], None, None)]
    for slot, (name, sheet, (x0, x1), grey_sheet, _) in enumerate(items):
        slot = min(slot, 4)
        if name == 'item_south_view.png':
            # the N touches the ring: centre of the ring taken from the 4 gear, at the same place in its picture
            gb, nb = box(four, *fs[0]), box(normal, x0, x1)
            bcx, bcy = fx - gb[0] + nb[0], fy - gb[1] + nb[1]
        elif name == 'item_four_views.png':
            bcx, bcy = fx, fy
        else:
            bcx, bcy = body_centre(sheet, x0, x1)
        b = box(sheet, x0, x1)
        dx, dy = int(np.floor(CX + STEP * slot - bcx)), int(np.floor(CY - bcy))
        left, top = b[0] + dx - (4 + STEP * slot), b[1] + dy
        w, h = b[2] - b[0], b[3] - b[1]
        assert 0 <= left and left + w <= CELL_W and 0 <= top and top + h <= CELL_H, name
        pic = sheet.crop(b)
        grey = grey_sheet.crop(b) if grey_sheet is not None else pic
        strip = Image.new('RGBA', (CELL_W * 4, CELL_H), (0, 0, 0, 0))
        for k, im in enumerate([grey, pic, pic, pic]):
            strip.paste(im, (CELL_W * k + left, top))
        strip.save(os.path.join(OUT, name))
        print('%-20s %dx%d at (%d, %d) in its cell, (%d, %d) in the menu' % (name, w, h, left, top, 4 + STEP * slot + left, top))


if __name__ == '__main__':
    main()
