# Regenerates the mod's sprites from the Love Studios logo: python3 resources_make.py logo.png
import sys
from PIL import Image, ImageDraw, ImageFilter
R = "resources/"
logo = Image.open(sys.argv[1]).convert("RGBA")
# near-white background to transparent, in case the file has one
if logo.getpixel((2, 2))[3] > 200:
    ImageDraw.floodfill(logo, (2, 2), (255, 255, 255, 0), thresh=12)
logo = logo.crop(logo.getchannel("A").point(lambda a: 255 if a > 16 else 0).getbbox())
def fit(im, s):
    im = im.copy(); im.thumbnail((s, s), Image.LANCZOS)
    o = Image.new("RGBA", (s, s)); o.alpha_composite(im, ((s - im.width) // 2, (s - im.height) // 2)); return o
def glass(s, rad, top, bot, edge, w, shine=True):
    k = 4; S = s * k
    m = Image.new("L", (S, S)); ImageDraw.Draw(m).rounded_rectangle((k, k, S - k, S - k), rad * k, fill=255)
    g = Image.linear_gradient("L").resize((S, S))
    im = Image.composite(Image.new("RGBA", (S, S), bot), Image.new("RGBA", (S, S), top), g)
    d = ImageDraw.Draw(im)
    if shine:
        hi = Image.new("RGBA", (S, S)); ImageDraw.Draw(hi).rounded_rectangle((w * 2 * k, w * 2 * k, S - w * 2 * k, S * .46), rad * k * .7, fill=(255, 255, 255, 70))
        im.alpha_composite(hi)
    d.rounded_rectangle((k, k, S - k, S - k), rad * k, outline=edge, width=w * k)
    im.putalpha(Image.composite(im.getchannel("A"), Image.new("L", (S, S)), m))
    return im.resize((s, s), Image.LANCZOS)
fit(logo, 336).save("logo.png")
fit(logo, 480).save(R + "logo.png")
b = glass(160, 44, (92, 26, 84, 255), (48, 12, 52, 255), (255, 120, 205, 255), 7)
b.alpha_composite(fit(logo, 112), (24, 24)); b.save(R + "open.png")
glass(160, 40, (255, 140, 212, 255), (222, 52, 164, 255), (255, 214, 240, 255), 8).save(R + "button.png")
glass(160, 40, (112, 52, 116, 255), (70, 26, 78, 255), (236, 130, 208, 255), 6).save(R + "button-dark.png")
glass(320, 56, (62, 18, 66, 250), (24, 8, 34, 250), (255, 112, 200, 255), 9, False).save(R + "panel.png")
