#!/bin/sh
# Makes the clips and songs for the screenshots with ffmpeg: drawn pictures, made-up names. Usage: demo-media.sh <folder>
set -eu
D="$1"; F="ffmpeg -v error -y"; V="-c:v libx264 -preset ultrafast -pix_fmt yuv420p"
mkdir -p "$D/sd/Videos" "$D/sd/Music/Harbour Lights" "$D/sd/Music/Night Trains" "$D/usb/Series"
printf '1\n00:00:00,100 --> 00:10:00,000\nThe harbour is quiet tonight.\nNobody will see us leave.\n' > "$D/a.srt"
printf '1\n00:00:00,100 --> 00:10:00,000\nالميناء هادئ الليلة\n' > "$D/b.srt"
python3 - "$D" <<'PY'
import math, random, sys
from PIL import Image, ImageDraw, ImageFilter
d = sys.argv[1]
def scene(name, sky, sun, land, seed, size=(1280, 720)):
    random.seed(seed)
    w, h = size
    im = Image.new("RGB", (1, h))
    for y in range(h):
        t = min(1, y / (h * 0.72))
        im.putpixel((0, y), tuple(int(a + (b - a) * t) for a, b in zip(*sky)))
    im = im.resize((w, h))
    dr = ImageDraw.Draw(im)
    x, y, r = int(w * sun[0]), int(h * sun[1]), int(h * sun[2])
    dr.ellipse((x - r, y - r, x + r, y + r), fill=sun[3])
    im = im.filter(ImageFilter.GaussianBlur(3))
    dr = ImageDraw.Draw(im)
    for i, c in enumerate(land):
        base, p = h * (0.58 + 0.13 * i), random.random() * 9
        dr.polygon([(0, h)] + [(q, base + h * 0.05 * (math.sin(q / w * (5 + 3 * i) + p) + 0.5 * math.sin(q / w * 17 + p))) for q in range(0, w + 9, 8)] + [(w, h)], fill=c)
    im.save(f"{d}/{name}.png")
scene("ferry", ((16, 24, 60), (240, 130, 70)), (0.68, 0.52, 0.09, (255, 214, 150)), [(70, 50, 84), (38, 34, 66), (14, 18, 40)], 1)
scene("dunes", ((70, 150, 205), (250, 225, 180)), (0.25, 0.25, 0.07, (255, 250, 225)), [(226, 170, 100), (200, 130, 70), (150, 88, 50)], 2)
scene("north", ((6, 16, 34), (20, 110, 105)), (0.8, 0.2, 0.05, (235, 240, 250)), [(18, 60, 74), (10, 38, 54), (5, 18, 30)], 3)
scene("orchard", ((130, 190, 220), (240, 240, 210)), (0.5, 0.3, 0.06, (255, 245, 200)), [(120, 170, 90), (80, 130, 66), (44, 86, 46)], 4)
scene("cover1", ((16, 42, 92), (245, 160, 74)), (0.5, 0.55, 0.2, (255, 226, 170)), [(110, 50, 90), (60, 30, 70)], 5, (600, 600))
scene("cover2", ((40, 14, 60), (210, 60, 90)), (0.3, 0.3, 0.12, (250, 220, 230)), [(60, 20, 60), (24, 10, 34)], 6, (600, 600))
PY
clip() { # picture, seconds, file
  $F -loop 1 -r 4 -i "$D/$1.png" -f lavfi -i "sine=330" -t "$2" $V -g 40 -c:a aac "$3"; }
$F -loop 1 -r 12 -i "$D/ferry.png" -f lavfi -i "sine=440" -f lavfi -i "sine=880" -i "$D/a.srt" -i "$D/b.srt" -map 0 -map 1 -map 2 -map 3 -map 4 -t 600 \
  $V -g 60 -c:a aac -c:s srt -metadata:s:a:0 language=eng -metadata:s:a:1 language=deu -metadata:s:s:0 language=eng -metadata:s:s:1 language=ara "$D/sd/Videos/The Night Ferry (2024).mkv" &
clip dunes 754 "$D/sd/Videos/Dune Walk.mp4" &
clip north 1504 "$D/usb/Series/Northlight S01E01.mkv" &
clip orchard 1441 "$D/usb/Series/Northlight S01E02.mkv" &
wait
i=1
for t in "Slow Tide" "Paper Boats" "Lighthouse Keeper" "Fog Signal"; do
  $F -f lavfi -i "sine=$((200 + i * 60))" -i "$D/cover1.png" -map 0 -map 1 -t $((170 + i * 13)) -c:a libmp3lame -b:a 64k -c:v mjpeg -disposition:v attached_pic \
    -metadata title="$t" -metadata artist="Mira Holm" -metadata album="Harbour Lights" "$D/sd/Music/Harbour Lights/0$i $t.mp3"
  i=$((i + 1))
done
$F -f lavfi -i "sine=300" -i "$D/cover2.png" -map 0 -map 1 -t 200 -c:a libmp3lame -b:a 64k -c:v mjpeg -disposition:v attached_pic \
  -metadata title="Platform Nine" -metadata artist="The Sleepers" -metadata album="Night Trains" "$D/sd/Music/Night Trains/01 Platform Nine.mp3"
mkdir -p "$D/port/block/sda1"
echo 976000000 > "$D/port/block/sda1/size"; echo 1 > "$D/port/block/sda1/partition"
echo "/dev/sda1 $D/usb exfat rw 0 0" > "$D/port/mounts"
