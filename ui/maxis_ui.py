#!/usr/bin/env python3
"""maxis_ui.py - building blocks for SimCity 4 windows in the game's style.

Builds a .dat (DBPF 1.0) that holds:
  - PNG pieces cut from two source images (magenta = transparent, the
    source's own alpha is KEPT: the frame's rim is semi-transparent);
  - UI scripts (type 0x00000000, the game's LEGACY text format) that place
    those pieces and the text windows. The DLL opens a script with the UI
    script service (CreateWindowFromScript) and fills the texts.

Requires Pillow. See example_dialog.py for a complete window, and
docs/TECHNIQUE.md for how the game uses all this.
"""
import io
import struct

from PIL import Image

T_PNG = 0x856DDBAC
T_UI = 0x00000000

# ---- cutting the source images ------------------------------------------
# maxis_dialog_source.png (434x381): a game dialog.
OUTER_CORNER = 12                       # outer frame: corners 12x12, rim 4 px at alpha 153
PANEL_RECT = (56, 32, 362, 199)         # the large light inner panel (x, y, w, h)
PANEL_CORNER = 10
# maxis_buttons_source.png (426x247): a capture of a game dialog with buttons.
BUTTON_RECT = (74, 156, 219, 29)        # one button, its shadow included (2 px right, 3 px bottom)
BUTTON_CAP = 9                          # left and right ends
BUTTON_TILE_X = 90                      # a plain part of the button (no text): the middle tile
TILE = 16                               # length of the tiled edge / centre pieces

BUTTON_W, BUTTON_H = 180, 29            # button drawn by button_windows(), shadow included
BUTTON_FACE = (BUTTON_W - 2, BUTTON_H - 3)   # the clickable face (no shadow)

TEXT_COLOR = (0x3F, 0x49, 0x67)         # dark blue of the game's interface text
CAPTION_FILL = (237, 243, 240)          # fill colour of caption text windows (not painted: background not opaque)
TEXT_FILL_PANEL = (189, 207, 211)       # ... of text windows on the light panel
TEXT_FILL_OUTER = (156, 178, 194)       # ... of text windows on the frame's blue


def keyed(img):
    """Magenta -> fully transparent. Every other pixel keeps the source's
    alpha (DO NOT force it to 255: the frame's rim is alpha 153 with soft,
    anti-aliased rounded corners)."""
    img = img.convert('RGBA')
    px = img.load()
    for y in range(img.size[1]):
        for x in range(img.size[0]):
            r, g, b, a = px[x, y]
            if (r, g, b) == (255, 0, 255) or a == 0:
                px[x, y] = (0, 0, 0, 0)
    return img


def cut_nine(src, x, y, w, h, c):
    """9 pieces: corners c*c, edges and centre TILE long, cut from a straight part."""
    m = x + c + 4, y + c + 4
    boxes = [
        (x, y, c, c), (m[0], y, TILE, c), (x + w - c, y, c, c),
        (x, m[1], c, TILE), (m[0], m[1], TILE, TILE), (x + w - c, m[1], c, TILE),
        (x, y + h - c, c, c), (m[0], y + h - c, TILE, c), (x + w - c, y + h - c, c, c),
    ]
    return [keyed(src.crop((bx, by, bx + bw, by + bh))) for bx, by, bw, bh in boxes]


def cut_button(src):
    x, y, w, h = BUTTON_RECT
    c = BUTTON_CAP
    return [keyed(src.crop(b)) for b in ((x, y, x + c, y + h), (BUTTON_TILE_X, y, BUTTON_TILE_X + TILE, y + h),
                                         (x + w - c, y, x + w, y + h))]


def cut_separator(src):
    """A 2 px line (dark line + light edge) from the top border of the inner panel."""
    px, py = PANEL_RECT[0] + PANEL_CORNER + 4, PANEL_RECT[1]
    return keyed(src.crop((px, py, px + TILE, py + 2)))


def to_png(img):
    b = io.BytesIO()
    img.save(b, 'PNG', optimize=True)
    return b.getvalue()


class Pieces:
    """All pieces, and the PNG instances they get in the .dat."""

    # PNG instances inside your PNG group: outer +0..+8, panel +0..+8, button +0..+2
    PNG_OUTER, PNG_PANEL, PNG_BUTTON, PNG_SEPARATOR = 0x10, 0x20, 0x30, 0x38

    def __init__(self, dialog_source, buttons_source):
        src = Image.open(dialog_source).convert('RGBA')
        w, h = src.size
        self.outer = cut_nine(src, 0, 0, w, h, OUTER_CORNER)
        self.panel = cut_nine(src, *PANEL_RECT, PANEL_CORNER)
        self.button = cut_button(Image.open(buttons_source).convert('RGBA'))
        self.separator = cut_separator(src)

    def records(self, png_group):
        out = []
        for k, img in enumerate(self.outer):
            out.append((T_PNG, png_group, self.PNG_OUTER + k, to_png(img)))
        for k, img in enumerate(self.panel):
            out.append((T_PNG, png_group, self.PNG_PANEL + k, to_png(img)))
        for k, img in enumerate(self.button):
            out.append((T_PNG, png_group, self.PNG_BUTTON + k, to_png(img)))
        out.append((T_PNG, png_group, self.PNG_SEPARATOR, to_png(self.separator)))
        return out


# ---- UI script lines ------------------------------------------------------
def flags(**kw):
    base = dict(visible='yes', enabled='yes', moveable='no', sizeable='no', sortable='no', pbuff='no',
                pbufftrans='yes', pbufferase='yes', pbuffvid='no', alphablend='yes', acceptfocus='no',
                mousetrans='no', ignoremouse='yes')
    base.update(kw)
    return ' '.join('winflag_%s=%s' % (k, v) for k, v in base.items())


GEN_TAIL = ('userdata=0 moveable=no sizeable=no defaultkeys=no closevisible=no gobackvisible=no '
            'minmaxvisible=no closedisabled=no gobackdisabled=no minmaxdisabled=no titlebar=no')


def area(l, t, w, h):
    """The game writes area=(left,top,right,bottom), relative to the parent."""
    return 'area=(%d,%d,%d,%d)' % (l, t, l + w, t + h)


class Script:
    """Script builder bound to your PNG group."""

    def __init__(self, png_group, font='GenButton'):
        self.png_group = png_group
        self.font = font            # a named font style of the game (see docs), or None for the default font

    def bmp(self, wid, l, t, w, h, inst, iw, ih):
        """One image, not stretched (corners, button ends)."""
        return ('   <LEGACY clsid=GZWinBMP iid=IGZWinBMP id=0x%08x %s fillcolor=(0,0,0) %s '
                'image={%08x,%08x} imagerect=(0,0,%d,%d) notify=no transparentbkg=yes edgeimage=no >\r\n'
                % (wid, area(l, t, w, h), flags(), self.png_group, inst, iw, ih))

    def tiled(self, wid, l, t, w, h, inst):
        """An image repeated over the area (edges, centre, button middle)."""
        return ('   <LEGACY clsid=GZWinGen iid=IGZWinGen id=0x%08x %s fillcolor=(0,0,0) %s '
                'image={%08x,%08x} blttype=tiled %s fill=yes outline=no paint=yes sidebar=no gutters=(0,0) >\r\n'
                % (wid, area(l, t, w, h), flags(), self.png_group, inst, GEN_TAIL))

    def box(self, wid, l, t, w, h):
        """Transparent window: only its area is used (e.g. a button's hit box, read by the DLL)."""
        return ('   <LEGACY clsid=GZWinGen iid=IGZWinGen id=0x%08x %s fillcolor=(0,0,0) %s '
                'blttype=tiled %s fill=no outline=no paint=no sidebar=no gutters=(0,0) >\r\n'
                % (wid, area(l, t, w, h), flags(), GEN_TAIL))

    def text(self, wid, l, t, w, h, fill, align=None):
        """Text window: the DLL sets its caption (SetCaption) and its colour (SetTextColor). align: as the game's
        scripts (center, left, lefttop, ...); none = the game's default."""
        font = (' font=%s' % self.font) if self.font else ''
        al = (' align=%s' % align) if align else ''
        return ('   <LEGACY clsid=GZWinText iid=IGZWinText id=0x%08x %s fillcolor=(%d,%d,%d) %s%s%s >\r\n'
                % (wid, area(l, t, w, h), fill[0], fill[1], fill[2], flags(), font, al))

    def nine(self, first_id, png_first, x, y, w, h, c):
        """A 9-piece background (ids first_id+1..+9). Corners as BMP, the rest tiled."""
        rects = [(x, y, c, c), (x + c, y, w - 2 * c, c), (x + w - c, y, c, c),
                 (x, y + c, c, h - 2 * c), (x + c, y + c, w - 2 * c, h - 2 * c), (x + w - c, y + c, c, h - 2 * c),
                 (x, y + h - c, c, c), (x + c, y + h - c, w - 2 * c, c), (x + w - c, y + h - c, c, c)]
        out = ''
        for k, (l, t, ww, hh) in enumerate(rects):
            if k in (0, 2, 6, 8):
                out += self.bmp(first_id + 1 + k, l, t, ww, hh, png_first + k, c, c)
            else:
                out += self.tiled(first_id + 1 + k, l, t, ww, hh, png_first + k)
        return out

    def frame(self, first_id, w, h):
        """The outer frame (dark blue, semi-transparent rim) over the whole window."""
        return self.nine(first_id, Pieces.PNG_OUTER, 0, 0, w, h, OUTER_CORNER)

    def panel(self, first_id, x, y, w, h):
        """The light inner panel."""
        return self.nine(first_id, Pieces.PNG_PANEL, x, y, w, h, PANEL_CORNER)

    def button(self, first_id, x, y, caption_id, hit_id, w=BUTTON_W, align=None):
        """A game-style button (3 pieces: first_id..+2), its caption and its hit box. w: its width (the middle piece is
        tiled). align='center': the game centres the caption on the face (0.9.28); else the DLL places it.
        No hover / pressed states: it is only a picture, clicks are read by the DLL."""
        c = BUTTON_CAP
        p = Pieces.PNG_BUTTON
        face = (w - 2, BUTTON_H - 3)
        return (self.bmp(first_id, x, y, c, BUTTON_H, p, c, BUTTON_H)
                + self.tiled(first_id + 1, x + c, y, w - 2 * c, BUTTON_H, p + 1)
                + self.bmp(first_id + 2, x + w - c, y, c, BUTTON_H, p + 2, c, BUTTON_H)
                + self.text(caption_id, x + 2, y + 4, face[0] - 4, 18, CAPTION_FILL, align)
                + self.box(hit_id, x, y, *face))

    def separator(self, wid, x, y, w):
        return self.tiled(wid, x, y, w, 2, Pieces.PNG_SEPARATOR)

    def root(self, root_id, w, h, kids, title):
        """The window itself. ignoremouse=no on the root: it takes the clicks
        (the game does not pass them to the city below)."""
        return ('# Generated by maxis_ui.py\r\n# %s\r\n'
                '<LEGACY clsid=GZWinGen iid=IGZWinGen id=0x%08x %s fillcolor=(0,0,0) %s '
                'blttype=tiled %s fill=no outline=no paint=yes sidebar=no gutters=(0,0) >\r\n'
                '<CHILDREN>\r\n%s</CHILDREN>\r\n'
                % (title, root_id, area(0, 0, w, h), flags(ignoremouse='no'), GEN_TAIL, kids))


def ui_record(ui_group, instance, script):
    return (T_UI, ui_group, instance, script.encode('ascii'))


def dbpf(records):
    """DBPF 1.0, index 7.0, uncompressed records: (type, group, instance, bytes)."""
    body = bytearray()
    entries = []
    off = 96
    for t, g, i, data in records:
        entries.append((t, g, i, off, len(data)))
        body += data
        off += len(data)
    index = b''.join(struct.pack('<IIIII', *e) for e in entries)
    head = bytearray(96)
    head[0:4] = b'DBPF'
    struct.pack_into('<II', head, 4, 1, 0)
    struct.pack_into('<IIII', head, 32, 7, len(entries), off, len(index))
    return bytes(head) + bytes(body) + index


# ---- preview (approximate: PIL's font, not the game's) --------------------
def paste_nine(canvas, pieces, x, y, w, h, c):
    rects = [(x, y, c, c), (x + c, y, w - 2 * c, c), (x + w - c, y, c, c),
             (x, y + c, c, h - 2 * c), (x + c, y + c, w - 2 * c, h - 2 * c), (x + w - c, y + c, c, h - 2 * c),
             (x, y + h - c, c, c), (x + c, y + h - c, w - 2 * c, c), (x + w - c, y + h - c, c, c)]
    for img, (l, t, ww, hh) in zip(pieces, rects):
        tile = Image.new('RGBA', (ww, hh))
        for ty in range(0, hh, img.size[1]):
            for tx in range(0, ww, img.size[0]):
                tile.paste(img, (tx, ty))
        canvas.alpha_composite(tile, (l, t))


def paste_button(canvas, pieces, x, y):
    strip = Image.new('RGBA', (BUTTON_W, BUTTON_H))
    strip.alpha_composite(pieces.button[0], (0, 0))
    for tx in range(BUTTON_CAP, BUTTON_W - BUTTON_CAP, TILE):
        strip.alpha_composite(pieces.button[1].crop((0, 0, min(TILE, BUTTON_W - BUTTON_CAP - tx), BUTTON_H)), (tx, 0))
    strip.alpha_composite(pieces.button[2], (BUTTON_W - BUTTON_CAP, 0))
    canvas.alpha_composite(strip, (x, y))


def estimate_width(text):
    """Same estimate as the C++ side (MaxisWindow.h): pixels of a GenButton text."""
    return sum(4 if ch in " iljtf:.'" else 10 if ch in "mwMW" else 8 if ch.isupper() else 7 for ch in text)
