"""Draw a small cartridge for the 3DS HOME Menu and HBL."""
import sys
from PIL import Image, ImageDraw

image = Image.new("RGB", (48, 48), "#1d2b53")
draw = ImageDraw.Draw(image)
draw.polygon([(6, 4), (36, 4), (42, 10), (42, 44), (6, 44)], "#c2c3c7")
draw.rectangle((10, 8, 37, 32), "#000000")
for x, color in [(12, "#ff77a8"), (24, "#29adff")]:
    for y, row in enumerate(["11111", "10001", "10001", "11111", "10001", "10001", "11111"]):
        for i, bit in enumerate(row):
            if bit == "1" and (x == 24 or i == 0 or y < 4):
                draw.rectangle((x+2*i, 10+3*y, x+2*i+1, 12+3*y), color)
for x in range(12, 37, 5):
    draw.rectangle((x, 37, x+2, 43), "#ffec27")
image.save(sys.argv[1])
