"""Draws stats.ico (bar graph on a dark tile)."""
from PIL import Image, ImageDraw

S = 256
img = Image.new('RGBA', (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(img)
d.rounded_rectangle((8, 8, S - 8, S - 8), 40, fill=(20, 28, 48, 255))
for i, (h, c) in enumerate([(90, (80, 200, 120)), (150, (80, 170, 255)), (110, (255, 190, 60)), (190, (255, 100, 100))]):
    x = 38 + i * 48
    d.rounded_rectangle((x, 220 - h, x + 36, 220), 6, fill=c)
img.save('stats.ico', sizes=[(s, s) for s in (16, 24, 32, 48, 64, 128, 256)])
